#include "QrBitmap.h"

#include "Log.h"

namespace {

// Quiet zone in modules. The QR spec calls for 4; scanners are tolerant but the margin
// genuinely matters when the code sits on a coloured lock screen background, because
// without it the detector can't find the finder patterns' edges.
const int kQuietZone = 4;

// Creates a 32-bit top-down DIB and hands back the pixel buffer.
//
// Top-down (negative height) so row 0 is the top, matching how the module grid is
// indexed. Bottom-up DIBs would silently render the QR mirrored vertically - which
// still scans for symmetric codes and fails confusingly for others.
HBITMAP CreateDib(int width, int height, DWORD** pixels) {
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);

    if (!bitmap || !bits) {
        LogWrite(L"CreateDIBSection failed: %lu", GetLastError());
        if (bitmap) DeleteObject(bitmap);
        return nullptr;
    }

    *pixels = static_cast<DWORD*>(bits);
    return bitmap;
}

// 0xAARRGGBB. Alpha is set opaque: LogonUI composites the tile image, and zero alpha
// renders as an invisible rectangle rather than a white one.
const DWORD kWhite = 0xFFFFFFFF;
const DWORD kBlack = 0xFF000000;
const DWORD kGrey  = 0xFFB0B0B0;

}  // namespace

HBITMAP CreateQrBitmap(const QrData& qr, int targetPixels) {
    if (!qr.valid || qr.size <= 0) return nullptr;

    if (qr.modules.size() != static_cast<size_t>(qr.size) * static_cast<size_t>(qr.size)) {
        LogWrite(L"qr matrix size mismatch, refusing to draw");
        return nullptr;
    }

    const int gridModules = qr.size + kQuietZone * 2;

    // Integer scale only. A fractional scale would put module boundaries mid-pixel and
    // blur them; better a slightly smaller code that stays sharp.
    int scale = targetPixels / gridModules;
    if (scale < 1) scale = 1;

    const int dimension = gridModules * scale;

    DWORD* pixels = nullptr;
    HBITMAP bitmap = CreateDib(dimension, dimension, &pixels);
    if (!bitmap) return nullptr;

    // Start all-white: this paints the quiet zone in one pass.
    for (int i = 0; i < dimension * dimension; i++) pixels[i] = kWhite;

    for (int row = 0; row < qr.size; row++) {
        for (int col = 0; col < qr.size; col++) {
            if (qr.modules[static_cast<size_t>(row) * qr.size + col] != '1') continue;

            const int x0 = (col + kQuietZone) * scale;
            const int y0 = (row + kQuietZone) * scale;

            for (int y = y0; y < y0 + scale; y++) {
                DWORD* line = pixels + static_cast<size_t>(y) * dimension;
                for (int x = x0; x < x0 + scale; x++) line[x] = kBlack;
            }
        }
    }

    LogWrite(L"qr bitmap drawn: %dx%d px (%d modules at %dx)", dimension, dimension,
             qr.size, scale);
    return bitmap;
}

HBITMAP CreatePlaceholderBitmap(int targetPixels) {
    if (targetPixels < 16) targetPixels = 16;

    DWORD* pixels = nullptr;
    HBITMAP bitmap = CreateDib(targetPixels, targetPixels, &pixels);
    if (!bitmap) return nullptr;

    // A plain bordered square. Visibly "not a QR code", so nobody wastes time trying to
    // scan it while the agent is still starting up.
    for (int y = 0; y < targetPixels; y++) {
        for (int x = 0; x < targetPixels; x++) {
            const bool border = (x < 2 || y < 2 || x >= targetPixels - 2 || y >= targetPixels - 2);
            pixels[static_cast<size_t>(y) * targetPixels + x] = border ? kGrey : kWhite;
        }
    }

    return bitmap;
}
