#pragma once

#include <windows.h>

#include "AgentClient.h"

// Renders a QR module matrix into an HBITMAP for the credential tile.
//
// The agent sends the raw module grid rather than an image precisely so this can happen
// here: we draw one filled rectangle per module at an integer scale, which keeps module
// edges pixel-crisp. Scaling a pre-rendered PNG to fit the tile produces soft edges, and
// soft edges are what make a QR fail to scan.
//
// Caller owns the returned bitmap and must DeleteObject() it. Returns nullptr on failure.
HBITMAP CreateQrBitmap(const QrData& qr, int targetPixels);

// A placeholder tile shown before the agent has sent a QR (agent not started, or session
// still being created). Without it the tile renders as an empty hole.
HBITMAP CreatePlaceholderBitmap(int targetPixels);
