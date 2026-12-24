#pragma once
#include <cstdint>

namespace turbo {
// Replacements for CSP's RGBA compositing kernels that also apply texture, watercolour edge and selection.
void paintNormal(void* self, uint64_t leftTop, uint64_t rightBottom);         // one brush colour
void paintNormalColours(void* self, uint64_t leftTop, uint64_t rightBottom);  // colour per pixel
void paintMultiply(void* self, uint64_t leftTop, uint64_t rightBottom);

using PaintFn = void (*)(void*, uint64_t, uint64_t);
struct CspPaint {
    PaintFn normal, normalColours, multiply;
};
extern CspPaint g_cspPaint;  // CSP's own versions, for dual brushes and unusual tile sizes
}  // namespace turbo
