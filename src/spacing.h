#pragma once
namespace turbo {
// Decides size, density and distance to the next dab. `dab` starts with the radius, `next` holds the distance at +8.
using PlaceDabFn = void (*)(double size, void* brush, const void* pen, int, int, int, void* dab, void* next);
extern PlaceDabFn g_cspPlaceDab;

// Keeps dabs of large brushes at least 3 % of their diameter apart.
void placeDab(double, void*, const void*, int, int, int, void*, void*);
}  // namespace turbo
