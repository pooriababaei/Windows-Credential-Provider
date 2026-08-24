// The QR encodes https://<host>/#s=<session>. The session sits after the '#', which
// browsers never send to a server.

/** @returns {{sessionId: string}|null} */
export function extractSessionFromURL(text) {
  let url;
  try {
    url = new URL(text);
  } catch {
    return null; // not a URL at all
  }

  const sessionId = new URLSearchParams(url.hash.replace(/^#/, '')).get('s');
  if (!sessionId) return null;

  return { sessionId };
}
