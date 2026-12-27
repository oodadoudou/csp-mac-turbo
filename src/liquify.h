#pragma once
#include "csp_layout.h"

namespace turbo {
// CSP warps with one thread and looks for the tile of every pixel it reads. These read the tiles directly, with all cores.
using WarpFieldFn = void (*)(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect,
                             int shrink, int grow, uint64_t selectionOffset);
using WarpImageFn = void (*)(void* to, void* field, void* from, const csp::Rect* toRect);
extern WarpFieldFn g_cspWarpFieldNearest, g_cspWarpFieldSmooth;
extern WarpImageFn g_cspWarpImageNearest, g_cspWarpImageSmooth;

void warpFieldNearest(void*, void*, void*, void*, void*, const csp::Rect*, const csp::Rect*, int, int, uint64_t);
void warpFieldSmooth(void*, void*, void*, void*, void*, const csp::Rect*, const csp::Rect*, int, int, uint64_t);
void warpImageNearest(void*, void*, void*, const csp::Rect*);
void warpImageSmooth(void*, void*, void*, const csp::Rect*);
}  // namespace turbo
