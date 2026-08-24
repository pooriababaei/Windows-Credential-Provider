# QR Unlock — Windows login by scanning a QR code

> **Note:** This is a personal project / prototype, built for learning and
> experimentation. It is not production-ready and is not intended for real-world
> deployment or securing actual machines.

Unlock a Windows machine without typing on its keyboard. The lock screen shows a QR
code; scan it with a phone, approve the prompt, and Windows signs the user in.

---

## What it does

1. The machine is locked. A QR tile appears in the user list, alongside the account tiles
   — see [Where the tile appears](#where-the-tile-appears) for why it sits there rather
   than under *Sign-in options*.
2. The tile shows a QR encoding a session id.
3. The phone scans it — with the in-app scanner, or the built-in camera.
4. The phone shows Approve/Deny. On approve, it sends the stored credentials.
5. The Windows side hands them to LSA (Local Security Authority), which signs the user in.

No keyboard input on the locked machine at any point.

### Windows side

| | |
|---|---|
| Draws the QR into the credential tile | `provider/src/QrBitmap.cpp` |
| Encodes the session id into the QR | `agent/src/qr.js` |
| Holds one live session at a time | `agent/src/session.js` |
| Receives credentials and forwards them | `agent/src/server.js` → named pipe → `provider/src/AgentClient.cpp` |
| Submits them to Windows | `QrCredential::GetSerialization`, `provider/src/Kerb.cpp` |
| The credential provider itself | `provider/` — a DLL loaded by `LogonUI.exe` |

### Mobile side

| | |
|---|---|
| Runs in a mobile browser, nothing to install | React + Vite, served by the agent |
| Registration, and viewing/editing what is stored | `mobile/src/components/CredentialForm.jsx` |
| "Scan QR" button that opens the camera | `mobile/src/components/Scanner.jsx` |
| Reads the session out of the QR | `mobile/src/lib/url.js` |
| Approve/Deny prompt | `mobile/src/components/ApprovalDialog.jsx` |
| Sends the credentials on approval | `mobile/src/App.jsx` |
| Stores the last username/password | `mobile/src/lib/storage.js` |

---

## Choices worth calling out

**The QR holds the full app URL, not just the session id.** The session sits in the link's
`#` fragment, so scanning with the phone's built-in camera opens the app with the session
already loaded. The in-app "Scan QR" button is the primary path; this just removes
a step.

**The code on screen is replaced every 60 seconds.** A session expires on its own and the
tile swaps in a fresh QR, so a code photographed off the lock screen stops being useful
almost immediately.

**Windows only files a sign-in option under an account if the credential names that account,
by handing back its **SID**. This project doesn't, so Windows gives it a place of its own in
the user list instead of grouping it under *Sign-in options*. Returning a SID needs the ICredentialProviderCredential V2 interface, which this project doesn't implement.

---

## Architecture

```
┌──────────────────── Windows machine ────────────────────┐
│                                                         │
│   LogonUI.exe  (the lock screen)                        │
│     └── QrCredentialProvider.dll        C++   provider/ │
│              ▲                                          │
│              │  named pipe                              │
│              ▼                                          │
│   Agent                             Node.js      agent/ │
│     • owns the unlock session                           │
│     • generates the QR                                  │
│     • serves the mobile app + approval API              │
│              ▲                                          │
└──────────────┼──────────────────────────────────────────┘
               │  HTTPS via cloudflared tunnel
               ▼
        📱  Mobile web app              React     mobile/
```

Windows loads the DLL into `LogonUI.exe` and calls it to draw the tile and hand back
credentials. Everything else lives in the agent, which outlives it.

### Pipe protocol

One message per line. Three messages.

| Direction | Message |
|---|---|
| agent → DLL | `{"type":"qr","sessionId":"..","size":29,"modules":"0101…"}` |
| agent → DLL | `{"type":"credentials","username":"..","password":".."}` |
| DLL → agent | `{"type":"result","success":true}` |

The agent speaks first: connecting *is* the request for a code, so there's no handshake.
It sends a `qr` straight away, and another whenever a new session starts.

`credentials` follows when the phone approves. The DLL sends one message per unlock —
`result` — carrying what Windows decided.

The QR crosses as a **module matrix**, not an image. The DLL draws one rectangle per
module, so the code stays sharp at whatever size the tile turns out to be. Scaling a
pre-rendered image blurs the module edges, and blurry modules don't scan.

### Why the agent is a separate process from the DLL

`LogonUI.exe` destroys and recreates credential providers repeatedly while the lock
screen is up. A session living inside the DLL would die with it, taking the QR with it
mid-scan. Keeping the session in a long-lived process means it survives all of that.

It also keeps networking out of `LogonUI.exe`, where a crash costs the whole machine and
there is no debugger. So the DLL is kept lean.

---

## Security

- Sessions are **single-use** and expire after 60 seconds. A wrong password ends the
  session too — the next QR is a new one, so a scanned code is never worth a second guess.
- The QR is discarded as soon as the lock screen goes away.

### What is Not in place

**The password travels as plain JSON over HTTPS**, which is what the flow specifies.
HTTPS encrypts it in transit, but a safer design would not rely on that alone.

That would mean encrypting the body **inside** the request. The agent would put a
public key in the QR alongside the session id; the phone would read that key off the
screen with its camera and encrypt the credentials to it.

**The phone stores the password in plain text**, in `localStorage`, as the brief
specifies — another thing a production system would have to address.

---

## Running it

**Prerequisites:** Node 20+, and — for the credential provider — Visual Studio with the
C++ workload and the Windows SDK. `cloudflared` on `PATH` for the tunnel.
(`winget install Cloudflare.cloudflared`).

> **Take a VM snapshot before step 2.** A faulty credential provider can make a machine
> impossible to sign into. See [If the lock screen breaks](#if-the-lock-screen-breaks).

### 1. Install and build the web side

```bash
npm install
```

```bash
npm run build
```

### 2. Build and register the credential provider

Two scripts: `build.ps1` compiles the DLL, `install.ps1` puts it where Windows looks and
registers it. Take that snapshot before the second one.

**Build** — produces `QrCredentialProvider.dll` under `provider\build\`:

```bash
powershell -ExecutionPolicy Bypass -File provider\scripts\build.ps1
```

**Register** — copies the DLL to `C:\Program Files\QrUnlock` and writes the two registry
keys that put the tile on the lock screen. Must be run **as Administrator**:

```bash
powershell -ExecutionPolicy Bypass -File provider\scripts\install.ps1
```

To remove it again:

```bash
powershell -ExecutionPolicy Bypass -File provider\scripts\uninstall.ps1
```

### 3. Start the agent

```bash
npm run demo
```

Binds `127.0.0.1:8080`, opens the named pipe `\\.\pipe\qrcp-agent` (qrcp — QR credential
provider, the prefix used across the project), brings up an HTTPS tunnel, and prints the
public URL **as a QR code** — scan it to open the app on the phone without typing
anything.

Leave it running: the lock screen talks to it, so it has to be up before the machine is
locked.

#### Why there is a tunnel

The tunnel exists because the PC is a VM behind NAT, so the phone can't reach it directly,
and a tunnel was the more convenient option for a prototype. Browsers also won't let a
page use the camera unless it's served over HTTPS (localhost is exempt but not a LAN IP). The tunnel solves both: it connects
outward, so NAT stops mattering, and it comes with a real certificate.

### 4. Unlock

On the phone, enter the Windows username and password. Then press
<kbd>Win</kbd>+<kbd>L</kbd>, pick the QR tile from the user list, scan, and approve.

---

## Verifying - E2E Testing

```bash
npm run test:e2e --workspace agent
```

With the agent running, this plays the other two roles — credential provider over the
pipe, phone over HTTP — and walks the whole flow end to end.

---

## Credential provider

**[provider/README.md](provider/README.md)** walks through the whole thing: what a tile
is, the calls Windows makes and in what order, how the QR reaches the tile, and how the
credentials get submitted without a keypress.

## If the lock screen breaks

The provider guards against leaving the machine unsignable. It writes a marker file
(`C:\ProgramData\QrUnlock\loading`) before anything risky, and clears it once Windows asks
for its tiles. If the next load finds that file still there, the previous one never
finished — so the provider disables itself, leaving the normal sign-in options.
**So if the lock screen breaks, reboot.**


## Possible real world Arch

```
┌──────────────────────────────────────────────┐
│ 📱 PHONE                                     │
│    holds a device key — signs the approval,  │
│    never carries the password                │
└─────────────────────┬────────────────────────┘
                      │ signed approval
                      ▼
┌──────────────────────────────────────────────┐
│ ☁️ BROKER (cloud)                             │
│    mints and expires sessions, pairs         │
│    phone ↔ machine · never sees credentials  │
└─────────────────────┬────────────────────────┘
                      │ WebSocket, held open
                      ▼
┌──────────────────────────────────────────────┐
│ 🛡️ LOCAL AGENT — LocalSystem service         │
│    runs before login, so cold sign-in works  │
│    unseals the credential locally            │
└─────────────────────┬────────────────────────┘
                      │ named pipe
                      ▼
┌──────────────────────────────────────────────┐
│ 🔒 QrCredentialProvider.dll — in LogonUI     │
│    LogonUI recreates it constantly, so it    │
│    reconnects rather than being connected to │
└─────────────────────┬────────────────────────┘
                      │ GetSerialization()
                      ▼
┌──────────────────────────────────────────────┐
│ 🪪 LSA — authenticates · verdict returns up  │
└──────────────────────────────────────────────┘
```
The catch is that Node can't set permissions for who can access the pipe - can't change Discretionary Access Control List (DACL) for pipe when creating it so it stays on windows' Default and any process can access it;
So hardening the pipe is the reason the production local agent should rewritten in C# or C++.

