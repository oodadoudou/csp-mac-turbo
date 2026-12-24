#pragma once
#include <cstdint>
#include <optional>

#include "csp_layout.h"

namespace turbo {
// Watercolour edge: strokes get darker near their outline. CSP searches the neighbourhood of every pixel for the
// nearest unpainted one; here the whole tile is solved at once with a separable distance transform.
using EdgeDistanceFn = int (*)(void* edge, int x, int y, double* distance, uint16_t* strongest);
int edgeDistance(void* edge, int x, int y, double* distance, uint16_t* strongest);  // CSP's own per-pixel entry point
extern EdgeDistanceFn g_cspEdgeDistance;                                            // set before the first call

// Brush state of one row while it is being composited.
struct PaintRow {
    uint32_t* m;              // coverage, 0..0x8000
    uint32_t *red, *green, *blue;
    const uint16_t* touched;  // zero: the stroke does not reach this pixel
};

// One solved tile. Rows above `end` are read-only data that several threads can use at once. The rest is left to CSP's
// code, which edgeRow calls for them; that only works from one thread, in row order.
struct EdgeTile {
    void* edge;
    csp::Rect area;
    int end;
    const uint16_t *nearest, *strongest;  // rows of `area`, `stride` apart
    long stride;
    const double* weight;  // by squared distance
    uint32_t reach;
};
EdgeTile solveEdge(void* edge, const csp::Rect& tile);  // valid until the same thread solves another tile
// First row whose result depends on the rows before it; those have to go through one copy of CSP's state, in order.
// Empty when that is true for every row.
std::optional<int> edgeOrderedFrom(void* edge);
void edgeRow(const EdgeTile& tile, int y, const PaintRow& row);
}  // namespace turbo
