#include "Kerb.h"

#include <strsafe.h>

#include "Log.h"

namespace {

// Points a UNICODE_STRING at an existing buffer without copying.
// Length excludes the terminator; MaximumLength includes it.
void UnicodeStringInit(PCWSTR source, UNICODE_STRING* target) {
    if (!source) {
        ZeroMemory(target, sizeof(*target));
        return;
    }

    size_t chars = 0;
    if (FAILED(StringCchLengthW(source, USHRT_MAX / sizeof(wchar_t), &chars))) {
        ZeroMemory(target, sizeof(*target));
        return;
    }

    target->Length = static_cast<USHORT>(chars * sizeof(wchar_t));
    target->MaximumLength = static_cast<USHORT>((chars + 1) * sizeof(wchar_t));
    target->Buffer = const_cast<PWSTR>(source);
}

// Appends one string's bytes to the blob and rewrites its Buffer as an offset.
void AppendString(const UNICODE_STRING& source, UNICODE_STRING* target, BYTE* base,
                  BYTE** cursor) {
    target->Length = source.Length;
    target->MaximumLength = source.Length;

    if (source.Length > 0) {
        CopyMemory(*cursor, source.Buffer, source.Length);

        // The offset, stored in a pointer-typed field. LSA expects exactly this.
        target->Buffer = reinterpret_cast<PWSTR>(*cursor - base);
        *cursor += source.Length;
    } else {
        target->Buffer = nullptr;
    }
}

}  // namespace

HRESULT KerbLogonInit(PCWSTR domain, PCWSTR username, PCWSTR password,
                      CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                      KERB_INTERACTIVE_UNLOCK_LOGON* logon) {
    if (!logon) return E_INVALIDARG;

    ZeroMemory(logon, sizeof(*logon));

    // The message type must match the scenario. Submitting an interactive-logon message
    // while unlocking (or the reverse) is rejected by LSA.
    switch (cpus) {
        case CPUS_UNLOCK_WORKSTATION:
            logon->Logon.MessageType = KerbWorkstationUnlockLogon;
            break;
        case CPUS_LOGON:
            logon->Logon.MessageType = KerbInteractiveLogon;
            break;
        default:
            return E_INVALIDARG;
    }

    UnicodeStringInit(domain, &logon->Logon.LogonDomainName);
    UnicodeStringInit(username, &logon->Logon.UserName);
    UnicodeStringInit(password, &logon->Logon.Password);

    return S_OK;
}

HRESULT KerbLogonPack(const KERB_INTERACTIVE_UNLOCK_LOGON& logon, BYTE** blob, DWORD* size) {
    if (!blob || !size) return E_INVALIDARG;

    *blob = nullptr;
    *size = 0;

    const DWORD total = sizeof(KERB_INTERACTIVE_UNLOCK_LOGON) +
                        logon.Logon.LogonDomainName.Length +
                        logon.Logon.UserName.Length +
                        logon.Logon.Password.Length;

    // CoTaskMemAlloc specifically: LogonUI frees this with CoTaskMemFree.
    BYTE* buffer = static_cast<BYTE*>(CoTaskMemAlloc(total));
    if (!buffer) return E_OUTOFMEMORY;

    ZeroMemory(buffer, total);

    KERB_INTERACTIVE_UNLOCK_LOGON* packed =
        reinterpret_cast<KERB_INTERACTIVE_UNLOCK_LOGON*>(buffer);

    // LogonId must be zero - LSA fills it in.
    packed->Logon.MessageType = logon.Logon.MessageType;

    BYTE* cursor = buffer + sizeof(KERB_INTERACTIVE_UNLOCK_LOGON);

    AppendString(logon.Logon.LogonDomainName, &packed->Logon.LogonDomainName, buffer, &cursor);
    AppendString(logon.Logon.UserName, &packed->Logon.UserName, buffer, &cursor);
    AppendString(logon.Logon.Password, &packed->Logon.Password, buffer, &cursor);

    *blob = buffer;
    *size = total;
    return S_OK;
}

HRESULT SplitDomainAndUsername(PCWSTR qualified, PWSTR domain, DWORD domainChars,
                               PWSTR username, DWORD usernameChars) {
    if (!qualified || !domain || !username) return E_INVALIDARG;

    const wchar_t* backslash = wcschr(qualified, L'\\');

    if (backslash) {
        const size_t domainLen = static_cast<size_t>(backslash - qualified);
        if (domainLen == 0 || domainLen >= domainChars) return E_INVALIDARG;

        CopyMemory(domain, qualified, domainLen * sizeof(wchar_t));
        domain[domainLen] = L'\0';

        // ".\user" is shorthand for the local machine; expand it so LSA doesn't have to
        // guess.
        if (wcscmp(domain, L".") == 0) {
            DWORD chars = domainChars;
            if (!GetComputerNameW(domain, &chars)) return HRESULT_FROM_WIN32(GetLastError());
        }

        return StringCchCopyW(username, usernameChars, backslash + 1);
    }

    // A UPN (user@domain) is left intact - LSA resolves it, and splitting it would break
    // Microsoft account and Azure AD sign-ins.
    if (wcschr(qualified, L'@')) {
        domain[0] = L'\0';
        return StringCchCopyW(username, usernameChars, qualified);
    }

    // Bare username: a local account on this machine.
    DWORD chars = domainChars;
    if (!GetComputerNameW(domain, &chars)) return HRESULT_FROM_WIN32(GetLastError());

    return StringCchCopyW(username, usernameChars, qualified);
}
