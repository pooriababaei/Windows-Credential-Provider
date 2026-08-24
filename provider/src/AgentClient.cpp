#include "AgentClient.h"

#include <exception>

#include "third_party/picojson.h"

#include "Log.h"

namespace {

const wchar_t* kPipeName = L"\\\\.\\pipe\\qrcp-agent";

// How long to wait before retrying a failed connection. The agent may not have started
// yet (service start order isn't guaranteed), so retrying quietly is normal, not an error.
const DWORD kReconnectDelayMs = 2000;

// How often to check the pipe for incoming data.
const DWORD kPollIntervalMs = 50;

std::wstring Utf8ToWide(const char* data, int bytes) {
    if (bytes <= 0) return std::wstring();

    int needed = MultiByteToWideChar(CP_UTF8, 0, data, bytes, nullptr, 0);
    if (needed <= 0) return std::wstring();

    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, data, bytes, &out[0], needed);
    return out;
}

std::string WideToUtf8(const std::wstring& in) {
    if (in.empty()) return std::string();

    int needed = WideCharToMultiByte(CP_UTF8, 0, in.c_str(), static_cast<int>(in.size()),
                                     nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return std::string();

    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, in.c_str(), static_cast<int>(in.size()), &out[0], needed,
                        nullptr, nullptr);
    return out;
}

}  // namespace

void AgentClient::Start(void* context, ChangedCallback onChanged) {
    _context = context;
    _onChanged = onChanged;
    _stopping = false;

    InitializeCriticalSection(&_lock);
    _lockReady = true;

    // Manual-reset so every blocking wait sees the stop request.
    _stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    _thread = CreateThread(nullptr, 0, ThreadProc, this, 0, nullptr);
    if (!_thread) LogWrite(L"failed to start agent thread: %lu", GetLastError());
}

void AgentClient::Stop() {
    _stopping = true;
    if (_stopEvent) SetEvent(_stopEvent);

    // Closing the pipe unblocks any ReadFile the worker is parked in. Without this the
    // thread would sit in a blocking read until the agent happened to send something,
    // and LogonUI would stall waiting for it.
    HANDLE pipe = _pipe;
    _pipe = INVALID_HANDLE_VALUE;
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);

    if (_thread) {
        // Bounded wait: never let a stuck worker hold up the logon UI.
        if (WaitForSingleObject(_thread, 2000) == WAIT_TIMEOUT) {
            LogWrite(L"agent thread did not exit within 2s");
        }
        CloseHandle(_thread);
        _thread = nullptr;
    }

    if (_stopEvent) {
        CloseHandle(_stopEvent);
        _stopEvent = nullptr;
    }

    if (_lockReady) {
        DeleteCriticalSection(&_lock);
        _lockReady = false;
    }
}

DWORD WINAPI AgentClient::ThreadProc(LPVOID param) {
    // An exception escaping a thread procedure terminates the process. This thread lives
    // inside LogonUI.exe, so that would take the logon screen down. Everything below
    // parses untrusted-ish input and allocates, so the catch-all is not theoretical.
    try {
        static_cast<AgentClient*>(param)->Run();
    } catch (const std::exception& e) {
        LogWrite(L"agent thread threw: %S", e.what());
    } catch (...) {
        LogWrite(L"agent thread threw an unknown exception");
    }
    return 0;
}

bool AgentClient::ConnectOnce() {
    HANDLE pipe = CreateFileW(kPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return false;

    _pipe = pipe;
    _connected = true;
    LogWrite(L"connected to agent");

    // Nothing to announce - the agent sends a QR as soon as we connect.
    return true;
}

void AgentClient::Run() {
    std::string buffer;

    while (!_stopping) {
        if (!ConnectOnce()) {
            // Agent not up yet. Expected during boot - wait and retry rather than
            // treating it as an error.
            if (WaitForSingleObject(_stopEvent, kReconnectDelayMs) == WAIT_OBJECT_0) break;
            continue;
        }

        buffer.clear();

        // Read until the pipe breaks, then fall through to reconnect.
        while (!_stopping) {
            char chunk[4096];
            DWORD read = 0;

            // Only call ReadFile when data is already waiting.
            DWORD available = 0;
            if (!PeekNamedPipe(_pipe, nullptr, 0, nullptr, &available, nullptr)) {
                break;  // pipe closed or broken - reconnect
            }

            if (available == 0) {
                // Nothing to read. Wake early if we are being shut down.
                if (WaitForSingleObject(_stopEvent, kPollIntervalMs) == WAIT_OBJECT_0) break;
                continue;
            }

            if (!ReadFile(_pipe, chunk, sizeof(chunk), &read, nullptr) || read == 0) break;

            buffer.append(chunk, read);

            // Messages are newline-delimited; a single read can contain a partial
            // message, several messages, or both.
            size_t start = 0;
            for (;;) {
                size_t nl = buffer.find('\n', start);
                if (nl == std::string::npos) break;

                const std::string line(buffer.data() + start, nl - start);
                if (!line.empty()) HandleMessage(line);
                start = nl + 1;
            }
            buffer.erase(0, start);

            // Defend against a peer that never sends a newline.
            if (buffer.size() > 256 * 1024) {
                LogWrite(L"oversized pipe message, dropping connection");
                break;
            }
        }

        _connected = false;

        HANDLE pipe = _pipe;
        _pipe = INVALID_HANDLE_VALUE;
        if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);

        if (_stopping) break;

        LogWrite(L"agent connection lost, reconnecting");
        if (WaitForSingleObject(_stopEvent, kReconnectDelayMs) == WAIT_OBJECT_0) break;
    }

    LogWrite(L"agent thread exiting");
}

