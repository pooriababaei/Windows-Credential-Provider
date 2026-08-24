#include "QrCredential.h"

#include <ntsecapi.h>
#include <strsafe.h>

#include <exception>

#include "Guid.h"
#include "Kerb.h"
#include "Log.h"
#include "QrBitmap.h"

// Field descriptors. LogonUI reads these once, at enumeration time.
const CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR kFieldDescriptors[QRF_COUNT] = {
    {QRF_TILE_IMAGE, CPFT_TILE_IMAGE,   const_cast<PWSTR>(L"QR code")},
    {QRF_LARGE_TEXT, CPFT_LARGE_TEXT,   const_cast<PWSTR>(L"Scan QR on the client device to login")},
    {QRF_STATUS,     CPFT_SMALL_TEXT,   const_cast<PWSTR>(L"Status")},
};

namespace {

// Pixel size we render the QR at. LogonUI scales the tile image to fit, so this is an
// upper bound rather than an exact size - generous enough that scaling down stays sharp.
const int kQrPixels = 320;

// Duplicates a string into CoTaskMem, which is how every PWSTR out-parameter in this
// interface must be allocated.
HRESULT CopyToCoTaskMem(PCWSTR source, PWSTR* out) {
    if (!out) return E_INVALIDARG;
    *out = nullptr;
    if (!source) return E_INVALIDARG;

    const size_t bytes = (wcslen(source) + 1) * sizeof(wchar_t);
    *out = static_cast<PWSTR>(CoTaskMemAlloc(bytes));
    if (!*out) return E_OUTOFMEMORY;

    CopyMemory(*out, source, bytes);
    return S_OK;
}

// The authentication package that validates the credentials. Negotiate is what winlogon
// expects back from GetSerialization for an interactive logon.
const char kAuthPackage[] = "Negotiate";

// Asks LSA for the numeric id of that package.
HRESULT RetrieveNegotiateAuthPackage(ULONG* package) {
    HANDLE lsa = nullptr;
    NTSTATUS status = LsaConnectUntrusted(&lsa);
    if (status != 0) return HRESULT_FROM_NT(status);

    LSA_STRING name;
    name.Buffer = const_cast<PCHAR>(kAuthPackage);
    name.Length = static_cast<USHORT>(strlen(kAuthPackage));
    name.MaximumLength = static_cast<USHORT>(name.Length + 1);

    ULONG value = 0;
    status = LsaLookupAuthenticationPackage(lsa, &name, &value);
    LsaDeregisterLogonProcess(lsa);

    if (status != 0) return HRESULT_FROM_NT(status);

    *package = value;
    return S_OK;
}

}  // namespace

QrCredential::QrCredential()
    : _refs(1),
      _cpus(CPUS_INVALID),
      _agent(nullptr),
      _events(nullptr),
      _succeeded(false),
      _tileBitmap(nullptr) {}

QrCredential::~QrCredential() {
    // Safe here: LogonUI has finished with the credential by the time it is destroyed.
    if (_tileBitmap) DeleteObject(_tileBitmap);
}

HRESULT QrCredential::Initialize(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, AgentClient* agent) {
    _cpus = cpus;
    _agent = agent;
    return S_OK;
}

// --- IUnknown ---------------------------------------------------------------------

IFACEMETHODIMP_(ULONG) QrCredential::AddRef() { return InterlockedIncrement(&_refs); }

IFACEMETHODIMP_(ULONG) QrCredential::Release() {
    const LONG remaining = InterlockedDecrement(&_refs);
    if (remaining == 0) delete this;
    return remaining;
}

IFACEMETHODIMP QrCredential::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;

    // Deliberately does NOT answer for ICredentialProviderCredential2. Claiming V2
    // without implementing the user-tile model is what appears to have broken unlock.
    if (riid == IID_IUnknown || riid == IID_ICredentialProviderCredential) {
        *ppv = static_cast<ICredentialProviderCredential*>(this);
        AddRef();
        return S_OK;
    }

    *ppv = nullptr;
    return E_NOINTERFACE;
}

