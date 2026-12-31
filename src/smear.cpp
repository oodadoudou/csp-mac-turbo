#include "smear.h"

#include <algorithm>
#include <cstring>

#include "csp_layout.h"
#include "dressed.h"
#include "pixels.h"
#include "round_rows.h"
#include "tip_pixels.h"

namespace turbo {

SmearOriginals g_cspSmear{};

namespace {

using namespace rows;

constexpr int kColourLayer = 0x20, kGreyLayer = 0x10;
int flags(void* iterator) { return iterator ? at<int>(iterator, 0x80) : 0; }
void* pickedUp(void* self) { return at<void*>(self, 0x140); }

Colours scaled(const Colours& c) {
    Colours out;
    for (int k = 0; k < 3; ++k) out.c[k] = {vmulq_n_u32(c.c[k].lo, 257), vmulq_n_u32(c.c[k].hi, 257)};
    return out;
}

Mixer mixerFor(void* self, bool perceptual) { return perceptual ? Mixer::perceptual(linearity(self)) : Mixer(); }

// The colour of each pixel of the tip, 8 bits per channel. Grey tips mix the two brush colours, coloured ones bring their own.
class TipInk {
public:
    TipInk(void* self, bool perceptual) : mixer_(mixerFor(self, perceptual)), wide_(perceptual) {
        const uint32_t scale = perceptual ? 257 : 1;
        const auto brush = [&](int offset) { return evenly(at<uint32_t>(self, offset) * scale, at<uint32_t>(self, offset + 4) * scale, at<uint32_t>(self, offset + 8) * scale); };
        plain_ = evenly(at<uint32_t>(self, csp::inPlotter(0x24c)), at<uint32_t>(self, csp::inPlotter(0x250)), at<uint32_t>(self, csp::inPlotter(0x254)));
        first_ = brush(csp::inPlotter(0x24c)), second_ = brush(csp::inPlotter(0x25c));
    }
    template <class Tip>
    Colours operator()(const TipStep& s) const {
        constexpr bool emptyIsWhite = !Tip::smooth || Tip::kind == TipKind::coloured;
        Colours c = plain_;
        if constexpr (Tip::kind == TipKind::coloured) c = {{widen(s.value[2]), widen(s.value[1]), widen(s.value[0])}};
        if constexpr (Tip::kind == TipKind::grey) c = blend(widen(s.value[0]));
        return emptyIsWhite ? choose(s.empty, evenly(255, 255, 255), c) : c;
    }

private:
    Colours blend(Wide grey) const {
        const auto share = [](uint32x4_t v) { return vrshrq_n_u32(vmulq_n_u32(v, 257), 1); };
        const Wide take{share(grey.lo), share(grey.hi)};
        const uint32x4_t one = vdupq_n_u32(kOne);
        Colours c = mixer_({vsubq_u32(one, take.lo), vsubq_u32(one, take.hi)}, first_, take, second_);
        if (wide_)
            for (Wide& v : c.c) v = {vshrq_n_u32(v.lo, 8), vshrq_n_u32(v.hi, 8)};
        return c;
    }
    Mixer mixer_;
    bool wide_;
    Colours plain_, first_, second_;
};

// Mixes the colour under the last dab into the colour of a pixel.
class PickedInk {
public:
    PickedInk(void* self, const Mixer& mixer) : mixer_(mixer), density_(at<uint32_t>(self, csp::inPlotter(0x290))), keep_(at<uint32_t>(self, csp::inPlotter(0x27c))),
                                                under_(evenly(at<uint32_t>(self, csp::inPlotter(0x284)), at<uint32_t>(self, csp::inPlotter(0x288)), at<uint32_t>(self, csp::inPlotter(0x28c)))) {
        take_ = uint32_t(uint64_t((kOne - keep_) * density_) * 0x80008001u >> 47);
    }
    Colours operator()(const Colours& c) const { return !density_ ? c : !keep_ ? under_ : mixer_.weighted(keep_, c, take_, under_); }

private:
    const Mixer& mixer_;
    uint32_t density_, keep_, take_;
    Colours under_;
};

// Every colour that a dab can put down, unless its tip brings colours of its own: a grey tip has 256 levels. Made once for a
// dab, because each colour takes up to two rounds of perceptual mixing.
class Palette {
public:
    struct Ink {
        Colours colour;
        Wide converted[3];
    };

