/**
 * Credential storage. The password is held in plain text - OK for a prototype
 */

const KEY = 'qrcp.credentials.v1';

/** @returns {{username: string, password: string}|null} */
export function loadCredentials() {
  try {
    const raw = localStorage.getItem(KEY);
    if (!raw) return null;

    const parsed = JSON.parse(raw);
    if (typeof parsed?.username !== 'string' || typeof parsed?.password !== 'string') {
      return null;
    }
    return parsed;
  } catch {
    return null; // corrupt or unreadable - treat as nothing registered
  }
}

export function saveCredentials({ username, password }) {
  localStorage.setItem(KEY, JSON.stringify({ username, password }));
}

export function clearCredentials() {
  localStorage.removeItem(KEY);
}
