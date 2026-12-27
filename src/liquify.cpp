#include "liquify.h"

#include <arm_neon.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <vector>

#include "cursor.h"
#include "pool.h"
#include "tip_tiles.h"

namespace turbo {

WarpFieldFn g_cspWarpFieldNearest = nullptr, g_cspWarpFieldSmooth = nullptr;
WarpImageFn g_cspWarpImageNearest = nullptr, g_cspWarpImageSmooth = nullptr;

namespace {

using csp::at;
constexpr int kPixelsPerBand = 6000;
constexpr int kLimit = 0x7fff0000;  // of a displacement; 256 is one pixel
constexpr int kPoint = 8;           // bytes of one displacement: x and y

int width(const csp::Rect& r) { return r.right - r.left; }
int height(const csp::Rect& r) { return r.bottom - r.top; }
void* surface(void* it) { return at<void*>(it, 0x8); }
template <class T>
T* alphaAt(void* it) { return at<T*>(it, 0x58); }
template <class T>
T* colourAt(void* it) { return at<T*>(it, 0x60); }

// What CSP finds beyond the locked part depends on where it has just been, unless that part ends where tiles end.
bool readable(void* it) {
    if (!csp::Cursor::usable(it) || !csp::Cursor::copyable(it)) return false;
    const csp::Rect all = csp::locked(it), size = csp::Cursor::tileSize(it);
    const auto ends = [](int edge, int tile, int whole) { return edge % tile == 0 || edge == whole; };
    return size.right > 0 && size.bottom > 0 && all.left >= 0 && all.top >= 0 && all.left % size.right == 0 && all.top % size.bottom == 0 &&
           ends(all.right, size.right, csp::function<int (*)(void*)>(address::surfaceWidth)(surface(it))) &&
           ends(all.bottom, size.bottom, csp::function<int (*)(void*)>(address::surfaceHeight)(surface(it)));
}

struct HeldTile {
    std::optional<csp::Cursor> holder;  // keeps the tile in memory
    TipTile tile{};
    void take(void* iterator, int x, int y) {
        holder.emplace(iterator);
        tile = TipTile::find(holder->get(), x, y);
    }
};

// The tiles around the place that is being painted, looked up once for all threads. CSP takes a lock for every tile, and
// threads that wait for it are put aside by the system for longer than all the pixels take.
class Surroundings {
public:
    Surroundings(void* iterator, int x, int y) : iterator_(iterator), locked_(csp::locked(iterator)), size_(csp::Cursor::tileSize(iterator)), column_(x / size_.right - 1), row_(y / size_.bottom - 1) {
        for (int r = 0; r < kSide; ++r)
            for (int c = 0; c < kSide; ++c) {
                const int left = (column_ + c) * size_.right, top = (row_ + r) * size_.bottom;
                if (locked_.contains(left, top)) tiles_[r * kSide + c].take(iterator, left, top);
            }
    }
    void* iterator() const { return iterator_; }
    csp::Rect tileSize() const { return size_; }
    bool contains(int x, int y) const { return locked_.contains(x, y); }
    // Null when it is further away.
    const TipTile* near(int x, int y) const {
        const int c = x / size_.right - column_, r = y / size_.bottom - row_;
        return c >= 0 && c < kSide && r >= 0 && r < kSide ? &tiles_[r * kSide + c].tile : nullptr;
    }

private:
    static constexpr int kSide = 3;
    void* iterator_;
    csp::Rect locked_, size_;
    int column_, row_;
    HeldTile tiles_[kSide * kSide];
};

// What one thread reads from.
class Source {
public:
    explicit Source(const Surroundings& around) : around_(around) {}