    // For the settings that `self` has now.
    template <class Tip>
    static const Palette* of(void* self, bool tipPerceptual, const Mixer& mixer, const TipInk& ink, const PickedInk& picked) {
        thread_local Palette palette;
        Key key{};
        memcpy(key.colours, &at<uint32_t>(self, csp::inPlotter(0x24c)), sizeof key.colours);
        memcpy(key.under, &at<uint32_t>(self, csp::inPlotter(0x27c)), sizeof key.under);
        key.tipPerceptual = tipPerceptual, key.linearity = linearity(self), key.kind = int(Tip::kind), key.smooth = Tip::smooth;
        if (memcmp(&key, &palette.key_, sizeof key)) palette.fill<Tip>(mixer, ink, picked), palette.key_ = key;
        return &palette;
    }

    template <class Tip>
    Ink operator()(const TipStep& s) const {
        uint16x8_t i = Tip::kind == TipKind::grey ? vminq_u16(s.value[0], vdupq_n_u16(255)) : vdupq_n_u16(0);
        if (!Tip::smooth) i = vbslq_u16(s.empty, vdupq_n_u16(kEmpty), i);
        uint16_t at[kStep];
        vst1q_u16(at, i);
        uint16x8_t v[6];
        for (auto& lane : v) lane = vdupq_n_u16(0);
        load<0>(at, v), load<1>(at, v), load<2>(at, v), load<3>(at, v), load<4>(at, v), load<5>(at, v), load<6>(at, v), load<7>(at, v);
        return {{{widen(v[0]), widen(v[1]), widen(v[2])}}, {widen(v[3]), widen(v[4]), widen(v[5])}};
    }

private:
    static constexpr int kEmpty = 256;
    struct Key {
        uint32_t colours[7], under[6];
        int tipPerceptual, linearity, kind, smooth;
    };

    template <int Lane>
    void load(const uint16_t* at, uint16x8_t v[6]) const {
        const uint16_t* e = entries_[at[Lane]];
        for (int k = 0; k < 6; ++k) v[k] = vld1q_lane_u16(e + k, v[k], Lane);
    }
    template <class Tip>
    void fill(const Mixer& mixer, const TipInk& ink, const PickedInk& picked) {
        const uint16_t kFirst[kStep] = {0, 1, 2, 3, 4, 5, 6, 7};
        for (int from = 0; from <= kEmpty; from += kStep) {
            if (Tip::kind != TipKind::grey && from && from != kEmpty) continue;
            TipStep s{};
            s.value[0] = vminq_u16(vaddq_u16(vld1q_u16(kFirst), vdupq_n_u16(uint16_t(from))), vdupq_n_u16(255));
            s.empty = vdupq_n_u16(from == kEmpty ? 0xffff : 0);
            const Colours c = picked(scaled(ink.template operator()<Tip>(s)));
            Wide there[3];
            mixer.convert(c, there);
            uint16_t out[6][kStep];
            for (int k = 0; k < 3; ++k) vst1q_u16(out[k], narrow(c.c[k])), vst1q_u16(out[3 + k], narrow(there[k]));
            for (int i = 0; i < kStep; ++i)
                for (int k = 0; k < 6; ++k) entries_[from + i][k] = out[k][i];
        }
    }

    Key key_{{}, {}, 0, 0, -1, 0};
    uint16_t entries_[kEmpty + kStep][8];
};

// What the stroke holds so far: a mask that grows towards `cap`, and a colour for each pixel (Channel wide).
template <class Channel>
class Stroke {
public:
    explicit Stroke(void* self, const Mixer& mixer)
        : mask_(plane(at<void*>(self, 0x148), 0x58)), colour_(at<Channel*>(at<void*>(self, 0x150), 0x60)), cap_(at<uint32_t>(self, csp::inPlotter(0x1e0))),
          replace_(at<int>(self, csp::inPlotter(0x1dc)) != 0), mixer_(mixer) {}
    void startFrom(void* self) {
        if (!at<int>(self, csp::inPlotter(0x2a0))) return;
        oldMask_ = plane(at<void*>(self, 0xf0), 0x58);
        oldColour_ = at<const Channel*>(at<void*>(self, 0x120), 0x60);
    }

