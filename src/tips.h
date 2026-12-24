#pragma once

namespace turbo {
// Replacements for CSP's per-row brush tip loops. `right` is inclusive, as in CSP.
void tipRound(void* self, int left, int right, int y, unsigned opacity);         // cached round tip
void tipRoundRotated(void* self, int left, int right, int y, unsigned opacity);  // cached round tip, squashed/rotated
void tipSolid(void* self, int left, int right, int y, unsigned opacity);         // constant coverage
void tipImageSmooth(void* self, int left, int right);                            // image tip, 4 samples per pixel
void tipImageNearest(void* self, int left, int right);                           // image tip, 1 sample per pixel

// The same image tips with paper texture, selection bitmap or "darken" accumulation.
void tipImageSmoothFull(void* self, int left, int right, int y);
void tipImageNearestFull(void* self, int left, int right, int y);

using ImageTipFn = void (*)(void* self, int left, int right, int y);
struct CspTips {
    ImageTipFn smoothFull, nearestFull;
};
extern CspTips g_cspTips;  // CSP's own versions, for coloured tips
}  // namespace turbo