// --- ICredentialProviderCredential -------------------------------------------------

IFACEMETHODIMP QrCredential::Advise(ICredentialProviderCredentialEvents* events) {
    if (_events) {
        _events->Release();
        _events = nullptr;
    }
    if (events) {
        _events = events;
        _events->AddRef();

        // Push the current QR straight away.
        //
        // The agent can deliver a QR in the window between LogonUI drawing the tile and
        // advising this credential. When that happened, RefreshTile had no _events to
        // call through, returned silently, and nothing ever pushed the QR afterwards -
        // the tile kept the placeholder and the status text sat on "Waiting for a
        // session..." forever. Whether it worked came down to a few milliseconds of
        // luck in the ordering.
        RefreshTile();
    }
    return S_OK;
}

IFACEMETHODIMP QrCredential::UnAdvise() {
    if (_events) {
        _events->Release();
        _events = nullptr;
    }
    return S_OK;
}

void QrCredential::RefreshTile() {
    if (!_events) {
        LogWrite(L"tile refresh skipped - credential not advised yet");
        return;
    }
    if (!_agent) return;

    QrData qr;
    if (!_agent->GetQr(qr)) {
        LogWrite(L"tile refresh skipped - no QR from the agent yet");
        return;
    }

    // Safe to call _events directly: the provider posts a window message from the worker
    // thread, so this runs on LogonUI's own thread from its message pump. These
    // interfaces cannot be marshalled across apartments - calling them from the worker
    // returns REGDB_E_IIDNOTREG - so getting onto the right thread is mandatory, not
    // just tidy.
    HBITMAP bitmap = CreateQrBitmap(qr, kQrPixels);
    if (bitmap) {
        LOG_HR(_events->SetFieldBitmap(this, QRF_TILE_IMAGE, bitmap));

        // Free the PREVIOUS bitmap, not the one just handed over. SetFieldBitmap does
        // not copy - LogonUI keeps the handle and draws from it later - so deleting the
        // new one here is what produced blank white tiles and QRs that no longer matched
        // the session id shown beside them.
        if (_tileBitmap) DeleteObject(_tileBitmap);
        _tileBitmap = bitmap;
    }

    wchar_t status[128];
    StringCchPrintfW(status, ARRAYSIZE(status), L"Session %s - waiting for approval",
                     qr.sessionId.c_str());
    LOG_HR(_events->SetFieldString(this, QRF_STATUS, status));

    LogWrite(L"tile refreshed for session %s", qr.sessionId.c_str());
}

IFACEMETHODIMP QrCredential::SetSelected(BOOL* autoLogon) {
    if (!autoLogon) return E_POINTER;

    // If the phone already approved while this tile was not selected, submit straight
    // away instead of making the user press anything.
    *autoLogon = HasPendingCredentials() ? TRUE : FALSE;

    LogWrite(L"tile selected (autoLogon=%d)", *autoLogon);
    return S_OK;
}

IFACEMETHODIMP QrCredential::SetDeselected() { return S_OK; }

IFACEMETHODIMP QrCredential::GetFieldState(
    DWORD field, CREDENTIAL_PROVIDER_FIELD_STATE* state,
    CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* interactive) {
    if (field >= QRF_COUNT || !state || !interactive) return E_INVALIDARG;

    *interactive = CPFIS_NONE;

    switch (field) {
        case QRF_TILE_IMAGE:
        case QRF_LARGE_TEXT:
            // Visible on the unselected tile too, so the QR is scannable without the
            // user first clicking the tile.
            *state = CPFS_DISPLAY_IN_BOTH;
            break;

        case QRF_STATUS:
            *state = CPFS_DISPLAY_IN_SELECTED_TILE;
            break;

        default:
            return E_INVALIDARG;
    }

    return S_OK;
}