    struct Spot {
        uint16x8_t mask, fourth;
        Colours colour;
    };
    // Eight pixels, fewer at the end of a row.
    Spot read(int i, int n) const {
        Spot s = spot(mask_ + i, colour_ + 4 * i, n);
        if (!oldMask_) return s;
        const Spot o = spot(oldMask_ + i, oldColour_ + 4 * i, n);
        const uint16x8_t from = sizeof(Channel) == 2 ? vceqzq_u16(s.mask) : vcltq_u16(s.mask, o.mask);
        s.mask = vbslq_u16(from, o.mask, s.mask);
        s.colour = choose(from, o.colour, s.colour);
        return s;
    }
    void write(int i, int n, const Spot& s) const {
        putOnes(mask_ + i, n, s.mask);
        putFours(colour_ + 4 * i, n, {{narrow(s.colour.c[2]), narrow(s.colour.c[1]), narrow(s.colour.c[0]), s.fourth}});
    }

    void paint(Spot& s, Wide w, uint16x8_t visited, const Colours& ink, const Wide* converted = nullptr) const {
        const Wide was = widen(s.mask);
        const uint32x4_t cap = vdupq_n_u32(cap_), top = vdupq_n_u32(kOne << 15);
        const Wide v{vminq_u32(vmulq_u32(w.lo, cap), top), vminq_u32(vmulq_u32(w.hi, cap), top)};
        const Wide most{vshrq_n_u32(v.lo, 15), vshrq_n_u32(v.hi, 15)};
        // Paint too thin to count leaves an 8-bit stroke alone.
        if (sizeof(Channel) == 1) visited = vandq_u16(visited, some(most));
        const uint16x8_t target = narrow(most);
        if (replace_) {
            const uint16x8_t more = vandq_u16(visited, vcgtq_u16(target, s.mask));
            s.mask = vbslq_u16(more, target, s.mask);
            s.colour = choose(more, ink, s.colour);
            return;
        }
        const uint16x8_t covers = vorrq_u16(vceqzq_u16(s.mask), vceqq_u16(target, vdupq_n_u16(uint16_t(kOne))));
        const Wide grown{vsraq_n_u32(was.lo, vmulq_u32(vqsubq_u32(cap, was.lo), w.lo), 15), vsraq_n_u32(was.hi, vmulq_u32(vqsubq_u32(cap, was.hi), w.hi), 15)};
        const uint16x8_t now = vbslq_u16(covers, target, narrow(grown));
        const uint16x8_t whole = vandq_u16(visited, vceqq_u16(now, target)), partly = vbicq_u16(visited, whole);
        Colours c = choose(whole, ink, s.colour);
        if (vmaxvq_u16(partly)) {
            const Wide take{quotient(v.lo, grown.lo), quotient(v.hi, grown.hi)};
            const uint32x4_t one = vdupq_n_u32(kOne);
            c = choose(partly, mixer_({vsubq_u32(one, take.lo), vsubq_u32(one, take.hi)}, s.colour, take, ink, converted), c);
        }
        s.colour = c;
        s.mask = vbslq_u16(visited, now, s.mask);
    }

private:
    static Spot spot(const uint16_t* mask, const Channel* colour, int n) {
        const uint16x8x4_t c = fours(colour, n);
        return {ones(mask, n), c.val[3], coloursOf(c)};
    }

