#pragma once

#include <windows.h>

// File logging to C:\ProgramData\QrUnlock\provider.log.
//
// This code runs inside LogonUI.exe on the secure desktop: no console, no stdout, and
// attaching a debugger is awkward. The log file is the primary debugging tool.
//
// NEVER log a password. Usernames are fine.

void LogInit();
void LogWrite(const wchar_t* format, ...);

// Loader-lock-safe marker, usable from DllMain where the full logger is not. Uses only
// kernel32 calls and a hard-coded path, so nothing here can trigger a DLL load.
//
// Answers "did LogonUI even load us?" - without it, a provider that fails before
// DllGetClassObject looks identical to one that was never registered.
void LogBootMarker(const wchar_t* text);

// Self-disable safety net.
//
// A sentinel file is written when a usage scenario is accepted and deleted once LogonUI
// has enumerated our credential. Finding it already present at load means the previous
// attempt hung between those points, so the provider stands down and the logon screen
// returns to normal on the next boot.

bool SafeModeTripped();
void SafeModeMarkLoading();
void SafeModeMarkHealthy();

// Logs a failing HRESULT with the expression that produced it.
#define LOG_HR(expr)                                             \
    do {                                                         \
        HRESULT _hr = (expr);                                    \
        if (FAILED(_hr)) LogWrite(L"%S failed: 0x%08X", #expr, _hr); \
    } while (0)

// Exception firewall for COM entry points.
//
// An exception escaping into LogonUI.exe is an unhandled exception in a system process,
// which takes the logon screen down. Returning a failing HRESULT means the worst case is
// a missing tile.
#define QRCP_GUARD_BEGIN try {

// The parameter is `label`, NOT `what` - naming it `what` makes the macro rewrite
// `e.what()` into `e."GetStringValue"()` at every call site.
#define QRCP_GUARD_END(label)                                   \
    }                                                           \
    catch (const std::exception& _qrcpEx) {                     \
        LogWrite(L"%S threw: %S", label, _qrcpEx.what());       \
        return E_FAIL;                                          \
    }                                                           \
    catch (...) {                                               \
        LogWrite(L"%S threw an unknown exception", label);      \
        return E_FAIL;                                          \
    }