IFACEMETHODIMP QrCredential::GetStringValue(DWORD field, PWSTR* value) {
    if (!value) return E_POINTER;
    *value = nullptr;

    QRCP_GUARD_BEGIN
    switch (field) {
        case QRF_LARGE_TEXT:
            return CopyToCoTaskMem(L"Scan QR on the client device to login", value);

        case QRF_STATUS: {
            // Reflects what is actually happening, so a stuck demo is diagnosable from
            // the lock screen without reading the log.
            if (!_agent || !_agent->IsConnected()) {
                return CopyToCoTaskMem(L"Waiting for the QR Unlock agent...", value);
            }

            QrData qr;
            if (!_agent->GetQr(qr)) {
                return CopyToCoTaskMem(L"Connected. Waiting for a session...", value);
            }

            wchar_t text[128];
            StringCchPrintfW(text, ARRAYSIZE(text), L"Session %s - waiting for approval",
                             qr.sessionId.c_str());
            return CopyToCoTaskMem(text, value);
        }

        default:
            return E_INVALIDARG;
    }
    QRCP_GUARD_END("GetStringValue")
}

IFACEMETHODIMP QrCredential::GetBitmapValue(DWORD field, HBITMAP* bitmap) {
    if (field != QRF_TILE_IMAGE || !bitmap) return E_INVALIDARG;
    *bitmap = nullptr;

    QRCP_GUARD_BEGIN
    QrData qr;
    if (_agent && _agent->GetQr(qr)) {
        *bitmap = CreateQrBitmap(qr, kQrPixels);
    }

    // Agent not up, or no session yet. Something must be returned or the tile renders
    // as an empty gap.
    if (!*bitmap) {
        LogWrite(L"GetBitmapValue: no QR available, using the placeholder");
        *bitmap = CreatePlaceholderBitmap(kQrPixels);
    }

    return *bitmap ? S_OK : E_FAIL;
    QRCP_GUARD_END("GetBitmapValue")
}

// Field types this tile does not use.
IFACEMETHODIMP QrCredential::GetSubmitButtonValue(DWORD, DWORD*) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::GetCheckboxValue(DWORD, BOOL*, PWSTR*) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::GetComboBoxValueCount(DWORD, DWORD*, DWORD*) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::GetComboBoxValueAt(DWORD, DWORD, PWSTR*) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::SetStringValue(DWORD, PCWSTR) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::SetCheckboxValue(DWORD, BOOL) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::SetComboBoxSelectedValue(DWORD, DWORD) { return E_NOTIMPL; }
IFACEMETHODIMP QrCredential::CommandLinkClicked(DWORD) { return E_NOTIMPL; }

bool QrCredential::HasPendingCredentials() {
    // Deliberately does NOT consume them - GetSerialization does that. This only answers
    // "should LogonUI submit now?", and it gets asked several times per submission.
    return _agent && _agent->HasCredentials();
}