    uint16_t* mask_;
    Channel* colour_;
    const uint16_t* oldMask_ = nullptr;
    const Channel* oldColour_ = nullptr;
    uint32_t cap_;
    bool replace_;
    const Mixer& mixer_;
};

// The layer the colour is picked up from, 8 bits per channel.
class Picked {
public:
    explicit Picked(void* self) : alpha_(at<const uint8_t*>(pickedUp(self), 0x58)), colour_(at<const uint8_t*>(pickedUp(self), 0x60)), grey_(!(flags(pickedUp(self)) & kColourLayer)) {}
    static bool readable(void* self) {
        void* const it = pickedUp(self);
        const int kind = flags(it), step = at<int>(it, 0x94);
        return kind & kColourLayer ? step == 4 : kind & kGreyLayer ? step == 1 : true;
    }
    static bool counts(void* self) { return flags(pickedUp(self)) & (kColourLayer | kGreyLayer); }
    Wide alpha(int i, int n) const { return alpha_ ? widen(ones(alpha_ + i, n)) : even(0); }
    Colours colour(int i, int n) const {
        if (!alpha_ || !colour_) return evenly(0, 0, 0);
        if (!grey_) return scaled(coloursOf(fours(colour_ + 4 * i, n)));
        const Wide g = widen(ones(colour_ + i, n));
        return scaled({{g, g, g}});
    }

private:
    const uint8_t *alpha_, *colour_;
    bool grey_;
};

// Adds what can be seen at each pixel: the stroke, and through it the layer below.
class Seen {
public:
    explicit Seen(void* self) : sums_(self, !(flags(pickedUp(self)) & kColourLayer)), below_(self), counts_(Picked::counts(self)) {}
    void add(int i, int n, uint16x8_t visited, uint16x8_t mask, const Colours& stroke) {
        if (!counts_) return;
        sums_.visit(visited);
        const Wide m = widen(vandq_u16(mask, visited)), a = below_.alpha(i, n), on = widen(vandq_u16(visited, vdupq_n_u16(1)));
        const uint32x4_t one = vdupq_n_u32(kOne);
        const auto through = [&](uint32x4_t alpha, uint32x4_t cover, uint32x4_t seen) { return vshrq_n_u32(vmulq_n_u32(vmulq_u32(vmulq_u32(alpha, seen), vsubq_u32(one, cover)), 257), 15); };
        const auto full = [](uint32x4_t v) { return vshrq_n_u32(vsubq_u32(vshlq_n_u32(v, 16), v), 15); };
        const Wide below{through(a.lo, m.lo, on.lo), through(a.hi, m.hi, on.hi)}, above{full(m.lo), full(m.hi)};
        sums_.weigh({vaddq_u32(below.lo, above.lo), vaddq_u32(below.hi, above.hi)});
        sums_.add(above, stroke);
        if (vmaxvq_u32(vorrq_u32(below.lo, below.hi))) sums_.add(below, below_.colour(i, n));
    }
    void finish() const { if (counts_) sums_.finish(); }

private:
    Sums sums_;
    Picked below_;
    bool counts_;
};

Colours dabColour(void* self) { return evenly(at<uint32_t>(self, csp::inPlotter(0x294)), at<uint32_t>(self, csp::inPlotter(0x298)), at<uint32_t>(self, csp::inPlotter(0x29c))); }
bool strokeIsPerceptual(void* self) { return mixesPerceptually(self) && flags(pickedUp(self)) & kColourLayer; }
bool tipIsPerceptual(void* self) {
    return !at<int>(self, csp::inPlotter(0x26c)) && at<int>(self, csp::inPlotter(0x268)) && flags(pickedUp(self)) & kColourLayer && at<int>(self, csp::inPlotter(0x1f0));
}

// Coverage of one stretch of a tip row, and the samples it came from.
struct Stretch {
    TipStep steps[kChunk / kStep];
    uint32_t coverage[kChunk];
    bool any = false;
    template <class Tip>
    void read(const Tip& tip, int start, int n) {
        uint32x4_t all = vdupq_n_u32(0);
        for (int i = 0; i < n; i += kStep) {
            const TipStep& s = steps[i / kStep] = tip(start + i);
            store(coverage + i, s.coverage);
            all = vorrq_u32(all, vorrq_u32(s.coverage.lo, s.coverage.hi));
        }
        for (int i = n; i < kChunk && i % kStep; ++i) coverage[i] = 0;
        any = vmaxvq_u32(all) != 0;
    }
};

uint16x8_t within(int n) {
    static constexpr uint16_t kFirst[2 * kStep] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
    return vld1q_u16(kFirst + kStep - n);
}

template <class Tip>
void smearTipRow(void* self, int left, int count, int y, const Tip& tip) {
    const Mixer mixer = mixerFor(self, strokeIsPerceptual(self));
    const TipInk ink(self, tipIsPerceptual(self));
    const PickedInk picked(self, mixer);
    const Dress dress(self, left, y);
    Stroke<uint16_t> stroke(self, mixer);
    stroke.startFrom(self);
    Seen seen(self);
    const bool onlySum = at<int>(self, csp::inPlotter(0x26c)), oneColour = at<int>(self, csp::inPlotter(0x228)) == 1, continues = at<int>(self, csp::inPlotter(0x2a0));
    const Colours dab = dabColour(self);
    constexpr int kWorthTable = 64;
    const Palette* palette = nullptr;
    if (mixer && !oneColour && !onlySum && Tip::kind != TipKind::coloured && count >= kWorthTable) palette = Palette::of<Tip>(self, tipIsPerceptual(self), mixer, ink, picked);
    Stretch s;
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        s.read(tip, start, size);
        if (!s.any && !dress.textured() && !continues) continue;
        dress.select(start, size, s.coverage);
        dress.texture(start, size, s.coverage);
        for (int i = 0; i < size; i += kStep) {
            const int n = std::min(kStep, size - i);
            const Wide w = load(s.coverage + i);
            const uint16x8_t visited = vandq_u16(some(w), within(n));
            const bool any = vmaxvq_u16(visited) != 0;
            if (!any && !continues) continue;
            auto spot = stroke.read(start + i, n);
            if (any) {
                seen.add(start + i, n, visited, spot.mask, spot.colour);
                if (palette) {
                    const Palette::Ink taken = palette->operator()<Tip>(s.steps[i / kStep]);
                    stroke.paint(spot, w, visited, taken.colour, taken.converted);
                } else if (!onlySum) stroke.paint(spot, w, visited, oneColour ? dab : picked(scaled(ink.template operator()<Tip>(s.steps[i / kStep]))));
            }
            stroke.write(start + i, n, spot);
        }
    }
    seen.finish();
    tip.finish(count);
}

template <class Tip>
void colourTipRow(void* self, int left, int count, int y, const Tip& tip) {
    const Mixer plain;
    const TipInk ink(self, tipIsPerceptual(self));
    const Dress dress(self, left, y);
    Stroke<uint8_t> stroke(self, plain);
    stroke.startFrom(self);
    const bool continues = at<int>(self, csp::inPlotter(0x2a0));
    Stretch s;
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        s.read(tip, start, size);
        if (!s.any && !continues) continue;
        dress.select(start, size, s.coverage);
        uint32_t inside[kChunk];
        memcpy(inside, s.coverage, sizeof inside);
        if (s.any) dress.texture(start, size, s.coverage);
        for (int i = 0; i < size; i += kStep) {
            const int n = std::min(kStep, size - i);
            const Wide w = load(s.coverage + i);
            const uint16x8_t visited = vandq_u16(vandq_u16(some(w), some(load(inside + i))), within(n));
            const bool any = vmaxvq_u16(visited) != 0;
            if (!any && !continues) continue;
            auto spot = stroke.read(start + i, n);
            if (any) stroke.paint(spot, w, visited, ink.template operator()<Tip>(s.steps[i / kStep]));
            stroke.write(start + i, n, spot);
        }
    }
    tip.finish(count);
}

