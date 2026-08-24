#pragma once

#include <windows.h>
#include <credentialprovider.h>
#include <ntsecapi.h>

// Packing credentials into the buffer LSA expects.
//
// GetSerialization must hand LogonUI a KERB_INTERACTIVE_UNLOCK_LOGON serialised into a
// single flat allocation. The subtlety is that the UNICODE_STRING members inside it must
// not contain real pointers - once the buffer crosses a process boundary those addresses
// are meaningless. Instead each Buffer field holds a byte OFFSET from the start of the
// blob, with the string data appended after the struct.
//
// These helpers mirror the ones in Microsoft's credential provider samples; the SDK
// itself does not ship them.

// Fills in a KERB_INTERACTIVE_UNLOCK_LOGON. The strings are referenced, not copied, so
// they must stay alive until Pack() is called.
HRESULT KerbLogonInit(PCWSTR domain, PCWSTR username, PCWSTR password,
                      CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                      KERB_INTERACTIVE_UNLOCK_LOGON* logon);

// Serialises into a single CoTaskMemAlloc'd blob with pointers rewritten as offsets.
// Caller owns *blob and frees it with CoTaskMemFree.
HRESULT KerbLogonPack(const KERB_INTERACTIVE_UNLOCK_LOGON& logon, BYTE** blob, DWORD* size);

// Splits "DOMAIN\user" into its parts. For a bare username the local computer name is
// used as the domain, which is what a local account needs.
HRESULT SplitDomainAndUsername(PCWSTR qualified, PWSTR domain, DWORD domainChars,
                               PWSTR username, DWORD usernameChars);