IFACEMETHODIMP QrCredential::GetSerialization(
    CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* response,
    CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* serialization, PWSTR* statusText,
    CREDENTIAL_PROVIDER_STATUS_ICON* statusIcon) {
    if (!response || !serialization) return E_INVALIDARG;

    if (statusText) *statusText = nullptr;
    if (statusIcon) *statusIcon = CPSI_NONE;

    QRCP_GUARD_BEGIN
    Credentials creds;
    if (!_agent || !_agent->TakeCredentials(creds)) {
        // Nothing to submit yet. Staying in "not finished" leaves the tile on screen
        // and the QR scannable.
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        return S_OK;
    }

    LogWrite(L"serialising credentials for \"%s\"", creds.username.c_str());

    wchar_t domain[256] = {};
    wchar_t username[256] = {};

    HRESULT hr = SplitDomainAndUsername(creds.username.c_str(), domain, ARRAYSIZE(domain),
                                        username, ARRAYSIZE(username));
    if (FAILED(hr)) {
        LogWrite(L"could not split domain/username: 0x%08X", hr);
        if (statusText) CopyToCoTaskMem(L"That username could not be understood.", statusText);
        if (statusIcon) *statusIcon = CPSI_ERROR;
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        return S_OK;
    }

    KERB_INTERACTIVE_UNLOCK_LOGON logon;
    hr = KerbLogonInit(domain, username, creds.password.c_str(), _cpus, &logon);
    if (FAILED(hr)) {
        LogWrite(L"KerbLogonInit failed: 0x%08X", hr);
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        return S_OK;
    }

    hr = KerbLogonPack(logon, &serialization->rgbSerialization, &serialization->cbSerialization);
    if (FAILED(hr)) {
        LogWrite(L"KerbLogonPack failed: 0x%08X", hr);
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        return S_OK;
    }

    ULONG package = 0;
    hr = RetrieveNegotiateAuthPackage(&package);
    if (FAILED(hr)) {
        LogWrite(L"RetrieveNegotiateAuthPackage failed: 0x%08X", hr);
        CoTaskMemFree(serialization->rgbSerialization);
        serialization->rgbSerialization = nullptr;
        serialization->cbSerialization = 0;
        *response = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        return S_OK;
    }

    serialization->ulAuthenticationPackage = package;
    serialization->clsidCredentialProvider = CLSID_QrCredentialProvider;

    // Hand it to LSA. Everything past this point is Windows' decision, not ours - we
    // never validate the password ourselves.
    *response = CPGSR_RETURN_CREDENTIAL_FINISHED;

    LogWrite(L"credentials submitted to LSA (%lu bytes, package %lu)",
             serialization->cbSerialization, package);
    return S_OK;
    QRCP_GUARD_END("GetSerialization")
}

IFACEMETHODIMP QrCredential::ReportResult(NTSTATUS status, NTSTATUS substatus,
                                          PWSTR* statusText,
                                          CREDENTIAL_PROVIDER_STATUS_ICON* statusIcon) {
    if (statusText) *statusText = nullptr;
    if (statusIcon) *statusIcon = CPSI_NONE;

    const bool success = (status == 0);
    LogWrite(L"logon result: status=0x%08X substatus=0x%08X", status, substatus);

    // Tell the agent so it can retire the session or issue a fresh QR.
    if (_agent) {
        _agent->ReportResult(success, success ? nullptr : L"LSA rejected the credentials");
    }

    // On success, shut the agent connection down NOW rather than waiting for LogonUI to
    // release the provider.
    //
    // Authentication itself takes ~150ms, but the sign-in was then sitting on "Welcome"
    // for around five minutes - and typing the same password at the same screen is
    // instant, so the delay is ours. What this provider holds that the password provider
    // does not is a worker thread parked in a blocking ReadFile and an open named pipe
    // handle, inside LogonUI, pointing at a process in the user's session. Holding that
    // across session creation is the only thing we do in that window.
    //
    // Nothing needs it any more once the logon has succeeded: there is no session to
    // keep, no QR to refresh, and no result left to report.
    if (success) {
        // Stop offering a tile. Windows enumerates providers again for any follow-up
        // step, and Hello PIN verification is a common one. A tile still claiming the
        // credential area renders over that step's input field - the observed symptom
        // was "Enter your PIN" with no box to type in, and a sign-in that hung until
        // something timed out.
        _succeeded = true;

        if (_agent) {
            LogWrite(L"logon succeeded - standing down and releasing the agent");
            _agent->Stop();
        }
    }

    if (!success && statusText) {
        // STATUS_LOGON_FAILURE is overwhelmingly the interesting case: the password
        // stored on the phone is stale.
        CopyToCoTaskMem(L"Sign-in failed. Check the credentials saved on your phone.",
                        statusText);
        if (statusIcon) *statusIcon = CPSI_ERROR;
    }

    return S_OK;
}