void findTiles(void* self, int left, int y) {
    if (at<int>(self, csp::inPlotter(0x2a0))) csp::seek(at<void*>(self, 0x120), left, y);
    csp::seek(at<void*>(self, 0x150), left, y);
    csp::seek(pickedUp(self), left, y);
}

}  // namespace

void smearSum(void* self, int left, int right, int y) {
    if (!curvesReady(self) || !Picked::readable(self)) return g_cspSmear.sum(self, left, right, y);
    if (!Picked::counts(self)) return;
    const Dress dress(self, left, y);
    Seen seen(self);
    const int count = right - left + 1;
    uint32_t on[kChunk];
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        std::fill_n(on, kChunk, 1u);
        dress.select(start, size, on);
        for (int i = 0; i < size; i += kStep) {
            const int n = std::min(kStep, size - i);
            seen.add(start + i, n, vandq_u16(some(load(on + i)), within(n)), vdupq_n_u16(0), evenly(0, 0, 0));
        }
    }
    seen.finish();
}

void smearSolid(void* self, int left, int right, int y, int strength) {
    if (!curvesReady(self) || !Picked::readable(self)) return g_cspSmear.solid(self, left, right, y, strength);
    const Mixer mixer = mixerFor(self, strokeIsPerceptual(self));
    const Stroke<uint16_t> stroke(self, mixer);
    Seen seen(self);
    const Colours dab = dabColour(self);
    for (int i = 0, count = right - left + 1; i < count; i += kStep) {
        const int n = std::min(kStep, count - i);
        auto spot = stroke.read(i, n);
        seen.add(i, n, within(n), spot.mask, spot.colour);
        stroke.paint(spot, even(uint32_t(strength)), within(n), dab);
        stroke.write(i, n, spot);
    }
    seen.finish();
}

