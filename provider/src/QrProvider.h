#pragma once

#include <windows.h>
#include <credentialprovider.h>

#include "AgentClient.h"
#include "QrCredential.h"

// The credential provider itself.
//
//
// Credentials arrive from a phone, not a keypress, so something has to make LogonUI
// submit a tile the user never touched:
//
//   1. agent delivers credentials over the pipe (on our worker thread)
//   2. we call ICredentialProviderEvents::CredentialsChanged()
//   3. LogonUI re-enumerates and calls GetCredentialCount() again
//   4. we return *autoLogonWithDefault = TRUE, pointing at our credential
//   5. LogonUI calls GetSerialization() on it immediately, with no user interaction
//
// GETTING ONTO THE RIGHT THREAD
//
// Steps 2 and the tile refresh both call interfaces LogonUI handed us on its own thread.
// Those interfaces CANNOT be marshalled - retrieving one from the COM Global Interface
// Table and calling it from the worker thread fails with REGDB_E_IIDNOTREG, because no
// proxy/stub is registered for them. Calling them raw from another thread is undefined,
// and the plausible symptom is a hung LogonUI: a logon screen that renders nothing.
//
// So the provider owns a message-only window created on LogonUI's thread. The worker
// posts to it; LogonUI's own message pump dispatches the callback; the COM calls happen
// on the thread that owns the interfaces.
//
// PostMessage is asynchronous, which matters as much as the thread affinity: a QR
// arrives ~6ms after Advise, while LogonUI is still enumerating. A synchronous call
// there would re-enter enumeration mid-flight. A posted message is simply handled after
// LogonUI finishes what it is doing.
class QrProvider : public ICredentialProvider {
public:
    QrProvider();

    IFACEMETHODIMP_(ULONG) AddRef();
    IFACEMETHODIMP_(ULONG) Release();
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv);

    // ICredentialProvider
    IFACEMETHODIMP SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD flags);
    IFACEMETHODIMP SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* cs);
    IFACEMETHODIMP Advise(ICredentialProviderEvents* events, UINT_PTR context);
    IFACEMETHODIMP UnAdvise();
    IFACEMETHODIMP GetFieldDescriptorCount(DWORD* count);
    IFACEMETHODIMP GetFieldDescriptorAt(DWORD index,
                                        CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** descriptor);
    IFACEMETHODIMP GetCredentialCount(DWORD* count, DWORD* defaultIndex,
                                      BOOL* autoLogonWithDefault);
    IFACEMETHODIMP GetCredentialAt(DWORD index, ICredentialProviderCredential** credential);

    // Called from the agent's worker thread when a QR or credentials arrive.
    static void OnAgentChanged(void* context, AgentEvent event);

private:
    ~QrProvider();

    void ReleaseCredential();

    // Message-only window used to hop from the worker thread onto LogonUI's thread.
    bool CreateMessageWindow();
    void DestroyMessageWindow();
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    LONG _refs;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO _cpus;
    QrCredential* _credential;
    ICredentialProviderEvents* _events;
    UINT_PTR _adviseContext;

    HWND _messageWindow;

    AgentClient _agent;
    bool _agentStarted;
};
