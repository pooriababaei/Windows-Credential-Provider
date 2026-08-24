/**
 * Camera QR scanner.
 *
 * jsQR rather than the browser's BarcodeDetector, which iOS Safari still lacks.
 */

import { useEffect, useRef, useState } from 'react';
import jsQR from 'jsqr';

/** Well under the frame rate; decoding every frame heats the phone for no benefit. */
const SCANS_PER_SECOND = 1;

export default function Scanner({ onScan, onCancel }) {
  const videoRef = useRef(null);
  const canvasRef = useRef(null);
  const [error, setError] = useState(null);
  const [ready, setReady] = useState(false);

  useEffect(() => {
    // Guards against a late frame firing after unmount and calling setState.
    let cancelled = false;
    let stream = null;
    let timer = null;

    async function start() {
      if (!window.isSecureContext) {
        setError(
          'The camera needs a secure (HTTPS) connection. Open this page through the ' +
            'tunnel URL rather than over plain http.',
        );
        return;
      }

      if (!navigator.mediaDevices?.getUserMedia) {
        setError('This browser does not support camera access.');
        return;
      }

      try {
        stream = await navigator.mediaDevices.getUserMedia({
          // A hint, not a guarantee - a laptop with one webcam just uses it.
          video: { facingMode: { ideal: 'environment' } },
          audio: false,
        });
      } catch (err) {
        setError(
          err.name === 'NotAllowedError'
            ? 'Camera permission was denied. Allow camera access and try again.'
            : `Could not start the camera: ${err.message}`,
        );
        return;
      }

      if (cancelled) {
        stream.getTracks().forEach((t) => t.stop());
        return;
      }

      const video = videoRef.current;
      if (!video) return;

      video.srcObject = stream;
      // Without playsinline, iOS Safari takes the video fullscreen and hides the overlay.
      video.setAttribute('playsinline', 'true');
      await video.play().catch(() => {});
      setReady(true);

      timer = setInterval(tick, 1000 / SCANS_PER_SECOND);
    }

    function tick() {
      const video = videoRef.current;
      const canvas = canvasRef.current;
      if (!video || !canvas || video.readyState !== video.HAVE_ENOUGH_DATA) return;

      const w = video.videoWidth;
      const h = video.videoHeight;
      if (!w || !h) return;

      // Full camera resolution: downscaling loses the module detail jsQR needs.
      canvas.width = w;
      canvas.height = h;

      const ctx = canvas.getContext('2d', { willReadFrequently: true });
      ctx.drawImage(video, 0, 0, w, h);

      const { data } = ctx.getImageData(0, 0, w, h);

      const result = jsQR(data, w, h, { inversionAttempts: 'dontInvert' });
      if (!result) return;

      onScan(result.data);
    }

    start();

    return () => {
      cancelled = true;
      if (timer) clearInterval(timer);
      // Turns the camera light off; without this it runs until the tab closes.
      stream?.getTracks().forEach((t) => t.stop());
    };
  }, [onScan]);

  return (
    <div className="scanner">
      {error ? (
        <div className="scanner__error">
          <p>{error}</p>
          <button type="button" className="btn" onClick={onCancel}>
            Back
          </button>
        </div>
      ) : (
        <>
          <div className="scanner__viewport">
            <video ref={videoRef} className="scanner__video" muted playsInline />
            <div className="scanner__reticle" aria-hidden="true" />
            {!ready && <p className="scanner__hint">Starting camera…</p>}
          </div>

          <p className="scanner__caption">
            Point the camera at the QR code on the Windows lock screen.
          </p>

          <button type="button" className="btn btn--ghost" onClick={onCancel}>
            Cancel
          </button>
        </>
      )}

      {/* Offscreen scratch surface for pixel extraction - never shown to the user. */}
      <canvas ref={canvasRef} className="scanner__canvas" />
    </div>
  );
}