void smearRound(void* self, int left, int right, int y, int strength) {
    if (!curvesReady(self) || !Picked::readable(self)) return g_cspSmear.round(self, left, right, y, strength);
    const RoundCoverage tip(self, y, uint32_t(strength));
    if (tip.outside() || right < left) return;
    const Mixer mixer = mixerFor(self, strokeIsPerceptual(self));
    const Dress dress(self, left, y);
    const Stroke<uint16_t> stroke(self, mixer);
    Seen seen(self);
    const Colours dab = dabColour(self);
    const int count = right - left + 1;
    uint32_t coverage[kChunk] = {};
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        tip.read(left + start, size, coverage);
        dress.select(start, size, coverage);
        dress.texture(start, size, coverage);
        for (int i = 0; i < size; i += kStep) {
            const int n = std::min(kStep, size - i);
            const Wide w = load(coverage + i);
            const uint16x8_t visited = vandq_u16(some(w), within(n));
            if (vmaxvq_u16(visited) == 0) continue;
            auto spot = stroke.read(start + i, n);
            seen.add(start + i, n, visited, spot.mask, spot.colour);
            stroke.paint(spot, w, visited, dab);
            stroke.write(start + i, n, spot);
        }
    }
    seen.finish();
}

void smearTip(void* self, int left, int right, int y) {
    if (!curvesReady(self) || !Picked::readable(self)) return g_cspSmear.tip(self, left, right, y);
    findTiles(self, left, y);
    if (right < left) return;
    withTip(self, [&](const auto& tip) { smearTipRow(self, left, right - left + 1, y, tip); });
}

void colourRound(void* self, int left, int right, int y, int strength) {
    const RoundCoverage tip(self, y, uint32_t(strength));
    if (tip.outside() || right < left) return;
    const Mixer plain;
    const Dress dress(self, left, y);
    Stroke<uint8_t> stroke(self, plain);
    stroke.startFrom(self);
    const Colours brush = evenly(at<uint32_t>(self, csp::inPlotter(0x24c)), at<uint32_t>(self, csp::inPlotter(0x250)), at<uint32_t>(self, csp::inPlotter(0x254)));
    const bool continues = at<int>(self, csp::inPlotter(0x2a0));
    const int count = right - left + 1;
    uint32_t coverage[kChunk] = {}, on[kChunk];
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        tip.read(left + start, size, coverage);
        std::fill_n(on, kChunk, 1u);
        dress.select(start, size, on);
        dress.texture(start, size, coverage);
        for (int i = 0; i < size; i += kStep) {
            const int n = std::min(kStep, size - i);
            const uint16x8_t visited = vandq_u16(some(load(on + i)), within(n));
            if (vmaxvq_u16(visited) == 0 && !continues) continue;
            auto spot = stroke.read(start + i, n);
            stroke.paint(spot, load(coverage + i), visited, brush);
            stroke.write(start + i, n, spot);
        }
    }
}

void colourTip(void* self, int left, int right, int y) {
    if (!curvesReady(self)) return g_cspSmear.colourTip(self, left, right, y);
    if (right < left) return;
    withTip(self, [&](const auto& tip) { colourTipRow(self, left, right - left + 1, y, tip); });
}

}  // namespace turbo
