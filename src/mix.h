#pragma once

namespace turbo {
// Rows of brushes that mix their colour with what is already on the RGB layer: every pixel keeps its own colour, and
// the colours under the dab are added up for the next one. `right` is inclusive, as in CSP.
struct MixOriginals {
    void (*tip)(void* self, int left, int right, int y);
    void (*round)(void* self, int left, int right, int y, int strength);
    void (*solid)(void* self, int left, int right, int y, int strength);
};
extern MixOriginals g_cspMix;  // set before the first call; they do the perceptual mixing and coloured tips

void mixTip(void* self, int left, int right, int y);                  // image tip
void mixRound(void* self, int left, int right, int y, int strength);  // round tip, with texture, selection and mask
void mixSolid(void* self, int left, int right, int y, int strength);  // the same strength everywhere
}  // namespace turbo
