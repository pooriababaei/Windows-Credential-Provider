/**
 * Unlock session lifecycle. Exactly one session is live at a time - starting a new one
 * supersedes whatever came before, which is also what you want when the lock screen
 * re-displays.
 *
 *     (none) --start()--> pending --approve()--> (credentials sent, session over)
 *                            +----- expires after 60s, replaced -----+
 *
 * This module owns session state and nothing else. It never sends anything: approve()
 * returns the credentials and server.js passes them to the pipe. The one exception is
 * onExpired(), supplied by pipe.js, because the expiry timer fires with no caller to
 * return to.
 */

import { randomBytes } from 'node:crypto';

import { config } from './config.js';

/** 40 bits, and hex has no characters that look alike when read off a log. */
function newSessionId() {
  return randomBytes(5).toString('hex');
}

class SessionManager {
  constructor() {
    this.current = null;
    this._timer = null;

    /** Called when a QR times out, so pipe.js can push a fresh one. */
    this.onExpired = () => {};

    /**
     * Windows' verdict on the last delivered session, kept after the session ends.
     * success stays null until the DLL reports back - the phone polls for it, and by
     * then the session it belongs to is gone.
     */
    this.verdict = null;
  }

  /** Supersedes any existing session and returns the new one. */
  start() {
    this.end();

    // verdict is deliberately not cleared: a failed logon starts a fresh session while
    // the phone is still polling, and resultFor() matches on id so the old answer can
    // never be read as the new session's.

    const id = newSessionId();

    this.current = { id };

    // unref() so a pending timer never holds the process open on shutdown.
    this._timer = setTimeout(() => {
      this.end();
      this.onExpired();
    }, config.sessionTtlMs);
    this._timer.unref?.();

    return this.current;
  }

  end() {
    clearTimeout(this._timer);
    this._timer = null;
    this.current = null;
  }

  /** The session with this id, or null. */
  get(id) {
    return this.current && this.current.id === id ? this.current : null;
  }

  /**
   * Handles an approval from the phone. Credentials are handed back to the caller and
   * never stored here. The returned reason is for our logs only - the HTTP layer
   * collapses every failure into one generic message.
   */
  approve(id, body) {
    const s = this.get(id);
    if (!s) return { ok: false, reason: 'no such session (expired, consumed, or replaced)' };

    const { username, password } = body ?? {};
    if (typeof username !== 'string' || typeof password !== 'string') {
      return { ok: false, reason: 'missing username or password' };
    }

    // The QR is spent the moment it is redeemed, so retire the session now. Everything
    // still outstanding - Windows' verdict - is tracked by id instead.
    this.verdict = { sessionId: id, success: null };
    this.end();

    return { ok: true, credentials: { sessionId: id, username, password } };
  }

  /** What the DLL said LSA decided. */
  recordResult(success) {
    if (this.verdict) this.verdict.success = success;
  }

  /** The verdict for this session, or null if it hasn't arrived. */
  resultFor(id) {
    const v = this.verdict;
    if (!v || v.sessionId !== id || v.success === null) return null;
    return { success: v.success };
  }
}

export const session = new SessionManager();
