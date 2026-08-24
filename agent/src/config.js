/**
 * Configuration.
 *
 * Only the three things that genuinely vary are overridable. Everything else is a
 * constant - a setting nobody would sensibly change is just a way to break the agent.
 */

/** True if `flag` was passed on the command line, e.g. --tunnel */
function hasFlag(flag) {
  // slice(2) skips the node binary and the script path.
  return process.argv.slice(2).includes(flag);
}

export const config = {
  /** Overridable because 8080 is often already taken. */
  port: Number(process.env.QRCP_PORT ?? 8080),

  /**
   * Origin the phone will use, baked into the QR. Filled in by tunnel.js once the tunnel
   * reports its URL - publicOrigin() reads it fresh each time, so every QR generated
   * afterwards picks it up.
   */
  publicUrl: '',

  /** Start a tunnel automatically. --tunnel on the command line, or QRCP_TUNNEL=1. */
  tunnel: hasFlag('--tunnel') || process.env.QRCP_TUNNEL === '1',

  /** Loopback only - the agent is reached through the tunnel, not directly. */
  host: '127.0.0.1',

  /** Not configurable: the DLL hardcodes this name, so changing it here breaks the pipe. */
  pipePath: '\\\\.\\pipe\\qrcp-agent',

  sessionTtlMs: 60_000,
};

/** Falls back to localhost so the flow is testable in a desktop browser. */
export function publicOrigin() {
  return config.publicUrl || `http://localhost:${config.port}`;
}
