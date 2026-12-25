#include "compositor.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <new>
#include <optional>

#include "check.h"
#include "csp_layout.h"
#include "cursor.h"
#include "edge.h"
#include "pool.h"

namespace turbo {

CompositeTilesFn g_cspCompositeTiles = nullptr;
#if TURBO_DEV
std::atomic<bool> g_compositeCheck{false};
std::atomic<int> g_compositesChecked{0}, g_compositesDiffering{0};
#endif

namespace {

using csp::at;
using csp::Cursor;
constexpr int kCompositorSize = layout::compositorSize, kTextureSize = 0xa0, kEdgeSize = layout::edgeSize;
constexpr int kMaxShares = 32;
constexpr long kSmall = 200 * 200;  // not worth waking anybody
constexpr int kDst = 0x60, kBackup = 0x78, kSelection = 0x150, kMask = 0x160, kColours = 0x168;
constexpr int kSecondMask = 0x170, kSecondColours = 0x178;  // of dual brushes
constexpr int kIterators[] = {kDst, kBackup, kSelection, kMask, kColours, kSecondMask, kSecondColours};
constexpr int kTexture = 0x8, kSecondTexture = 0x20, kTextureTiles = 0x18, kEdge = 0x38, kEdgeMask = 0x8;

// The watercolour edge as CSP leaves it before the first pixel of a job: its row history is empty.
class EdgeCopy {
public:
    explicit EdgeCopy(void* original) : used_(original != nullptr), mask_(original ? at<void*>(original, kEdgeMask) : nullptr) {
        if (!used_) return;
        memcpy(raw_, original, kEdgeSize);
        memset(raw_ + kHistory, 0, kHistoryEnd - kHistory);
        at<int>(raw_, 0x15c) = -1;  // last row asked for
        at<void*>(raw_, kEdgeMask) = mask_.get();
    }
    ~EdgeCopy() {
        if (!used_) return;
        for (const int vector : {0x90, 0xa8, 0xc0, 0xd8, 0xf8, 0x110, 0x128, 0x140}) ::operator delete(at<void*>(raw_, vector));
    }
    EdgeCopy(const EdgeCopy&) = delete;
    EdgeCopy& operator=(const EdgeCopy&) = delete;
    void* get() { return raw_; }

private:
    static constexpr int kHistory = 0x88, kHistoryEnd = 0x158;
    bool used_;
    Cursor mask_;
    alignas(16) char raw_[kEdgeSize];
};

// Paper texture; only a tiled one keeps an iterator of its own.
class TextureCopy {
public:
    explicit TextureCopy(void* tiled) : used_(tiled != nullptr), tiles_(tiled ? at<void*>(tiled, kTextureTiles) : nullptr) {
        if (!used_) return;
        memcpy(raw_, tiled, kTextureSize);
        at<void*>(raw_, kTextureTiles) = tiles_.get();
    }
    void* get() { return used_ ? raw_ : nullptr; }

private:
    bool used_;
    Cursor tiles_;
    alignas(16) char raw_[kTextureSize];
};

struct Compositor {
    void* raw;
    void*& part(int offset) const { return at<void*>(raw, offset); }
    void* edge() const { return csp::Composite{raw}.edge(); }
    void* tiledTexture(int offset) const {
        void* t = at<int>(raw, offset == kTexture ? 0x1ac : 0x1b8) ? part(offset) : nullptr;
        return t && at<int>(t, 0x28) ? t : nullptr;
    }

    // Prepared strokes bring more state along; they stay with CSP.
    bool shareable() const {
        if (at<int>(raw, 0x190) || csp::Composite{raw}.otherEdge() || !part(kDst) || !part(kMask)) return false;
        for (const int iterator : kIterators)
            if (!Cursor::copyable(part(iterator))) return false;
        for (const int texture : {kTexture, kSecondTexture})
            if (void* t = tiledTexture(texture); t && !Cursor::copyable(at<void*>(t, kTextureTiles))) return false;
        return !edge() || (edgeOrderedFrom(edge()) && Cursor::copyable(at<void*>(edge(), kEdgeMask)));
    }
};

struct Work {
    Compositor compositor;
    csp::Rect area;
    int tile, firstRow, rows;  // in tiles
    int freeRows, shares;      // the rows from `freeRows` on have to be painted in order: that is share 0

