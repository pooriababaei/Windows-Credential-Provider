/**
 * Logging, via pino. Pretty-printed because this is read from a terminal during a demo.
 *
 * Pino takes one message string and silently discards extra arguments, so
 * `log.warn('failed:', err)` prints only "failed:". Use template literals.
 *
 */

import pino from 'pino';

export const log = pino({
  level: process.env.QRCP_DEBUG === '1' ? 'debug' : 'info',
  transport: {
    target: 'pino-pretty',
    options: { colorize: true, translateTime: 'yyyy-mm-dd HH:MM:ss.l', ignore: 'pid,hostname' },
  },
});
