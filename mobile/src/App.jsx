/**
 * App shell and flow orchestration.
 *
 * Screens:
 *   home     - shows stored credentials (or prompts to register) + "Scan QR"
 *   form     - register / edit credentials
 *   scanning - camera is live
 *   result   - outcome of an approval
 *
 * An approval prompt can be triggered two ways:
 *   1. the in-app scanner finds a code
 *   2. the page was opened directly from a QR scanned with the phone's native camera
 *      app, so the session arrives in the URL fragment on first load
 */

import { useCallback, useEffect, useState } from 'react';

import CredentialForm from './components/CredentialForm.jsx';
import Scanner from './components/Scanner.jsx';
import ApprovalDialog from './components/ApprovalDialog.jsx';

import { loadCredentials, saveCredentials, clearCredentials } from './lib/storage.js';
import { extractSessionFromURL } from './lib/url.js';

/**
 * Polls the agent until Windows reports whether the credentials worked.
 *
 * The wait is generous because a real sign-in is not instant - Windows has to
 * authenticate and then load the user profile.
 *
 * @returns {Promise<'success'|'failure'|'timeout'>}
 */
async function waitForVerdict(sessionId, timeoutMs = 45_000, intervalMs = 1000) {
  const deadline = Date.now() + timeoutMs;

  while (Date.now() < deadline) {
    try {
      const res = await fetch(`/api/session/${sessionId}/result`);

      if (res.status === 200) {
        const body = await res.json();
        return body.success ? 'success' : 'failure';
      }
      // 202 means "not decided yet" - keep waiting.
    } catch {
      // The tunnel can drop briefly while the machine signs in; keep polling.
    }

    await new Promise((resolve) => setTimeout(resolve, intervalMs));
  }

  return 'timeout';
}

