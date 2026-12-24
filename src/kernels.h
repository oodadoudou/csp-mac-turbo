#pragma once
#include <cstdint>

namespace turbo {
// Drop-in replacements for CSP's scalar "normal blend, RGBA layer" kernels. Same arguments, same output bytes.
void compositeNormal(void* self, uint64_t leftTop, uint64_t rightBottom);        // any opacity
void compositeNormalOpaque(void* self, uint64_t leftTop, uint64_t rightBottom);  // opacity 100 %
}  // namespace turbo
