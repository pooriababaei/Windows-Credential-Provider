/**
 * Prints the app URL as a QR you can scan straight off the terminal.
 */

import { encodeMatrix } from './qr.js';
import { log } from './logger.js';

/** Blank margin around the code, in modules. Scanners need one to find the edges. */
const QUIET = 2;

function renderQrTerminal(size, modules) {
  const at = (r, c) =>
    r < 0 || r >= size || c < 0 || c >= size ? 0 : modules[r * size + c] === '1';

  const lines = [];

  for (let r = -QUIET; r < size + QUIET; r += 2) {
    let line = '';

    for (let c = -QUIET; c < size + QUIET; c++) {
      const top = at(r, c);
      const bottom = at(r + 1, c);

      // Inverted: dark modules are drawn as absence of ink, so this reads correctly on
      // the dark terminal it will almost always be seen in.
      if (top && bottom) line += ' ';
      else if (top) line += '▄';
      else if (bottom) line += '▀';
      else line += '█';
    }

    lines.push(line);
  }

  return lines.join('\n');
}

/**
 * Prints the app URL as a QR code in the terminal, once, at startup.
 *
 * The tunnel hostname is four random words and changes on every restart, so typing it
 * into a phone is tedious and easy to get wrong. Scanning it off the terminal is quicker.
 *
 * This carries only the address of the web app - no session. The QR that actually
 * authorises an unlock is the one on the lock screen.
 */
export function printAppQr(url) {
  // Never fatal - the URL is printed as text regardless.
  try {
    const { size, modules } = encodeMatrix(url);
    console.log(`\nScan to open the app on your phone:\n`);
    console.log(renderQrTerminal(size, modules));
  } catch (err) {
    log.warn(`could not render the terminal QR: ${err.message}`);
  }

  console.log(`\n${url}\n`);
}
