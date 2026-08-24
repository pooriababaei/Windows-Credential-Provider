/**
 * Optional built-in HTTPS tunnel, opt-in with --tunnel or QRCP_TUNNEL=1.
 */

import { spawn } from 'node:child_process';

import { config } from './config.js';
import { log } from './logger.js';

const URL_PATTERN = /https:\/\/[a-z0-9]+(?:-[a-z0-9]+)+\.trycloudflare\.com/i;

let child = null;
let stopped = false;

/**
 * Launches cloudflared and points config.publicUrl at the resulting URL.
 *
 * publicOrigin() reads config.publicUrl at call time rather than caching it, so
 * assigning here is enough for every subsequently generated QR to pick it up.
 *
 * @returns {Promise<string|null>} the public URL, or null if the tunnel failed to start
 */
export function startTunnel() {
  if (!config.tunnel) return Promise.resolve(null);

  return new Promise((resolve) => {
    // --region is pinned: the global edge-discovery lookup returns too few records
    // through some NAT resolvers, and cloudflared then refuses to start.
    child = spawn(
      'cloudflared',
      ['tunnel', '--region', 'us', '--url', `http://localhost:${config.port}`],
      { windowsHide: true },
    );

    child.on('error', (err) => {
      if (err.code === 'ENOENT') {
        log.error('cloudflared not found on PATH.');
        process.exit(1);
      }

      log.error(`tunnel failed to start: ${err.message}`);
      resolve(null);
    });

    /** Watches cloudflared's output for the assigned URL. */
    const scan = (chunk) => {
      const match = chunk.toString().match(URL_PATTERN);
      if (match && !config.publicUrl) {
        config.publicUrl = match[0];
        log.info(`tunnel open: ${match[0]}`);
        resolve(match[0]);
      }
    };

    child.stderr.on('data', scan);

    child.on('exit', (code) => {
      if (stopped) return;

      // Clear the stale URL so a QR is never generated pointing at a dead tunnel. The
      // next one falls back to localhost, which is visibly wrong rather than silently
      // broken.
      log.warn(`tunnel exited (code ${code}) - restart the agent to get a new URL`);
      config.publicUrl = '';
      child = null;

      resolve(null);
    });

    // Don't hang startup forever if cloudflared never prints a URL.
    setTimeout(() => {
      if (!config.publicUrl) log.warn('tunnel did not report a URL within 30s');
      resolve(null);
    }, 30_000).unref();
  });
}

/** Terminates the tunnel on shutdown so it doesn't outlive the agent. */
export function stopTunnel() {
  stopped = true;
  child?.kill();
  child = null;
}