    // Null where there is nothing.
    const TipTile* tile(int x, int y) { return last_ && last_->alpha.rect.contains(x, y) ? last_ : find(x, y); }
    static bool hasSquare(const TipTile& t, int x, int y) { return x + 1 < t.alpha.rect.right && y + 1 < t.alpha.rect.bottom; }
    static const uint8_t* colour(const TipTile& t, int x, int y) { return t.colour + long(x - t.alpha.rect.left) * t.step + long(y - t.alpha.rect.top) * t.pitch; }
    static const uint8_t* alpha(const TipTile& t, int x, int y) {
        return t.alpha.pixels + long(x - t.alpha.rect.left) * t.alpha.step + long(y - t.alpha.rect.top) * t.alpha.pitch;
    }
    const uint8_t* colour(int x, int y) {
        const TipTile* t = tile(x, y);
        return t ? colour(*t, x, y) : nullptr;
    }

private:
    __attribute__((noinline)) const TipTile* find(int x, int y) {
        if (!around_.contains(x, y)) return nullptr;
        const TipTile* t = around_.near(x, y);
        if (!t) {
            const csp::Rect size = around_.tileSize();
            HeldTile& far = far_[x / size.right % kSide + y / size.bottom % kSide * kSide];
            if (!far.tile.alpha.rect.contains(x, y)) last_ = nullptr, far.take(around_.iterator(), x, y);
            t = &far.tile;
        }
        return t->alpha.pixels ? last_ = t : nullptr;
    }

    static constexpr int kSide = 4;
    const Surroundings& around_;
    const TipTile* last_ = nullptr;
    HeldTile far_[kSide * kSide];
};

// `to` = the displacement of one dab plus the displacement `from` the place it points to. The dab may be coarser, with
// `grow` pixels for each of its own, or finer, with `shrink` of its own for each pixel.
struct FieldJob {
    uint8_t* to;
    const uint8_t* dab;
    const uint8_t* selection;
    long toPitch, dabPitch, selectionPitch;
    csp::Rect area;
    int columns, rows;  // of the dab
    int shrink, grow;
    std::vector<int32_t> right, below;  // the dab's next column and row, which lie in other tiles

