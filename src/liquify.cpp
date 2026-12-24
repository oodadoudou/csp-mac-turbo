#include "liquify.h"

#include <algorithm>

#include "cursor.h"
#include "pool.h"

namespace turbo {

WarpFieldFn g_cspWarpFieldNearest = nullptr, g_cspWarpFieldSmooth = nullptr;
WarpImageFn g_cspWarpImageNearest = nullptr, g_cspWarpImageSmooth = nullptr;

namespace {

using csp::at;
constexpr int kPixelsPerBand = 6000;

struct Point {
    int x, y;
};
Point position(void* it) { return {at<int>(it, 0x40), at<int>(it, 0x44)}; }
bool hasTile(void* it) { return at<void*>(it, 0x50) != nullptr; }
int width(const csp::Rect& r) { return r.right - r.left; }
int height(const csp::Rect& r) { return r.bottom - r.top; }

// Several threads must not look for the same missing tile, because each would create it.
void createTiles(void* to, const csp::Rect& area) {
    const csp::Rect tile = csp::Cursor::tileSize(to);
    for (int y = area.top; y < area.bottom; y = (y / tile.bottom + 1) * tile.bottom)
        for (int x = area.left; x < area.right; x = (x / tile.right + 1) * tile.right) csp::seek(to, x, y);
    csp::seek(to, area.left, area.top);
}

// `field` holds the displacement so far, `dab` that of one dab. One of them may be coarser: `grow` rows of the field
// share a row of the dab, or `shrink` rows of the dab fall on one row of the field.
template <WarpFieldFn* original>
void warpField(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink,
               int grow, uint64_t offset) {
    const csp::Rect area = *toRect, source = *dabRect;
    const int coarse = std::max(grow, 1), fine = std::max(shrink, 1);
    const int units = (std::max(height(area), 0) + coarse - 1) / coarse;
    const bool splittable = width(area) > 0 && units > 1 && area.left >= 0 && area.top >= 0 && csp::Cursor::copyable(to) && csp::Cursor::copyable(dab) &&
                            csp::Cursor::copyable(from) && csp::Cursor::copyable(selection);
    if (!splittable || long(width(area)) * height(area) < 2 * kPixelsPerBand) {
        return (*original)(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
    }
    csp::seek(dab, source.left, source.top);
    if (!hasTile(dab)) return (*original)(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
    createTiles(to, area);
    forEachBand(units, width(area) * coarse, kPixelsPerBand, [&](int first, int end) {
        csp::Rect mine = area, mineDab = source;
        mine.top = area.top + first * coarse;
        mineDab.top = source.top + first * fine;
        if (end < units) {
            mine.bottom = area.top + end * coarse;
            mineDab.bottom = source.top + end * fine;
        }
        csp::Cursor ownTo(to), ownDab(dab), ownFrom(from), ownSelection(selection);
        (*original)(self, ownTo.get(), ownDab.get(), ownFrom.get(), ownSelection.get(), &mine, &mineDab, shrink, grow, offset);
    });
}

// The caller has placed `to` and `field` on the first pixel of the rectangle.
template <WarpImageFn* original>
void warpImage(void* to, void* field, void* from, const csp::Rect* toRect) {
    const csp::Rect area = *toRect;
    const Point start = position(to), warp = position(field);
    const bool splittable = width(area) > 0 && height(area) > 1 && area.left >= 0 && area.top >= 0 && csp::Cursor::copyable(to) && csp::Cursor::copyable(field) &&
                            csp::Cursor::copyable(from) && hasTile(field) && start.x == area.left && start.y == area.top;
    if (!splittable || long(width(area)) * height(area) < 2 * kPixelsPerBand) return (*original)(to, field, from, toRect);
    createTiles(to, area);
    forEachBand(height(area), width(area), kPixelsPerBand, [&](int first, int end) {
        csp::Rect mine = area;
        mine.top = area.top + first;
        mine.bottom = area.top + end;
        csp::Cursor ownTo(to), ownField(field), ownFrom(from);
        csp::seek(ownTo.get(), start.x, start.y + first);
        csp::seek(ownField.get(), warp.x, warp.y + first);
        (*original)(ownTo.get(), ownField.get(), ownFrom.get(), &mine);
    });
}

}  // namespace

void warpFieldNearest(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink,
                      int grow, uint64_t offset) {
    warpField<&g_cspWarpFieldNearest>(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
}
void warpFieldSmooth(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink,
                     int grow, uint64_t offset) {
    warpField<&g_cspWarpFieldSmooth>(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
}
void warpImageNearest(void* to, void* field, void* from, const csp::Rect* rect) { warpImage<&g_cspWarpImageNearest>(to, field, from, rect); }
void warpImageSmooth(void* to, void* field, void* from, const csp::Rect* rect) { warpImage<&g_cspWarpImageSmooth>(to, field, from, rect); }

}  // namespace turbo
