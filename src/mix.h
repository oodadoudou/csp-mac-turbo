#pragma once

namespace turbo {
// Rows of brushes that mix their colour with what is already on the RGB layer: every pixel keeps its own colour, and
// the colours under the dab are added up for the next one. `right` is inclusive, as in CSP.
struct MixOriginals {
    void (*tip)(void* self, int left, int right, int y);
    void (*round)(void* self, int left, int right, int y, int strength);
    void (*solid)(void* self, int left, int right, int y, int strength);
    void (*sumRound)(void* self, int left, int right, int y);
    void (*sumTip)(void* self, int left, int right, int y);
};
extern MixOriginals g_cspMix;  // set before the first call; they do what the replacements leave out

void mixTip(void* self, int left, int right, int y);                  // image tip
void mixRound(void* self, int left, int right, int y, int strength);  // round tip, with texture, selection and mask
void mixSolid(void* self, int left, int right, int y, int strength);  // the same strength everywhere

// The same, but nothing is painted: only the colours are added up.
void mixSumRound(void* self, int left, int right, int y);
void mixSumTip(void* self, int left, int right, int y);
}  // namespace turbo