    void operator()(int i) {
        const int from = i ? freeRows * (i - 1) / (shares - 1) : freeRows, to = i ? freeRows * i / (shares - 1) : rows;
        const int top = std::max(area.top, (firstRow + from) * tile), bottom = std::min(area.bottom, (firstRow + to) * tile);
        if (top < bottom) paint(top, bottom);
    }

    void paint(int top, int bottom) {
        alignas(16) char copy[kCompositorSize];
        memcpy(copy, compositor.raw, kCompositorSize);
        const Compositor own{copy};
        std::optional<Cursor> cursors[std::size(kIterators)];
        for (size_t i = 0; i < std::size(kIterators); ++i) own.part(kIterators[i]) = cursors[i].emplace(compositor.part(kIterators[i])).get();
        TextureCopy first(compositor.tiledTexture(kTexture)), second(compositor.tiledTexture(kSecondTexture));
        if (first.get()) own.part(kTexture) = first.get();
        if (second.get()) own.part(kSecondTexture) = second.get();
        EdgeCopy edge(compositor.edge());
        if (compositor.edge()) own.part(kEdge) = edge.get();
        const auto corner = [](int x, int y) { return uint64_t(uint32_t(x)) | uint64_t(uint32_t(y)) << 32; };
        g_cspCompositeTiles(copy, corner(area.left, top), corner(area.right, bottom));
    }
};

#if TURBO_DEV
// Does the job twice, the second time CSP's way, and compares every byte.
void compareComposites(Work& work, uint64_t lt, uint64_t rb) {
    void* const dst = work.compositor.part(kDst);
    const csp::Rect tile = Cursor::tileSize(dst);
    TileBytes tiles;
    for (int y = work.area.top; y < work.area.bottom; y = (y / tile.bottom + 1) * tile.bottom)
        for (int x = work.area.left; x < work.area.right; x = (x / tile.right + 1) * tile.right) tiles.add(dst, x, y);
    const auto before = tiles.read();
    forkJoin(work.shares, [](void* w, int i) { (*static_cast<Work*>(w))(i); }, &work);
    const auto ours = tiles.read();
    tiles.write(before);
    g_cspCompositeTiles(work.compositor.raw, lt, rb);
    ++g_compositesChecked;
    if (tiles.read() != ours) ++g_compositesDiffering;
}
#endif

}  // namespace

void compositeTiles(void* raw, uint64_t lt, uint64_t rb) {
    const Compositor compositor{raw};
    const csp::Rect area = csp::unpack(lt, rb);
    const long width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0 || width * height < kSmall || area.top < 0 || !compositor.shareable()) return g_cspCompositeTiles(raw, lt, rb);
    const int tile = Cursor::tileSize(compositor.part(kDst)).bottom;
    if (tile < 16) return g_cspCompositeTiles(raw, lt, rb);
    const int first = area.top / tile, rows = (area.bottom - 1) / tile - first + 1;
    int freeRows = rows;
    if (void* edge = compositor.edge()) freeRows = std::clamp(*edgeOrderedFrom(edge) / tile - first, 0, rows);
    if (rows < 2 || freeRows < 1) return g_cspCompositeTiles(raw, lt, rb);
    Work work{compositor, area, tile, first, rows, freeRows, std::min(freeRows, kMaxShares - 1) + 1};
#if TURBO_DEV
    if (g_compositeCheck) return compareComposites(work, lt, rb);
#endif
    forkJoin(work.shares, [](void* w, int i) { (*static_cast<Work*>(w))(i); }, &work);
}

}  // namespace turbo
