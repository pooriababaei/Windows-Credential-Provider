#include "QrProvider.h"

#include <exception>

#include "Log.h"

namespace {

// Posted by the worker thread; WPARAM carries the AgentEvent.
const UINT WM_QRCP_AGENT_EVENT = WM_APP + 1;

const wchar_t kWindowClass[] = L"QrCredentialProviderMessageWindow";

}  // namespace

QrProvider::QrProvider()
    : _refs(1),
      _cpus(CPUS_INVALID),
      _credential(nullptr),
      _events(nullptr),
      _adviseContext(0),
      _messageWindow(nullptr),
      _agentStarted(false) {}

QrProvider::~QrProvider() {
    // Stop the agent BEFORE tearing down the window, so no message can be posted to an
    // HWND that is being destroyed.
    if (_agentStarted) _agent.Stop();

    DestroyMessageWindow();
    ReleaseCredential();

    if (_events) {
        _events->Release();
        _events = nullptr;
    }
}

bool QrProvider::CreateMessageWindow() {
    if (_messageWindow) return true;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kWindowClass;


    RegisterClassExW(&wc);

 
    _messageWindow = CreateWindowExW(0, kWindowClass, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE,
                                     nullptr, wc.hInstance, this);

    if (!_messageWindow) {
        LogWrite(L"could not create the message window: %lu", GetLastError());
        return false;
    }

    SetWindowLongPtrW(_messageWindow, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    LogWrite(L"message window created on the LogonUI thread");
    return true;
}

void QrProvider::DestroyMessageWindow() {
    if (!_messageWindow) return;

    DestroyWindow(_messageWindow);
    _messageWindow = nullptr;
}

LRESULT CALLBACK QrProvider::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg != WM_QRCP_AGENT_EVENT) {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    QrProvider* self =
        reinterpret_cast<QrProvider*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return 0;

    // Everything below runs on LogonUI's thread, dispatched from its message pump - so
    // the COM interfaces it hands us are safe to call here, and nothing re-enters an
    // enumeration that is already in progress.
    try {
        const AgentEvent event = static_cast<AgentEvent>(wparam);

        if (event == AgentEvent::QrUpdated) {
            if (self->_credential) self->_credential->RefreshTile();
            return 0;
        }

        // AgentEvent::CredentialsReady - ask LogonUI to re-enumerate so that
        // GetCredentialCount can return autoLogonWithDefault = TRUE.
        if (self->_events) {
            LogWrite(L"credentials ready, asking LogonUI to re-enumerate");
            self->_events->CredentialsChanged(self->_adviseContext);
        }
    } catch (...) {
        LogWrite(L"message handler threw; suppressed");
    }

    return 0;
}

void QrProvider::ReleaseCredential() {
    if (_credential) {
        _credential->Release();
        _credential = nullptr;
    }
}

// --- IUnknown ---------------------------------------------------------------------

IFACEMETHODIMP_(ULONG) QrProvider::AddRef() { return InterlockedIncrement(&_refs); }

IFACEMETHODIMP_(ULONG) QrProvider::Release() {
    const LONG remaining = InterlockedDecrement(&_refs);
    if (remaining == 0) delete this;
    return remaining;
}

IFACEMETHODIMP QrProvider::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;

    if (riid == IID_IUnknown || riid == IID_ICredentialProvider) {
        *ppv = static_cast<ICredentialProvider*>(this);
        AddRef();
        return S_OK;
    }

    *ppv = nullptr;
    return E_NOINTERFACE;
}

// --- ICredentialProvider -----------------------------------------------------------

IFACEMETHODIMP QrProvider::SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD) {
    LogInit();
    LogWrite(L"SetUsageScenario(%d)", cpus);

    switch (cpus) {
        case CPUS_LOGON:
        case CPUS_UNLOCK_WORKSTATION:
            break;

        default:
            // Password-change, CredUI and anything else: a QR unlock makes no sense
            // there, and refusing keeps the tile out of prompts it does not belong in.
            LogWrite(L"scenario %d not supported", cpus);
            return E_NOTIMPL;
    }

    // If the previous load never completed an enumeration, stand down entirely. The
    // logon screen then behaves exactly as if this provider were not installed, which
    // makes a bad build recoverable with a reboot instead of a snapshot restore.
    if (SafeModeTripped()) {
        LogWrite(L"SAFE MODE: the previous load did not complete - disabling this provider.");
        LogWrite(L"           delete C:\\ProgramData\\QrUnlock\\loading to re-enable.");
        return E_NOTIMPL;
    }
    SafeModeMarkLoading();

    _cpus = cpus;

    QRCP_GUARD_BEGIN
    // Created here because SetUsageScenario runs on LogonUI's thread, and a window
    // belongs to the thread that creates it. Must exist before the agent starts, or the
    // first QR would arrive with nowhere to post to.
    CreateMessageWindow();

    // Start the agent connection once, on first use. It reconnects on its own from
    // here, surviving the credential objects being recreated.
    if (!_agentStarted) {
        _agent.Start(this, OnAgentChanged);
        _agentStarted = true;
    }

    ReleaseCredential();

    _credential = new (std::nothrow) QrCredential();
    if (!_credential) return E_OUTOFMEMORY;

    return _credential->Initialize(_cpus, &_agent);
    QRCP_GUARD_END("SetUsageScenario")
}

