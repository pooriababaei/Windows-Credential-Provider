#pragma once

#include <windows.h>
#include <credentialprovider.h>

#include "AgentClient.h"

// Field layout of the credential tile.
//
// Order matters: LogonUI lays fields out top to bottom in this order, and the image must
// come first so the QR sits above its caption.
enum QrFieldId {
    QRF_TILE_IMAGE = 0,  // the QR code
    QRF_LARGE_TEXT,      // "Scan QR on the client device to login"
    QRF_STATUS,          // waiting / session id / error detail
    QRF_COUNT
};

extern const CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR kFieldDescriptors[QRF_COUNT];

// The single credential tile this provider exposes.
//
// V1 (ICredentialProviderCredential), deliberately NOT ICredentialProviderCredential2.
//
// V2 ties a credential to a user account: the system expects the provider to implement
// ICredentialProviderSetUserArray and to return that account's SID from GetUserSid, and
// it enforces that model when unlocking.
//
// A QR tile is not tied to a user account - the identity is whatever the phone sends,
// unknown until approval arrives. V1 is the honest description of that, and it is less
// code.
class QrCredential : public ICredentialProviderCredential {
public:
    QrCredential();

    HRESULT Initialize(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, AgentClient* agent);

    // IUnknown
    IFACEMETHODIMP_(ULONG) AddRef();
    IFACEMETHODIMP_(ULONG) Release();
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv);

    // ICredentialProviderCredential
    IFACEMETHODIMP Advise(ICredentialProviderCredentialEvents* events);
    IFACEMETHODIMP UnAdvise();
    IFACEMETHODIMP SetSelected(BOOL* autoLogon);
    IFACEMETHODIMP SetDeselected();
    IFACEMETHODIMP GetFieldState(DWORD field, CREDENTIAL_PROVIDER_FIELD_STATE* state,
                                 CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* interactive);
    IFACEMETHODIMP GetStringValue(DWORD field, PWSTR* value);
    IFACEMETHODIMP GetBitmapValue(DWORD field, HBITMAP* bitmap);
    IFACEMETHODIMP GetCheckboxValue(DWORD field, BOOL* checked, PWSTR* label);
    IFACEMETHODIMP GetSubmitButtonValue(DWORD field, DWORD* adjacentTo);
    IFACEMETHODIMP GetComboBoxValueCount(DWORD field, DWORD* items, DWORD* selected);
    IFACEMETHODIMP GetComboBoxValueAt(DWORD field, DWORD item, PWSTR* value);
    IFACEMETHODIMP SetStringValue(DWORD field, PCWSTR value);
    IFACEMETHODIMP SetCheckboxValue(DWORD field, BOOL checked);
    IFACEMETHODIMP SetComboBoxSelectedValue(DWORD field, DWORD item);
    IFACEMETHODIMP CommandLinkClicked(DWORD field);
    IFACEMETHODIMP GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* response,
                                    CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* serialization,
                                    PWSTR* statusText,
                                    CREDENTIAL_PROVIDER_STATUS_ICON* statusIcon);
    IFACEMETHODIMP ReportResult(NTSTATUS status, NTSTATUS substatus, PWSTR* statusText,
                                CREDENTIAL_PROVIDER_STATUS_ICON* statusIcon);

    // True once Windows has reported a SUCCESSFUL logon for this credential.
    //
    // After that point the provider must stop offering a tile. Windows enumerates
    // credential providers again for any follow-up step - Windows Hello PIN
    // verification, for instance - and a tile still claiming the credential area leaves
    // that step with a label and nowhere to type.
    bool HasSucceeded() const { return _succeeded; }

    // True once the agent has delivered credentials, meaning LogonUI should submit
    // this tile without waiting for the user. Does not consume them.
    bool HasPendingCredentials();

    // A new QR arrived: update the tile image and status text in place.
    //
    // MUST be called on LogonUI's own thread. The provider guarantees that by having the
    // worker thread PostMessage, so this runs from LogonUI's message pump rather than
    // from the worker.
    void RefreshTile();

private:
    ~QrCredential();

    LONG _refs;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO _cpus;
    AgentClient* _agent;
    ICredentialProviderCredentialEvents* _events;
    bool _succeeded;

    // The bitmap currently handed to SetFieldBitmap.
    //
    // Two different ownership rules are in play and they are easy to conflate:
    //
    //   GetBitmapValue  - LogonUI TAKES ownership and frees the bitmap itself, so that
    //                     path must return a fresh one and not track it.
    //   SetFieldBitmap  - the caller KEEPS ownership. LogonUI holds the handle and
    //                     draws from it later.
    //
    // Deleting the bitmap right after SetFieldBitmap left LogonUI drawing from a
    // destroyed GDI object: sometimes a blank white tile, sometimes a stale QR that no
    // longer matched the session id in the status text.
    //
    // So the handle is retained here and only freed once its replacement is in place.
    HBITMAP _tileBitmap;
};
