#pragma once
#include <atomic>
#include <cstdint>

namespace turbo {
#if TURBO_DEV
extern std::atomic<bool> g_compositeCheck;
extern std::atomic<int> g_compositesChecked, g_compositesDiffering;
#endif
// Lays one stamp of the stroke onto the layer. CSP goes tile by tile on the calling thread; here rows of tiles are
// shared between threads that each work with their own copy of CSP's state.
using CompositeTilesFn = void (*)(void* compositor, uint64_t leftTop, uint64_t rightBottom);
void compositeTiles(void* compositor, uint64_t leftTop, uint64_t rightBottom);
extern CompositeTilesFn g_cspCompositeTiles;  // set before the first call
}  // namespace turbo
