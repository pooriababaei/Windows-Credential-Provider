#pragma once

#include <initguid.h>

// CLSID this credential provider registers under.
//
// It appears in three places that must agree exactly:
//   1. here
//   2. HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{CLSID}
//   3. HKLM\SOFTWARE\Classes\CLSID\{CLSID}\InprocServer32
//
// See scripts/install.ps1, which derives the registry entries from this value.
//
// {EFB5AA5C-34D7-4B92-B141-E0BD4B2E7D6A}
DEFINE_GUID(CLSID_QrCredentialProvider,
            0xefb5aa5c, 0x34d7, 0x4b92, 0xb1, 0x41, 0xe0, 0xbd, 0x4b, 0x2e, 0x7d, 0x6a);

#define QRCP_CLSID_STRING L"{EFB5AA5C-34D7-4B92-B141-E0BD4B2E7D6A}"
