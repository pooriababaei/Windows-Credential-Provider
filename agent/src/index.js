/**
 * Agent entry point.
 *
 * Starts two listeners:
 *   - the named pipe the credential provider DLL connects to
 *   - the HTTP server the phone talks to (through cloudflared)
 *
 * Run from a terminal. That is enough to unlock a locked machine: the user is already
 * signed in, so the agent is already running.
 *
 * Signing in from a fully signed-out state would need this installed as a LocalSystem
 * service, so it is up before anyone logs on. Not done here.
 */

import { config, publicOrigin } from './config.js';
import { startPipeServer } from './pipe.js';
import { printAppQr } from './qrterminal.js';
import { createServer } from './server.js';
import { session } from './session.js';
import { startTunnel, stopTunnel } from './tunnel.js';
import { log } from './logger.js';

const pipeServer = startPipeServer();

const app = createServer();
const httpServer = app.listen(config.port, config.host, async () => {
  log.info(`http listening on http://${config.host}:${config.port}`);

  // After the HTTP server is listening, so the tunnel has something to point at.
  if (config.tunnel) await startTunnel();

  log.info(`public origin: ${publicOrigin()}`);

  if (!config.publicUrl) {
    log.warn(
      'No tunnel - QR codes will point at localhost and will not work from a phone. ' +
        'Start with `npm run demo` (or --tunnel) to open one.',
    );
  } else {
    // Only worth printing when tunnel is up and the URL is reachable from a phone
    printAppQr(publicOrigin());
  }
});


httpServer.on('error', (err) => {
  if (err.code === 'EADDRINUSE') {
    log.error(
      `port ${config.port} is already in use - another agent is probably still running. ` +
        'Stop it, or set QRCP_PORT to a different port.',
    );
  } else {
    log.error(`http server error: ${err.message}`);
  }

  // Nothing useful can happen without the HTTP listener, and leaving the tunnel child
  // alive would orphan a cloudflared process.
  stopTunnel();
  process.exit(1);
});

/**
 * Shut down cleanly so the pipe name is released. A pipe left dangling means the next
 * agent start silently fails to bind and the lock screen shows nothing.
 */
function shutdown(signal) {
  log.info(`${signal} received, shutting down`);
  session.end();
  stopTunnel();

  httpServer.close();
  pipeServer.close();

  // Don't hang forever on a stuck socket.
  setTimeout(() => process.exit(0), 3000).unref();
}

process.on('SIGINT', () => shutdown('SIGINT'));
process.on('SIGTERM', () => shutdown('SIGTERM'));