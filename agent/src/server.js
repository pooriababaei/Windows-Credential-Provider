/**
 * HTTP server.
 *
 * It is reached through a cloudflared tunnel, which is why it binds loopback by default.
 */

import path from 'node:path';
import { fileURLToPath } from 'node:url';

import express from 'express';

import { session } from './session.js';
import { isProviderConnected, sendCredentials } from './pipe.js';
import { log } from './logger.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));

/** Where `npm run build` puts the mobile app. */
const MOBILE_DIST = path.resolve(__dirname, '../../mobile/dist');

/** One generic failure message for every rejected approval. */
const GENERIC_REJECT = 'Unlock request rejected.';

export function createServer() {
  const app = express();

  // Credential envelopes are a few hundred bytes; cap the body well below that ceiling
  // so oversized payloads are rejected before they are parsed.
  app.use(express.json({ limit: '16kb' }));

  // ---------------------------------------------------------------------------------
  // API
  // ---------------------------------------------------------------------------------

   /**
   * The approval.
   *
   * Body: { sessionId, username, password }. On success the credentials go straight to
   * the DLL over the pipe.
   */
  app.post('/api/session/:id/approve', (req, res) => {
    if (!isProviderConnected()) {
      // Nothing is listening on the Windows side, so accepting this would strand the
      log.warn('approval arrived with no credential provider attached');
      return res.status(409).json({ error: GENERIC_REJECT });
    }

    const result = session.approve(req.params.id, req.body);

    if (!result.ok) {
      log.warn(`approval rejected for session ${req.params.id}: ${result.reason}`);
      return res.status(400).json({ error: GENERIC_REJECT });
    }

    // The session is already spent, so a failed send means this QR is done - the phone
    // has to wait for the next one rather than retrying.
    if (!sendCredentials(result.credentials)) {
      log.warn('credential provider went away before the credentials could be sent');
      return res.status(409).json({ error: GENERIC_REJECT });
    }

    log.info(`session ${req.params.id} approved`);
    res.json({ ok: true });
  });


  /**
   * The outcome of a delivered credential, once Windows has ruled on it.
   *
   * The approval endpoint can only report "delivered" - Windows has not tried the
   * credentials at that point. The phone polls here for the real answer, so a password
   * Windows rejected is not reported to the user as a success.
   */
  app.get('/api/session/:id/result', (req, res) => {
    const result = session.resultFor(req.params.id);

    // 202: accepted, still working. The phone keeps polling.
    if (!result) return res.status(202).json({ pending: true });

    res.json({ pending: false, success: result.success });
  });



  // ---------------------------------------------------------------------------------
  // Static mobile app
  // ---------------------------------------------------------------------------------

  app.use(express.static(MOBILE_DIST));

  return app;
}