void AgentClient::HandleMessage(const std::string& line) {
    picojson::value parsed;
    const std::string parseError = picojson::parse(parsed, line);

    if (!parseError.empty() || !parsed.is<picojson::object>()) {
        LogWrite(L"unparseable pipe message");
        return;
    }

    const picojson::object& msg = parsed.get<picojson::object>();

    // Reads a string field and converts it to wide. Returns false if absent or not a
    // string, so a malformed message is rejected rather than half-applied.
    auto readString = [&msg](const char* key, std::wstring& out) -> bool {
        const auto it = msg.find(key);
        if (it == msg.end() || !it->second.is<std::string>()) return false;

        const std::string& utf8 = it->second.get<std::string>();
        out = Utf8ToWide(utf8.data(), static_cast<int>(utf8.size()));
        return true;
    };

    auto readNumber = [&msg](const char* key, double& out) -> bool {
        const auto it = msg.find(key);
        if (it == msg.end() || !it->second.is<double>()) return false;

        out = it->second.get<double>();
        return true;
    };

    std::wstring type;
    if (!readString("type", type)) return;

    if (type == L"qr") {
        std::wstring modules, sessionId;
        double sizeValue = 0;

        if (!readString("modules", modules) || !readNumber("size", sizeValue) ||
            !readString("sessionId", sessionId)) {
            LogWrite(L"malformed qr message");
            return;
        }

        const long long size = static_cast<long long>(sizeValue);

        // Sanity-check before we trust these dimensions for drawing.
        if (size <= 0 || size > 200 ||
            modules.size() != static_cast<size_t>(size * size)) {
            LogWrite(L"qr dimensions inconsistent (size=%lld, modules=%zu)", size,
                     modules.size());
            return;
        }

        EnterCriticalSection(&_lock);
        _qr.size = static_cast<int>(size);

        // Narrow wchar_t -> char explicitly. The matrix is only ever '0' and '1', but
        // an implicit iterator-range assign would silently truncate any other code unit;
        // normalising each character means a corrupt payload draws wrong rather than
        // producing arbitrary bytes.
        _qr.modules.resize(modules.size());
        for (size_t i = 0; i < modules.size(); i++) {
            _qr.modules[i] = (modules[i] == L'1') ? '1' : '0';
        }

        _qr.sessionId = sessionId;
        _qr.valid = true;
        LeaveCriticalSection(&_lock);

        LogWrite(L"qr received: session %s, %lld modules square", sessionId.c_str(), size);

    } else if (type == L"credentials") {
        std::wstring username, password;
        if (!readString("username", username) || !readString("password", password)) {
            LogWrite(L"malformed credentials message");
            return;
        }

        EnterCriticalSection(&_lock);
        _credentials.username = username;
        _credentials.password = password;
        _hasCredentials = true;
        LeaveCriticalSection(&_lock);

        // Username only - never the password.
        LogWrite(L"credentials received for \"%s\"", username.c_str());

    } else {
        return;  // unknown type - ignore rather than fail
    }

    // Notify the provider, saying WHICH thing happened. The distinction matters: the QR
    // path fires almost immediately and must not disturb LogonUI's enumeration, while
    // the credentials path fires much later and is allowed to force one.
    if (_onChanged) {
        _onChanged(_context, type == L"credentials" ? AgentEvent::CredentialsReady
                                                    : AgentEvent::QrUpdated);
    }
}

bool AgentClient::GetQr(QrData& out) {
    if (!_lockReady) return false;

    EnterCriticalSection(&_lock);
    bool valid = _qr.valid;
    if (valid) out = _qr;
    LeaveCriticalSection(&_lock);

    return valid;
}

bool AgentClient::TakeCredentials(Credentials& out) {
    if (!_lockReady) return false;

    EnterCriticalSection(&_lock);
    bool has = _hasCredentials;
    if (has) {
        out = _credentials;

        _credentials.username.clear();
        _credentials.password.clear();
        _hasCredentials = false;
    }
    LeaveCriticalSection(&_lock);

    return has;
}

bool AgentClient::HasCredentials() {
    if (!_lockReady) return false;

    EnterCriticalSection(&_lock);
    const bool has = _hasCredentials;
    LeaveCriticalSection(&_lock);

    return has;
}

void AgentClient::ReportResult(bool success, const wchar_t* error) {
    std::string json = "{\"type\":\"result\",\"success\":";
    json += success ? "true" : "false";

    if (!success && error) {
        // Error text is ours, not user input, so a plain embed is safe here.
        json += ",\"error\":\"";
        json += WideToUtf8(error);
        json += "\"";
    }
    json += "}\n";

    Send(json);
}

void AgentClient::Send(const std::string& utf8Line) {
    HANDLE pipe = _pipe;
    if (pipe == INVALID_HANDLE_VALUE) return;

    DWORD written = 0;
    if (!WriteFile(pipe, utf8Line.data(), static_cast<DWORD>(utf8Line.size()), &written,
                   nullptr)) {
        LogWrite(L"pipe write failed: %lu", GetLastError());
    }
}
