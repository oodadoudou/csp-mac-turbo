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
#include "texture.h"
#include "tip_tiles.h"

namespace turbo {

CompositeTilesFn g_cspCompositeTiles = nullptr, g_cspCompositePrepared = nullptr;
#if TURBO_DEV
std::atomic<bool> g_compositeCheck{false};
std::atomic<int> g_compositesChecked{0}, g_compositesDiffering{0};
#endif

namespace {

using csp::at;
using csp::Cursor;
constexpr int kCompositorSize = layout::compositorSize, kTextureSize = 0xa0, kEdgeSize = layout::edgeSize;
constexpr int kMaxShares = 32;
constexpr int kGoodShares = 24;  // enough that nobody waits long for the last one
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
        if constexpr (!layout::edgeColumns) at<int>(raw_, 0x15c) = -1;  // last row asked for
        at<void*>(raw_, kEdgeMask) = mask_.get();
    }
    ~EdgeCopy() {
        if (!used_) return;
        if constexpr (layout::edgeColumns) {
            for (const int queue : {0x88, 0xb8}) {  // each a list of blocks
                for (void** block = at<void**>(raw_, queue + 0x8); block != at<void**>(raw_, queue + 0x10); ++block) ::operator delete(*block);
                ::operator delete(at<void*>(raw_, queue));
            }
        } else {
            for (const int vector : {0x90, 0xa8, 0xc0, 0xd8, 0xf8, 0x110, 0x128, 0x140}) ::operator delete(at<void*>(raw_, vector));
        }
    }
    EdgeCopy(const EdgeCopy&) = delete;
    EdgeCopy& operator=(const EdgeCopy&) = delete;
    void* get() { return raw_; }

private:
    static constexpr int kHistory = 0x88, kHistoryEnd = layout::edgeColumns ? kEdgeSize : 0x158;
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

    bool shareable() const {
        if (csp::Composite{raw}.otherEdge() || !part(kDst) || (!part(kMask) && !part(kColours))) return false;
        for (const int iterator : kIterators)
            if (!Cursor::copyable(part(iterator))) return false;
        for (const int texture : {kTexture, kSecondTexture})
            if (void* t = tiledTexture(texture); t && !Cursor::copyable(at<void*>(t, kTextureTiles))) return false;
        return !edge() || (edgeOrderedFrom(edge()) && Cursor::copyable(at<void*>(edge(), kEdgeMask)));
    }
};

struct Work {
    Compositor compositor;
    CompositeTilesFn original;
    csp::Rect area;
    csp::Rect tile;
    int firstRow, rows;    // in tiles
    int freeRows, shares;  // the rows from `freeRows` on have to be painted in order: that is share 0
    int columns = 1;       // parts of a row; an edge remembers whole rows, so those stay in one piece
    const TipTiles *firstTiles = nullptr, *secondTiles = nullptr;  // of the paper textures

    void operator()(int i) {
        const int bands = (shares - 1) / columns, band = i ? (i - 1) / columns : 0;
        const int from = i ? freeRows * band / bands : freeRows, to = i ? freeRows * (band + 1) / bands : rows;
        const csp::Rect part = csp::Rect{i ? side((i - 1) % columns) : area.left, (firstRow + from) * tile.bottom, i ? side((i - 1) % columns + 1) : area.right, (firstRow + to) * tile.bottom}.within(area);
        if (part.left < part.right && part.top < part.bottom) paint(part);
    }

    // Left side of the given part of a row.
    int side(int column) const {
        const int first = area.left / tile.right, tiles = (area.right - 1) / tile.right - first + 1;
        return (first + tiles * column / columns) * tile.right;
    }

    void paint(const csp::Rect& part) {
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
        const TextureAhead ahead({first.get(), firstTiles}, {second.get(), secondTiles});
        const auto corner = [](int x, int y) { return uint64_t(uint32_t(x)) | uint64_t(uint32_t(y)) << 32; };
        original(copy, corner(part.left, part.top), corner(part.right, part.bottom));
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
    work.original(work.compositor.raw, lt, rb);
    ++g_compositesChecked;
    if (tiles.read() != ours) ++g_compositesDiffering;
}
#endif

// `original` goes through the tiles of the area one by one, and no tile depends on another.
void share(CompositeTilesFn original, void* raw, uint64_t lt, uint64_t rb) {
    const Compositor compositor{raw};
    const csp::Rect area = csp::unpack(lt, rb);
    const long width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0 || width * height < kSmall || area.left < 0 || area.top < 0 || !compositor.shareable()) return original(raw, lt, rb);
    const csp::Rect tile = Cursor::tileSize(compositor.part(kDst));
    if (tile.right < 16 || tile.bottom < 16) return original(raw, lt, rb);
    const int first = area.top / tile.bottom, rows = (area.bottom - 1) / tile.bottom - first + 1;
    int freeRows = rows;
    if (void* edge = compositor.edge()) freeRows = std::clamp(*edgeOrderedFrom(edge) / tile.bottom - first, 0, rows);
    const int bands = std::clamp(freeRows, 1, kMaxShares - 1);
    int columns = 1;
    if (!compositor.edge()) columns = std::clamp(kGoodShares / bands, 1, (area.right - 1) / tile.right - area.left / tile.right + 1);
    if (rows * columns < 2 || freeRows < 1) return original(raw, lt, rb);
    Work work{compositor, original, area, tile, first, rows, freeRows, bands * columns + 1, columns};
    std::optional<TipTiles> held[2];
    const auto hold = [&](int texture, std::optional<TipTiles>& tiles) -> const TipTiles* {
        void* t = compositor.tiledTexture(texture);
        void* iterator = t ? at<void*>(t, kTextureTiles) : nullptr;
        return iterator && Cursor::usable(iterator) ? &tiles.emplace(iterator) : nullptr;
    };
    work.firstTiles = hold(kTexture, held[0]), work.secondTiles = hold(kSecondTexture, held[1]);
#if TURBO_DEV
    if (g_compositeCheck) return compareComposites(work, lt, rb);
#endif
    forkJoin(work.shares, [](void* w, int i) { (*static_cast<Work*>(w))(i); }, &work);
}

}  // namespace

void compositeTiles(void* raw, uint64_t lt, uint64_t rb) { share(g_cspCompositeTiles, raw, lt, rb); }

void compositePrepared(void* raw, uint64_t lt, uint64_t rb) { share(g_cspCompositePrepared, raw, lt, rb); }

}  // namespace turbo