    const int32_t* dabAt(int x, int y) const {
        if (x == columns) return &right[size_t(y) * 2];
        return y == rows ? &below[size_t(x) * 2] : reinterpret_cast<const int32_t*>(dab + long(x) * kPoint + y * dabPitch);
    }
};

struct Vector {
    int64_t x, y;
};

inline Vector selected(Vector v, uint32_t strength) { return strength == 255 ? v : Vector{v.x * strength / 255, v.y * strength / 255}; }

inline Vector dabSmooth(const FieldJob& j, int x, int y) {
    if (j.shrink > 1) {
        const int32_t* p = j.dabAt(x * j.shrink, y * j.shrink);
        return {p[0] / j.shrink, p[1] / j.shrink};
    }
    if (j.grow < 2) {
        const int32_t* p = j.dabAt(x, y);
        return {p[0], p[1]};
    }
    const int column = x / j.grow, row = y / j.grow, right = x % j.grow, down = y % j.grow, left = j.grow - right, up = j.grow - down;
    const int32_t *a = j.dabAt(column, row), *b = j.dabAt(column + 1, row), *c = j.dabAt(column, row + 1), *d = j.dabAt(column + 1, row + 1);
    const auto mix = [&](int k) { return (int64_t(a[k]) * (left * up) + int64_t(b[k]) * (right * up) + int64_t(c[k]) * (left * down) + int64_t(d[k]) * (right * down)) / j.grow; };
    return {mix(0), mix(1)};
}

inline Vector dabNearest(const FieldJob& j, int x, int y) {
    const int32_t* p = j.grow > 1 ? j.dabAt(x / j.grow, y / j.grow) : j.dabAt(x * j.shrink, y * j.shrink);
    return j.shrink > 1 ? Vector{p[0] / j.shrink, p[1] / j.shrink} : j.grow > 1 ? Vector{int64_t(p[0]) * j.grow, int64_t(p[1]) * j.grow} : Vector{p[0], p[1]};
}

// Where a displacement points to, rounded away from the pixel it starts at.
template <class T>
inline int nearest(int from, T v) { return int(uint32_t(from) + uint32_t((v + (v < -128 ? -127 : 128)) / 256)); }
template <class T>
inline int before(int from, T v) { return int(uint32_t(from) + uint32_t(v >> 8)); }

// Sum of the four pixels around a place, each weighted, 65536 in all.
inline int64x2_t square(Source& from, int x, int y, int right, int down) {
    const int left = 256 - right, up = 256 - down;
    int64x2_t sum = vdupq_n_s64(0);
    const TipTile* t = from.tile(x, y);
    if (t && Source::hasSquare(*t, x, y)) {
        const uint8_t* p = Source::colour(*t, x, y);
        const int32x4_t upper = vld1q_s32(reinterpret_cast<const int32_t*>(p)), lower = vld1q_s32(reinterpret_cast<const int32_t*>(p + t->pitch));
        sum = vmull_n_s32(vget_low_s32(upper), left * up);
        sum = vmlal_n_s32(sum, vget_high_s32(upper), right * up);
        sum = vmlal_n_s32(sum, vget_low_s32(lower), left * down);
        return vmlal_n_s32(sum, vget_high_s32(lower), right * down);
    }
    const auto add = [&](const uint8_t* p, int weight) {
        if (p) sum = vmlal_n_s32(sum, vld1_s32(reinterpret_cast<const int32_t*>(p)), weight);
    };
    add(t ? Source::colour(*t, x, y) : nullptr, left * up);
    if (right) add(from.colour(x + 1, y), right * up);
    if (down) add(from.colour(x, y + 1), left * down);
    if (right && down) add(from.colour(x + 1, y + 1), right * down);
    return sum;
}

inline int32x2_t limited(int64x2_t v) { return vmax_s32(vmin_s32(vqmovn_s64(v), vdup_n_s32(kLimit)), vdup_n_s32(-kLimit)); }

template <bool kSmooth>
void fieldRows(const FieldJob& j, const Surroundings& around, int first, int end) {
    Source from(around);
    for (int y = first; y < end; ++y) {
        auto* to = reinterpret_cast<int32_t*>(j.to + y * j.toPitch);
        const uint8_t* selection = j.selection ? j.selection + y * j.selectionPitch : nullptr;
        const int row = j.area.top + y;
        for (int x = 0; x < width(j.area); ++x, to += 2) {
            const uint32_t strength = selection ? selection[x] : 255;
            if (!strength) continue;
            const int column = j.area.left + x;
            Vector v = kSmooth ? dabSmooth(j, x, y) : dabNearest(j, x, y);
            if (!(v.x | v.y)) {
                const uint8_t* p = from.colour(column, row);
                vst1_s32(to, p ? vld1_s32(reinterpret_cast<const int32_t*>(p)) : vdup_n_s32(0));
                continue;
            }
            v = selected(v, strength);
            const int64x2_t moved = {v.x, v.y};
            if (kSmooth) {
                const int64x2_t sum = square(from, before(column, v.x), before(row, v.y), int(v.x & 255), int(v.y & 255));
                const int64x2_t whole = vshrq_n_s64(vaddq_s64(sum, vandq_s64(vshrq_n_s64(sum, 63), vdupq_n_s64(0xffff))), 16);
                vst1_s32(to, limited(vaddq_s64(moved, whole)));
            } else {
                const uint8_t* p = from.colour(nearest(column, v.x), nearest(row, v.y));
                vst1_s32(to, limited(p ? vaddw_s32(moved, vld1_s32(reinterpret_cast<const int32_t*>(p))) : moved));
            }
        }
    }
}

// Moves the iterators as CSP does. False when the pixels are not laid out as expected or there is nothing to do.
bool prepare(FieldJob& j, void* self, void* to, void* dab, void* selection, const csp::Rect& source, uint64_t offset, bool smooth) {
    csp::seek(dab, source.left, source.top);
    if (!colourAt<uint8_t>(dab)) return false;
    if (at<void*>(self, 0xa8) && !at<int>(self, 0x10c)) {
        csp::seek(selection, j.area.left - int(uint32_t(offset)), j.area.top - int(offset >> 32));
        j.selection = alphaAt<uint8_t>(selection);
        j.selectionPitch = at<int>(selection, 0xa0);
        if (!j.selection) return false;
    }
    j.columns = width(source), j.rows = height(source);
    j.dabPitch = at<int>(dab, 0x98);
    if (smooth && j.grow > 1) {
        const int right = std::min(source.right, csp::function<int (*)(void*)>(address::surfaceWidth)(surface(dab)) - 1);
        const int below = std::min(source.bottom, csp::function<int (*)(void*)>(address::surfaceHeight)(surface(dab)) - 1);
        j.right.resize(size_t(j.rows + 1) * 2), j.below.resize(size_t(j.columns) * 2);
        csp::seek(dab, right, source.top);
        if (const auto* p = colourAt<uint8_t>(dab)) for (int y = 0; y < j.rows; ++y) memcpy(&j.right[size_t(y) * 2], p + y * j.dabPitch, kPoint);
        csp::seek(dab, source.left, below);
        if (const auto* p = colourAt<uint8_t>(dab)) memcpy(j.below.data(), p, size_t(j.columns) * kPoint);
        csp::seek(dab, right, below);
        if (const auto* p = colourAt<uint8_t>(dab)) memcpy(&j.right[size_t(j.rows) * 2], p, kPoint);
        csp::seek(dab, source.left, source.top);
    }
    csp::seek(to, j.area.left, j.area.top);
    j.to = colourAt<uint8_t>(to), j.dab = colourAt<uint8_t>(dab), j.toPitch = at<int>(to, 0x98);
    return j.to && j.dab;
}

template <bool kSmooth, WarpFieldFn* original>
void warpField(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink, int grow, uint64_t offset) {
    constexpr int kMostInTile = 256;
    FieldJob j{};
    j.area = *toRect, j.shrink = shrink, j.grow = grow;
    const bool known = shrink > 0 && grow > 0 && (shrink == 1 || grow == 1) && at<int>(to, 0x94) == kPoint && at<int>(dab, 0x94) == kPoint && at<int>(from, 0x94) == kPoint &&
                       width(j.area) > 0 && height(j.area) > 0 && width(*dabRect) <= kMostInTile && height(*dabRect) <= kMostInTile && width(j.area) <= width(*dabRect) * grow &&
                       height(j.area) <= height(*dabRect) * grow && surface(from) != surface(to) && readable(from);
    if (!known || !prepare(j, self, to, dab, selection, *dabRect, offset, kSmooth)) return (*original)(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
    csp::seek(from, j.area.left, j.area.top);
    const Surroundings around(from, j.area.left, j.area.top);
    forEachBand(height(j.area), width(j.area), kPixelsPerBand, [&](int first, int end) { fieldRows<kSmooth>(j, around, first, end); });
}

// Every pixel of `to` is taken from the place its displacement points to.
struct ImageJob {
    uint8_t *alpha, *colour;
    const uint8_t* field;
    long alphaStep, alphaPitch, colourStep, colourPitch, fieldStep, fieldPitch;
    csp::Rect area;
    uint32_t empty;  // alpha where the picture has no tile
};

template <int kAlpha, int kColour>
void copyRows(const ImageJob& j, const Surroundings& around, int first, int end) {
    Source from(around);
    for (int y = first; y < end; ++y) {
        uint8_t *alpha = j.alpha + y * j.alphaPitch, *colour = j.colour + y * j.colourPitch;
        const uint8_t* field = j.field + y * j.fieldPitch;
        for (int x = 0; x < width(j.area); ++x, alpha += kAlpha, colour += kColour, field += j.fieldStep) {
            const auto* v = reinterpret_cast<const int32_t*>(field);
            const int column = nearest(j.area.left + x, v[0]), row = nearest(j.area.top + y, v[1]);
            const TipTile* t = from.tile(column, row);
            memcpy(alpha, t ? Source::alpha(*t, column, row) : reinterpret_cast<const uint8_t*>(&j.empty), kAlpha);
            if (t && kColour) memcpy(colour, Source::colour(*t, column, row), kColour);
        }
    }
}

template <int kChannels>
void blendRows(const ImageJob& j, const Surroundings& around, int first, int end) {
    Source from(around);
    for (int y = first; y < end; ++y) {
        uint8_t *alpha = j.alpha + y * j.alphaPitch, *colour = j.colour + y * j.colourPitch;
        const uint8_t* field = j.field + y * j.fieldPitch;
        for (int x = 0; x < width(j.area); ++x, alpha += j.alphaStep, colour += j.colourStep, field += j.fieldStep) {
            const auto* v = reinterpret_cast<const int32_t*>(field);
            const int column = before(j.area.left + x, v[0]), row = before(j.area.top + y, v[1]);
            const uint32_t right = v[0] & 255, down = v[1] & 255;
            const TipTile* t = from.tile(column, row);
            if (t && !(right | down)) {
                const uint8_t a = *Source::alpha(*t, column, row);
                *alpha = a;
                if (a) memcpy(colour, Source::colour(*t, column, row), kChannels);
                else memset(colour, 0xff, kChannels);
                continue;
            }
            uint32_t sum = 0, colours[4] = {};
            const auto add = [&](const uint8_t* a, const uint8_t* c, uint32_t weight) {
                weight *= *a;
                sum += weight;
                for (int k = 0; k < kChannels; ++k) colours[k] += weight * c[k];
            };
            const uint32_t left = 256 - right, up = 256 - down;
            if (t && Source::hasSquare(*t, column, row)) {
                const uint8_t *a = Source::alpha(*t, column, row), *c = Source::colour(*t, column, row);
                const uint8_t *below = a + t->alpha.pitch, *colourBelow = c + t->pitch;
                add(a, c, left * up), add(a + t->alpha.step, c + t->step, right * up);
                add(below, colourBelow, left * down), add(below + t->alpha.step, colourBelow + t->step, right * down);
            } else {
                const auto find = [&](int px, int py, uint32_t weight) {
                    const TipTile* other = from.tile(px, py);
                    if (other) add(Source::alpha(*other, px, py), Source::colour(*other, px, py), weight);
                    else sum += weight * j.empty;
                };
                find(column, row, left * up);
                if (right) find(column + 1, row, right * up);
                if (down) find(column, row + 1, left * down);
                if (right && down) find(column + 1, row + 1, right * down);
            }
            *alpha = uint8_t(sum >> 16);
            for (int k = 0; k < kChannels; ++k) colour[k] = sum ? uint8_t(colours[k] / sum) : 0xff;
        }
    }
}

using ImageRows = void (*)(const ImageJob&, const Surroundings&, int, int);
ImageRows copier(int alpha, int colour) {
    if (alpha == 1) return colour == 4 ? copyRows<1, 4> : colour == 1 ? copyRows<1, 1> : colour == 0 ? copyRows<1, 0> : nullptr;
    if (alpha == 2) return colour == 8 ? copyRows<2, 8> : colour == 2 ? copyRows<2, 2> : colour == 0 ? copyRows<2, 0> : nullptr;
    return nullptr;
}
ImageRows blender(int alpha, int channels) {
    if (alpha != 1) return nullptr;
    return channels == 0 ? blendRows<0> : channels == 1 ? blendRows<1> : channels == 3 ? blendRows<3> : channels == 4 ? blendRows<4> : nullptr;
}

// The caller has placed `to` and `field` on the first pixel of the rectangle.
template <bool kSmooth, WarpImageFn* original>
void warpImage(void* to, void* field, void* from, const csp::Rect* toRect) {
    constexpr int kThreeColours = 0x20;
    const int alphaStep = at<int>(to, 0x9c), colourStep = at<int>(to, 0x94);
    const ImageRows rows = kSmooth ? blender(alphaStep, at<int>(to, 0x80) & kThreeColours ? 3 : colourStep) : copier(alphaStep, colourStep);
    const bool known = rows && address::surfaceEmpty && at<int>(from, 0x9c) == alphaStep && at<int>(from, 0x94) == colourStep && at<int>(field, 0x94) == kPoint && width(*toRect) > 0 &&
                       height(*toRect) > 0 && alphaAt<uint8_t>(to) && colourAt<uint8_t>(to) && colourAt<uint8_t>(field) && surface(from) != surface(to) && readable(from);
    if (!known) return (*original)(to, field, from, toRect);
    const ImageJob j{alphaAt<uint8_t>(to), colourAt<uint8_t>(to), colourAt<uint8_t>(field), alphaStep, at<int>(to, 0xa0), colourStep, at<int>(to, 0x98), kPoint, at<int>(field, 0x98), *toRect,
                     csp::function<uint32_t (*)(void*)>(address::surfaceEmpty)(surface(from))};
    const Surroundings around(from, j.area.left, j.area.top);
    forEachBand(height(j.area), width(j.area), kPixelsPerBand, [&](int first, int end) { rows(j, around, first, end); });
}

}  // namespace

void warpFieldNearest(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink, int grow, uint64_t offset) {
    warpField<false, &g_cspWarpFieldNearest>(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
}
void warpFieldSmooth(void* self, void* to, void* dab, void* from, void* selection, const csp::Rect* toRect, const csp::Rect* dabRect, int shrink, int grow, uint64_t offset) {
    warpField<true, &g_cspWarpFieldSmooth>(self, to, dab, from, selection, toRect, dabRect, shrink, grow, offset);
}
void warpImageNearest(void* to, void* field, void* from, const csp::Rect* rect) { warpImage<false, &g_cspWarpImageNearest>(to, field, from, rect); }
void warpImageSmooth(void* to, void* field, void* from, const csp::Rect* rect) { warpImage<true, &g_cspWarpImageSmooth>(to, field, from, rect); }

}  // namespace turbo
