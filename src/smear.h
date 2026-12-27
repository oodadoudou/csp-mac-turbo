#pragma once

namespace turbo {
// Rows of brushes whose stroke carries its own colours. `right` is inclusive, as in CSP.
struct SmearOriginals {
    void (*sum)(void* self, int left, int right, int y);
    void (*solid)(void* self, int left, int right, int y, int strength);
    void (*round)(void* self, int left, int right, int y, int strength);
    void (*tip)(void* self, int left, int right, int y);
    void (*colourRound)(void* self, int left, int right, int y, int strength);
    void (*colourTip)(void* self, int left, int right, int y);
    void (*blurRound)(void* self, int left, int right, int y, int strength);
    void (*blurTip)(void* self, int left, int right, int y);
};
extern SmearOriginals g_cspSmear;  // set before the first call; they do what the replacements leave out

// Colour picked up from the layer below: the stroke is kept apart with 16 bits per channel.
void smearSum(void* self, int left, int right, int y);  // only adds up the colours
void smearSolid(void* self, int left, int right, int y, int strength);
void smearRound(void* self, int left, int right, int y, int strength);
void smearTip(void* self, int left, int right, int y);

// Colours that change from dab to dab, or come from the tip itself: 8 bits per channel.
void colourRound(void* self, int left, int right, int y, int strength);
void colourTip(void* self, int left, int right, int y);

// Colours that come from a moved or blurred copy of the layer, painted straight onto it.
void blurRound(void* self, int left, int right, int y, int strength);
void blurTip(void* self, int left, int right, int y);
}  // namespace turbo
