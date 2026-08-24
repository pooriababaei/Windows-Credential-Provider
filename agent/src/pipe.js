/**
 * Named pipe bridge to the credential provider DLL.
 *
 * The DLL is the CLIENT, this agent is the SERVER. That direction matters: the DLL is
 * created and destroyed repeatedly by LogonUI (on display sleep, tile switch,
 * Ctrl+Alt+Del, after a failed logon), so it has to be the side that reconnects. The
 * agent - and therefore the live session - outlives all of that.
 *
 * WIRE FORMAT
 * Newline-delimited JSON, one message per line.
 *
 *   agent -> DLL
 *     { "type": "qr",          "sessionId": "..", "size": 29, "modules": "0101.." }
 *     { "type": "credentials", "username": "..", "password": ".." }
 *
 *   DLL -> agent
 *     { "type": "result", "success": true|false, "error": "" }   what LSA decided
 *
 * The agent speaks first: connecting is the request for a QR, so there is no hello. It
 * sends a fresh one on connect and again whenever a session is minted, which is also
 * what happens when one expires - the replacement arrives without the DLL asking.
 *
 * Permissions: the pipe gets Windows' defaults, since Node offers no way to set them.
 * That allows SYSTEM, which is what LogonUI needs. Restricting it further would mean
 * creating the pipe in C++.
 */

import net from 'node:net';

import { config, publicOrigin } from './config.js';
import { encodeMatrix } from './qr.js';
import { session } from './session.js'; // new SessionManager 
import { log } from './logger.js';

/** @type {net.Socket|null} the currently connected DLL, if any */
let client = null;

/** Sends one newline-delimited JSON message to the DLL. No-op if nothing is connected. */
function send(msg) {
  if (!client || client.destroyed) return false;
  try {
    client.write(JSON.stringify(msg) + '\n');
    return true;
  } catch (err) {
    log.warn(`pipe write failed: ${err.message}`);
    return false;
  }
}

/** Starts a session and pushes the resulting QR matrix to the DLL. */
function sendFreshQr() {
  const s = session.start();

  // A real URL rather than JSON, so the phone's built-in camera app recognises it and
  // offers to open it.
  const url = `${publicOrigin()}/#s=${s.id}`;
  const { size, modules } = encodeMatrix(url);

  send({ type: 'qr', sessionId: s.id, size, modules });
  log.info(`session ${s.id} started, QR is ${size}x${size} modules`);
}

function handleMessage(msg) {
  switch (msg.type) {
    case 'result':
      // The DLL reports back what LSA said. Record it BEFORE ending or replacing the
      // session, so the phone - which is polling for the outcome - can still find it.
      session.recordResult(Boolean(msg.success));

      if (msg.success) {
        log.info('logon succeeded');
      } else {
        log.warn(`logon failed: ${msg.error || 'unspecified'}`);
        sendFreshQr();
      }
      break;

    default:
      log.warn(`unknown pipe message type: ${msg.type}`);
  }
}

export function startPipeServer() {
  const server = net.createServer((socket) => {
    // Only one credential provider can be showing at a time. If a stale connection is
    // still around, drop it - the new one is authoritative.
    if (client && !client.destroyed) {
      log.warn('second credential provider connected, dropping the previous one');
      client.destroy();
    }
    client = socket;
    log.info('credential provider attached');

    // Connecting IS the request for a QR - the DLL has nothing to tell us first.
    sendFreshQr();

    socket.setEncoding('utf8');

    // Accumulates partial reads. A pipe read can split a message anywhere, so we buffer
    // until we see a newline rather than assuming one read == one message.
    let buffer = '';

    socket.on('data', (chunk) => {
      buffer += chunk;

      let idx;
      while ((idx = buffer.indexOf('\n')) !== -1) {
        const line = buffer.slice(0, idx).trim();
        buffer = buffer.slice(idx + 1);
        if (!line) continue;

        try {
          handleMessage(JSON.parse(line));
        } catch (err) {
          log.warn(`bad pipe message: ${err.message}`);
        }
      }

      // Guard against a peer that never sends a newline.
      if (buffer.length > 64 * 1024) {
        log.warn('pipe peer sent an oversized message, disconnecting');
        socket.destroy();
      }
    });

    socket.on('close', () => {
      if (client === socket) {
        client = null;
        log.info('credential provider detached');
        // The lock screen went away or LogonUI recycled us. Retire the session so a
        // photographed QR can't be replayed once the screen is gone.
        session.end();
      }
    });

    socket.on('error', (err) => log.warn(`pipe socket error: ${err.message}`));
  });

  server.on('error', (err) => {
    log.error(`named pipe ${config.pipePath} failed: ${err.message}`);
  });

  server.listen(config.pipePath, () => {
    log.info(`named pipe listening on ${config.pipePath}`);
  });

  session.onExpired = () => {
    if (isProviderConnected()) sendFreshQr();
  };

  return server;
}

/** True if a credential provider is currently attached. Used by the debug page. */
export function isProviderConnected() {
  return Boolean(client && !client.destroyed);
}

/**
 * Pushes approved credentials to the DLL, which signals LogonUI to auto-submit them.
 */
export function sendCredentials(creds) {
  const ok = send({ type: 'credentials', ...creds });
  if (ok) log.info(`credentials for "${creds.username}" sent to credential provider`);
  return ok;
}