IFACEMETHODIMP QrProvider::SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*) {
    // We never pre-populate from an external credential blob.
    return E_NOTIMPL;
}

IFACEMETHODIMP QrProvider::Advise(ICredentialProviderEvents* events, UINT_PTR context) {
    if (_events) {
        _events->Release();
        _events = nullptr;
    }

    if (events) {
        _events = events;
        _events->AddRef();
        _adviseContext = context;
    }

    LogWrite(L"Advise (events=%p)", events);
    return S_OK;
}

IFACEMETHODIMP QrProvider::UnAdvise() {
    LogWrite(L"UnAdvise");

    if (_events) {
        _events->Release();
        _events = nullptr;
    }
    _adviseContext = 0;
    return S_OK;
}

IFACEMETHODIMP QrProvider::GetFieldDescriptorCount(DWORD* count) {
    if (!count) return E_POINTER;
    *count = QRF_COUNT;
    return S_OK;
}

IFACEMETHODIMP QrProvider::GetFieldDescriptorAt(
    DWORD index, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** descriptor) {
    if (index >= QRF_COUNT || !descriptor) return E_INVALIDARG;

    QRCP_GUARD_BEGIN
    // LogonUI takes ownership of this copy and frees it with CoTaskMemFree.
    CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR* copy =
        static_cast<CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR*>(
            CoTaskMemAlloc(sizeof(CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR)));
    if (!copy) return E_OUTOFMEMORY;

    *copy = kFieldDescriptors[index];

    // The label must be its own allocation too - LogonUI frees it separately, and
    // handing it a pointer into our static table would be a free of non-heap memory.
    if (kFieldDescriptors[index].pszLabel) {
        const size_t bytes = (wcslen(kFieldDescriptors[index].pszLabel) + 1) * sizeof(wchar_t);
        copy->pszLabel = static_cast<PWSTR>(CoTaskMemAlloc(bytes));
        if (!copy->pszLabel) {
            CoTaskMemFree(copy);
            return E_OUTOFMEMORY;
        }
        CopyMemory(copy->pszLabel, kFieldDescriptors[index].pszLabel, bytes);
    }

    *descriptor = copy;
    return S_OK;
    QRCP_GUARD_END("GetFieldDescriptorAt")
}

IFACEMETHODIMP QrProvider::GetCredentialCount(DWORD* count, DWORD* defaultIndex,
                                              BOOL* autoLogonWithDefault) {
    if (!count || !defaultIndex || !autoLogonWithDefault) return E_POINTER;

    *count = _credential ? 1 : 0;
    *defaultIndex = 0;

    // Step 4 of the asynchronous handshake described in the header. Saying TRUE here is
    // what makes LogonUI call GetSerialization without any user interaction.
    // Clear the safety sentinel FIRST, before any branching.
    //
    // A safety net that trips on success is worse than none.
    SafeModeMarkHealthy();

    // Once the logon has succeeded, offer nothing. Windows enumerates providers again
    // for follow-up steps such as Hello PIN verification, and a tile still claiming the
    // credential area leaves that step with a label and no input field.
    if (_credential && _credential->HasSucceeded()) {
        *count = 0;
        *autoLogonWithDefault = FALSE;
        LogWrite(L"GetCredentialCount -> 0 (logon already succeeded, standing down)");
        return S_OK;
    }

    *autoLogonWithDefault =
        (_credential && _credential->HasPendingCredentials()) ? TRUE : FALSE;


    LogWrite(L"GetCredentialCount -> count=%lu autoLogon=%d", *count, *autoLogonWithDefault);

    return S_OK;
}

IFACEMETHODIMP QrProvider::GetCredentialAt(DWORD index,
                                           ICredentialProviderCredential** credential) {
    if (index != 0 || !credential || !_credential) return E_INVALIDARG;

    return _credential->QueryInterface(IID_ICredentialProviderCredential,
                                       reinterpret_cast<void**>(credential));
}

// --- agent callback ----------------------------------------------------------------

void QrProvider::OnAgentChanged(void* context, AgentEvent event) {
    QrProvider* self = static_cast<QrProvider*>(context);
    if (!self || !self->_messageWindow) return;

    // Runs on the agent's worker thread, and does the minimum possible here: post, and
    // return. PostMessage is one of the few things genuinely safe to call across
    // threads, it does not block, and the real work happens on LogonUI's thread when it
    // next pumps.
    PostMessageW(self->_messageWindow, WM_QRCP_AGENT_EVENT, static_cast<WPARAM>(event), 0);
}
