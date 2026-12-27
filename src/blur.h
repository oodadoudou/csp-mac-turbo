#pragma once
#include <cstdint>

namespace turbo {
// Blurs the picture that a brush has picked up: a sliding average along every row, then one down every column. CSP goes down
// one column at a time and waits for memory at every pixel; here 64 columns go down side by side.
using BlurAcrossFn = void (*)(void* job, unsigned radius, void* const* from, void* const* to, int perceptual);
using BlurDownFn = void (*)(void* job, unsigned radius, void* const* from, void* const* to, unsigned keep, int outside, int masked, int perceptual);
void blurAcross(void* job, unsigned radius, void* const* from, void* const* to, int perceptual);
void blurDown(void* job, unsigned radius, void* const* from, void* const* to, unsigned keep, int outside, int masked, int perceptual);
extern BlurAcrossFn g_cspBlurAcross;  // set before the first call
extern BlurDownFn g_cspBlurDown;
}  // namespace turbo
