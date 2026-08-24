#pragma once

#include <windows.h>

#include <string>

// Client for the agent's named pipe.
//
// The agent is the server and we are the client, because LogonUI destroys and recreates
// credential providers constantly (display sleep, tile switch, Ctrl+Alt+Del, after every
// failed logon). We must be the side that reconnects; the agent - and the unlock session
// - outlives all of it.
//
// All network, QR generation and crypto work happens in the agent. This class only moves
// bytes and parses a few fields, which is deliberate: the less code running inside
// LogonUI.exe, the smaller the blast radius when something goes wrong.

struct QrData {
    int size = 0;              // grid width in modules
    std::string modules;       // size*size chars of '0'/'1', row-major, '1' = dark
    std::wstring sessionId;
    bool valid = false;
};

struct Credentials {
    std::wstring username;
    std::wstring password;
};

// What the agent just told us. The two cases must be handled very differently.
enum class AgentEvent {
    // A new QR arrived. Milliseconds after startup, while LogonUI may still be
    // enumerating providers. Handled with an in-place field update - forcing a
    // re-enumeration here means re-entering enumeration while it is already running.
    QrUpdated,

    // The phone approved and credentials are waiting. Only ever happens seconds later,
    // after a human scanned and tapped, when LogonUI is idle. This is the one case that
    // legitimately needs CredentialsChanged, because auto-logon requires re-enumeration.
    CredentialsReady,
};

class AgentClient {
public:
    // Fired on the worker thread.
    using ChangedCallback = void (*)(void* context, AgentEvent event);

    void Start(void* context, ChangedCallback onChanged);
    void Stop();

    // Copies the current QR, if any. Thread-safe.
    bool GetQr(QrData& out);

    // Returns pending credentials exactly once, then clears them. Thread-safe.
    bool TakeCredentials(Credentials& out);

    // True if credentials are waiting, WITHOUT consuming them. LogonUI asks "should I
    // submit this tile?" several times before actually calling GetSerialization, so the
    // question has to be answerable without destroying the answer.
    bool HasCredentials();

    // Tells the agent whether LSA accepted the credentials, so it can retire the
    // session or offer a fresh QR.
    void ReportResult(bool success, const wchar_t* error);

    bool IsConnected() const { return _connected; }

private:
    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool ConnectOnce();
    // Takes the raw UTF-8 line. picojson parses UTF-8 directly, so only the extracted
    // values get converted to wide - not the whole message.
    void HandleMessage(const std::string& line);
    void Send(const std::string& utf8Line);

    HANDLE _pipe = INVALID_HANDLE_VALUE;
    HANDLE _thread = nullptr;
    HANDLE _stopEvent = nullptr;

    CRITICAL_SECTION _lock = {};
    bool _lockReady = false;

    QrData _qr;
    Credentials _credentials;
    bool _hasCredentials = false;

    volatile bool _connected = false;
    volatile bool _stopping = false;

    void* _context = nullptr;
    ChangedCallback _onChanged = nullptr;
};
