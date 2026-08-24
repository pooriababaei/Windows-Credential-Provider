/**
 * QR generation. Produces a module matrix - the black/white grid - rather than an
 * image, so the DLL can draw it at whatever size its credential tile turns out to be.
 */

import QRCode from 'qrcode';

/** Lowest error correction: smallest grid for a given payload, and size is the constraint. */
const ERROR_CORRECTION = 'L';

/**
 * @returns {{ size: number, modules: string, text: string }} `modules` is size*size
 *   characters of '0'/'1', row-major, '1' meaning dark.
 */
export function encodeMatrix(text) {
  const qr = QRCode.create(text, { errorCorrectionLevel: ERROR_CORRECTION });

  const size = qr.modules.size;
  const data = qr.modules.data; // one byte per module

  let modules = '';
  for (let i = 0; i < data.length; i++) {
    modules += data[i] ? '1' : '0';
  }

  return { size, modules, text };
}