export default function App() {
  const [credentials, setCredentials] = useState(() => loadCredentials());
  const [screen, setScreen] = useState(() => (loadCredentials() ? 'home' : 'form'));

  /** The scanned session awaiting approval, or null. */
  const [scannedSession, setScannedSession] = useState(null);
  const [busy, setBusy] = useState(false);
  const [result, setResult] = useState(null);

  /**
   * Picks up a session from the URL, for when the QR was scanned with the phone's own
   * camera app instead of our scanner.
   *
   * The listener is there because the app may already be open: the browser then reuses
   * the tab and only changes the URL, so nothing remounts and reading on mount alone
   * would miss it.
   *
   * The session is cleared out of the URL once read, so refreshing doesn't ask again.
   */
  useEffect(() => {
    function consumeFragment() {
      const fromUrl = extractSessionFromURL(window.location.href);
      if (!fromUrl) return;

      window.history.replaceState(null, '', window.location.pathname + window.location.search);
      setScannedSession(fromUrl);
    }

    consumeFragment();

    window.addEventListener('hashchange', consumeFragment);
    return () => window.removeEventListener('hashchange', consumeFragment);
  }, []);

  const handleScan = useCallback((text) => {
    const session = extractSessionFromURL(text);
    if (!session) return;

    setScannedSession(session);
    setScreen('home');
  }, []);

  /**
   * Confirms the session is still alive, then posts the credentials.
   *
   */
  async function approve() {
    if (!scannedSession || !credentials) return;

    const sessionId = scannedSession.sessionId;

    setBusy(true);

    try {

      const res = await fetch(`/api/session/${sessionId}/approve`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          sessionId,
          username: credentials.username,
          password: credentials.password,
        }),
      });

      if (!res.ok) {
        const body = await res.json().catch(() => ({}));
        setResult({ ok: false, message: body.error ?? 'The unlock request was rejected.' });
        setScannedSession(null);
        setScreen('result');
        return;
      }

      // A 200 here only means the credentials arrived - Windows has not
      // tried them yet. Announcing success now would claim it worked even when the
      // stored password is wrong and the machine never unlocks.
      //
      // Show the waiting state and dismiss the dialog FIRST, so the user isn't staring
      // at a frozen "Sending..." button for the length of a real sign-in.
      setResult({ ok: null, message: 'Sent. Waiting for Windows to sign in…' });
      setScannedSession(null);
      setBusy(false);
      setScreen('result');

      const verdict = await waitForVerdict(sessionId);

      if (verdict === 'success') {
        setResult({ ok: true, message: 'Signed in. The machine is unlocked.' });
      } else if (verdict === 'failure') {
        setResult({
          ok: false,
          message:
            'Windows rejected those credentials. Check the username and password saved ' +
            'on this device.',
        });
      } else {
        // No answer in time. Deliberately not phrased as success.
        setResult({
          ok: false,
          message: 'No response from the machine. It may still be signing in - check the screen.',
        });
      }
    } catch (err) {
      // Network failure, or the tunnel went down mid-request.
      setResult({ ok: false, message: `Could not reach the machine: ${err.message}` });
      setScannedSession(null);
      setScreen('result');
    } finally {
      setBusy(false);
    }
  }

  function deny() {
    setScannedSession(null);
    setResult({ ok: false, message: 'Request denied. Nothing was sent.' });
    setScreen('result');
  }

  function handleSave(next) {
    saveCredentials(next);
    setCredentials(next);
    setScreen('home');
  }

  function handleForget() {
    clearCredentials();
    setCredentials(null);
    setScreen('form');
  }

  return (
    <div className="app">
      <header className="app__header">
        <h1 className="app__title">QR Unlock</h1>
        <p className="app__tagline">Sign in to Windows without touching the keyboard</p>
      </header>

      <main className="app__main">
        {screen === 'form' && (
          <CredentialForm
            existing={credentials}
            onSave={handleSave}
            onCancel={credentials ? () => setScreen('home') : null}
          />
        )}

        {screen === 'scanning' && (
          <Scanner onScan={handleScan} onCancel={() => setScreen('home')} />
        )}

        {screen === 'home' && (
          <div className="card">
            {credentials ? (
              <>
                <h2 className="card__title">Registered</h2>
                <p className="card__subtitle">
                  Signing in as <strong>{credentials.username}</strong>
                </p>

                <div className="card__actions">
                  <button
                    type="button"
                    className="btn btn--primary btn--wide"
                    onClick={() => setScreen('scanning')}
                  >
                    Scan QR
                  </button>
                </div>

                <div className="card__actions card__actions--secondary">
                  <button type="button" className="btn btn--ghost" onClick={() => setScreen('form')}>
                    Edit credentials
                  </button>
                  <button type="button" className="btn btn--danger" onClick={handleForget}>
                    Forget
                  </button>
                </div>
              </>
            ) : (
              <>
                <h2 className="card__title">Not registered</h2>
                <p className="card__subtitle">Add your Windows credentials to get started.</p>
                <button
                  type="button"
                  className="btn btn--primary btn--wide"
                  onClick={() => setScreen('form')}
                >
                  Add credentials
                </button>
              </>
            )}
          </div>
        )}

        {screen === 'result' && result && (
          <div className="card">
            {/* Three states, not two: ok === null means Windows has not ruled yet. */}
            <h2 className="card__title">
              {result.ok === null ? 'Signing in…' : result.ok ? 'Unlocked' : 'Not signed in'}
            </h2>

            <p
              className={`alert ${
                result.ok === null ? 'alert--pending' : result.ok ? 'alert--ok' : 'alert--error'
              }`}
            >
              {result.message}
            </p>

            {/* No Done button while waiting - there is nothing to acknowledge yet, and
                dismissing would hide the outcome the user is waiting for. */}
            {result.ok !== null && (
              <button
                type="button"
                className="btn btn--primary btn--wide"
                onClick={() => {
                  setResult(null);
                  setScreen('home');
                }}
              >
                Done
              </button>
            )}
          </div>
        )}
      </main>

      {/* Rendered above whatever screen is active - an approval request can arrive at
          any time, including on first load from a native camera scan. */}
      {scannedSession && credentials && (
        <ApprovalDialog
          session={scannedSession}
          username={credentials.username}
          busy={busy}
          onApprove={approve}
          onDeny={deny}
        />
      )}

      {/* Scanned a code but there is nothing to send yet. */}
      {scannedSession && !credentials && (
        <ApprovalDialog
          session={scannedSession}
          username="(no credentials saved)"
          busy={false}
          onApprove={() => {
            setScannedSession(null);
            setScreen('form');
          }}
          onDeny={deny}
        />
      )}
    </div>
  );
}
