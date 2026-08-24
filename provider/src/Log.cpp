#include "Log.h"

#include <shlobj.h>
#include <stdio.h>
#include <strsafe.h>

namespace {

// Guards the file handle. LogonUI calls into the provider from more than one thread,
// and the pipe client has its own worker thread.
CRITICAL_SECTION g_lock;
bool g_initialised = false;
wchar_t g_path[MAX_PATH] = {};

}  // namespace

namespace {
const wchar_t kSentinelPath[] = L"C:\\ProgramData\\QrUnlock\\loading";
}  // namespace

bool SafeModeTripped() {
    return GetFileAttributesW(kSentinelPath) != INVALID_FILE_ATTRIBUTES;
}

void SafeModeMarkLoading() {
    CreateDirectoryW(L"C:\\ProgramData\\QrUnlock", nullptr);

    HANDLE file = CreateFileW(kSentinelPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        // Flushed immediately: if we hang a moment later, the file must already be on
        // disk or the safety net does nothing.
        FlushFileBuffers(file);
        CloseHandle(file);
    }
}

void SafeModeMarkHealthy() {
    DeleteFileW(kSentinelPath);
}

void LogBootMarker(const wchar_t* text) {
    // Deliberately primitive: fixed path, no CRT string functions, no shell APIs.
    // Everything here is kernel32-only so it cannot deadlock under the loader lock.
    CreateDirectoryW(L"C:\\ProgramData\\QrUnlock", nullptr);

    HANDLE file = CreateFileW(L"C:\\ProgramData\\QrUnlock\\provider.log", FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    char line[256];
    int n = 0;

    // Hand-rolled narrowing; the payload is always ASCII.
    for (const wchar_t* p = text; *p && n < 200; p++) line[n++] = static_cast<char>(*p);

    const char suffix[] = " (boot marker)\r\n";
    for (int i = 0; suffix[i] && n < 250; i++) line[n++] = suffix[i];

    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(n), &written, nullptr);
    CloseHandle(file);
}

void LogInit() {
    if (g_initialised) return;

    InitializeCriticalSection(&g_lock);

    wchar_t* programData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &programData))) {
        wchar_t dir[MAX_PATH];
        StringCchPrintfW(dir, ARRAYSIZE(dir), L"%s\\QrUnlock", programData);

        // Fine if it already exists; any other failure just means we get no log, which
        // must never be fatal to the logon path.
        CreateDirectoryW(dir, nullptr);
        StringCchPrintfW(g_path, ARRAYSIZE(g_path), L"%s\\provider.log", dir);

        CoTaskMemFree(programData);
    }

    g_initialised = true;
    LogWrite(L"---- provider loaded (pid %lu) ----", GetCurrentProcessId());
}

void LogWrite(const wchar_t* format, ...) {
    if (!g_initialised || g_path[0] == L'\0') return;

    wchar_t message[1024];
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(message, ARRAYSIZE(message), format, args);
    va_end(args);

    SYSTEMTIME st;
    GetLocalTime(&st);

    wchar_t line[1200];
    StringCchPrintfW(line, ARRAYSIZE(line), L"%04d-%02d-%02d %02d:%02d:%02d.%03d  %s\r\n",
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                     st.wMilliseconds, message);

    EnterCriticalSection(&g_lock);

    // Opened and closed per write rather than held open. Slower, but it means the log
    // is complete and readable even if LogonUI is killed mid-session - which is exactly
    // the situation you most need the log for.
    HANDLE file = CreateFileW(g_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        // UTF-8 so the file opens cleanly in any editor.
        char utf8[2400];
        int bytes = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (bytes > 1) {
            DWORD written = 0;
            WriteFile(file, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr);
        }
        CloseHandle(file);
    }

    LeaveCriticalSection(&g_lock);
}
