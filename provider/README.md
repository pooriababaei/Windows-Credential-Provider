# The Windows credential provider

How the lock-screen half works. The main [README](../README.md) covers the project as a
whole; this is the part that needed the most explaining.

---

## Terminology

Every way of signing in on the Windows lock screen — a password, a PIN, a smart card —
comes from a **credential provider**: a COM DLL that Windows loads to collect credentials.
On the lock screen the host is `LogonUI.exe`;

Each provider contributes one or more **credential tiles**. A credential tile is a single
sign-in option: the password box is one, the PIN is another, and this project adds a third
showing a QR code.

Windows also calls an account's whole entry on the logon screen a "user tile". Everywhere below, "tile"
means the credential tile.

A tile is built from **fields** — this one has four:

| Field | |
|---|---|
| `QRF_TILE_IMAGE (CPFT_TILE_IMAGE)` | the QR code |
| `QRF_LARGE_TEXT (CPFT_LARGE_TEXT)` | "Scan QR on the client device to login" |
| `QRF_STATUS (CPFT_SMALL_TEXT)` | progress — waiting for a session, then the session id |

## The two objects

| | |
|---|---|
| **The provider** — `QrProvider` | the class Windows registers. It asks each instance which tiles exist — and builds a fresh instance every time LogonUI reloads. |
| **The credential** — `QrCredential` | one per tile. Windows asks it what to draw, and eventually for the username and password. |

---

## How Windows drives it

Windows owns both objects and calls into them in two groups: once when the lock screen
appears, and again when something is submitted.

**When the lock screen appears** — Windows works out what to draw:

| Call | Meaning |
|---|---|
| `SetUsageScenario` | "I'm loading this provider, and here's why" — signing in, unlocking, and a few others. This one handles those two and returns `E_NOTIMPL` for the rest. |
| `Advise` | "here's how to call me back" — Windows hands over an interface the provider stores for later |
| `GetCredentialCount` | "how many tiles are there?" |
| `GetCredentialAt` | "give me tile *n*" |
| `GetFieldDescriptorAt` | "what fields does it have?" |
| `GetStringValue`, `GetBitmapValue` | "what goes in each field?" |

Because `SetUsageScenario` is the initialisation call, that is where this provider
creates the credential object (tile) and starts the worker thread that talks to the
agent.

**When something is submitted** — seconds later, or never:

| Call | Meaning |
|---|---|
| `GetSerialization` | "give me the credentials to sign in with" |
| `ReportResult` | "here's what happened when I tried them" |

Normally a keypress is what makes Windows ask. Going the other way, this provider can only
say two things, through the interfaces `Advise` handed over:

| The provider may say | Using |
|---|---|
| "change this tile's picture or text" | `SetFieldBitmap()`, `SetFieldString()` |
| "re-enumerate my credentials" | `CredentialsChanged()` |

**Neither carries a credential. There is no "submit these" call.** With the credentials
arriving from a phone and no keypress to trigger anything, making Windows come and ask is
[most of what follows](#getting-the-credentials-submitted).

---

## Getting the QR onto the tile

The tile exists before the QR does. The credential tile and fields is created in `SetUsageScenario`,
while a worker thread is still off connecting to the agent, so when Windows calls
`GetBitmapValue` the code may or may not have arrived yet.

Both have to work. If the QR is there, `GetBitmapValue` returns it; if not, it returns a
placeholder and `SetFieldBitmap` pushes the real one in when it lands. That same push is
what swaps in a fresh code when a session expires.

## Getting the credentials submitted

Since nothing can push a credential, the provider makes Windows come and ask:

| | |
|---|---|
| provider → Windows | "something changed, come ask me again" — `CredentialsChanged()` |
| Windows → provider | "how many tiles, which is default, submit it now?" — `GetCredentialCount()` |
| provider → Windows | "one, the first, **and yes — submit it now**" — `autoLogonWithDefault = TRUE` |
| Windows → provider | "give me the credentials" — `GetSerialization()` |

`autoLogonWithDefault` is the third out-parameter of `GetCredentialCount`, and it is the
whole trick: setting it means *treat this as though the user pressed Enter*. Windows then
calls `GetSerialization` with no user interaction at all.

`GetSerialization` fills in a `KERB_INTERACTIVE_UNLOCK_LOGON` — the structure Windows
expects a username and password in — and hands it over. **Nothing here checks the
password.** Windows does, then calls `ReportResult` with the verdict, which goes back
down the pipe to the agent and on to the phone.

---

## Files

```
src/
  Dll.cpp            COM entry points and the class factory
  QrProvider.cpp     ICredentialProvider - which tiles exist
  QrCredential.cpp   one tile - fields, bitmap, GetSerialization
  AgentClient.cpp    named pipe client, worker thread
  Kerb.cpp           KERB_INTERACTIVE_UNLOCK_LOGON packing
  QrBitmap.cpp       module matrix -> HBITMAP
  Log.cpp            file logging
scripts/             build / install / uninstall
```
