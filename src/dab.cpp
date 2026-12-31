#include "dab.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <vector>

#include "check.h"
#include "csp_layout.h"
#include "cursor.h"
#include "pool.h"
#include "tip_tiles.h"

namespace turbo {

DabOriginals g_cspDab{};
#if TURBO_DEV
std::atomic<bool> g_dabCheck{false};
std::atomic<int> g_dabsChecked{0}, g_dabsDiffering{0};
#endif

namespace {

using csp::at;
constexpr int kPlotterSize = csp::inPlotter(0x2a8), kTextureSize = 0xa0, kFadeSize = 0x60, kTotalsSize = 0x48;
constexpr int kMaxShares = 32;
// Fewer pixels than this are not worth another thread. Mixing colours costs about 100 times as much per pixel.
constexpr long kPlainShare = 16000, kColourShare = 600;
constexpr double kSmallestRound = 100;  // pixels across; a finer round dab is done before other threads have woken up

// Where the plotter keeps its surface iterators. Coverage and colours come in pairs: the stroke so far, and what is
// painted on, which can be the same iterator.
constexpr int kTipPixels = 0xb8, kOldMask = 0xf0, kOldColours = 0x120, kPickedUp = 0x140;
constexpr int kPaper = 0x130, kMask = 0x148, kColours = 0x150;
constexpr int kIterators[] = {kTipPixels, kOldMask, kOldColours, kPickedUp, kMask, kColours};
constexpr int kIteratorCount = int(std::size(kIterators));

// Steps through the tip image for one row; CSP advances them while it paints.
struct TipRow {
    static constexpr int kOffset = csp::inPlotter(0x208);
    int values[8];
};

struct Span {
    int left, right, y, strength;  // strength is -1 for image tips
    TipRow row;
    long pixels() const { return right - left + 1L; }
};

struct TileRun {
    int column, row;
    std::vector<Span> spans;
};

// Neighbouring rows of one tile.
struct Share {
    const Span* first;
    const Span* end;
};

struct Recorder {
    std::vector<Span> spans;
    long pixels = 0;
};
thread_local Recorder* t_recorder = nullptr;

struct Plotter {
    void* raw;
    void*& iterator(int offset) const { return at<void*>(raw, offset); }
    csp::Rect& clip() const { return at<csp::Rect>(raw, csp::inPlotter(0x190)); }
    double radius() const { return at<double>(raw, csp::inPlotter(0x1c0)); }
    void*& fade() const { return at<void*>(raw, 0x8); }
    void*& totals() const { return at<void*>(raw, 0x20); }
    void*& texture() const { return at<void*>(raw, 0x38); }
    bool tiledTexture() const { return at<int>(raw, csp::inPlotter(0x1e8)) && texture() && at<int>(texture(), 0x28); }
    void*& textureTiles() const { return at<void*>(texture(), 0x18); }
    void* target() const { return csp::Cursor::usable(iterator(kMask)) ? iterator(kMask) : csp::Cursor::usable(iterator(kColours)) ? iterator(kColours) : nullptr; }
    // CSP leaves iterators it does not need for this dab in a half-made state; those must not be moved.
    bool moves(int offset) const {
        if (offset == kTipPixels) return false;  // read only, each thread finds its own way
        if ((offset == kOldMask || offset == kOldColours) && !at<int>(raw, csp::inPlotter(0x2a0))) return false;
        if (offset == kPickedUp && !at<int>(raw, csp::inPlotter(0x270))) return false;
        return csp::Cursor::usable(iterator(offset));
    }
    bool carriesColour() const { return iterator(kColours) || at<int>(raw, csp::inPlotter(0x268)) || at<int>(raw, csp::inPlotter(0x270)) || at<int>(raw, csp::inPlotter(0x274)); }
    bool tiledTip() const { return !at<int>(raw, 0x90) && csp::Cursor::usable(iterator(kTipPixels)); }
    bool dressed() const { return at<int>(raw, csp::inPlotter(0x1e8)) || at<void*>(raw, 0x158); }  // paper texture or a selection
    long pixelsPerShare() const { return carriesColour() ? kColourShare : kPlainShare; }
    bool worthSharing(double pixels) const { return pixels >= 2 * pixelsPerShare(); }

    bool shareable() const {
        if (!target()) return false;
        for (int offset : kIterators) {
            if (iterator(offset) && !csp::Cursor::copyable(iterator(offset))) return false;
        }
        return !tiledTexture() || csp::Cursor::copyable(textureTiles());
    }
};

// Everything CSP changes while it paints a span, for one thread.
class PrivatePlotter {
public:
    explicit PrivatePlotter(const Plotter& shared) : shared_(shared) {
        memcpy(plotter_, shared.raw, kPlotterSize);
        const Plotter own{plotter_};
        if (shared.fade()) own.fade() = memcpy(fade_, shared.fade(), kFadeSize);
        if (shared.totals()) {
            own.totals() = memcpy(totals_, shared.totals(), kTotalsSize);
            memset(totals_ + 0x08, 0, 0x2c - 0x08);
        }
        for (int i = 0; i < kIteratorCount; ++i) own.iterator(kIterators[i]) = copyOf(i);
        if (shared.tiledTexture()) {
            memcpy(texture_, shared.texture(), kTextureSize);
            own.texture() = texture_;
            own.textureTiles() = pattern_.emplace(shared.textureTiles()).get();
        }
    }

    void paint(const Span& s) {
        if (s.strength >= 0) return g_cspDab.span(plotter_, s.left, s.right, s.y, s.strength);
        at<TipRow>(plotter_, TipRow::kOffset) = s.row;
        g_cspDab.tipSpan(plotter_, s.left, s.right, s.y);
    }

    // Sums of the colours under the dab, from which CSP derives the colour of the next one.
    void addTotalsTo(void* totals) const {
        if (!totals) return;
        auto* own = const_cast<char*>(totals_);
        for (int offset : {0x08, 0x10, 0x18, 0x20}) at<uint64_t>(totals, offset) += at<uint64_t>(own, offset);
        at<int>(totals, 0x28) += at<int>(own, 0x28);
    }

private:
    void* copyOf(int index) {
        void* original = shared_.iterator(kIterators[index]);
        if (!original) return nullptr;
        for (int i = 0; i < index; ++i) {
            if (shared_.iterator(kIterators[i]) == original) return cursors_[i]->get();
        }
        return cursors_[index].emplace(original).get();
    }

    const Plotter shared_;
    alignas(16) char plotter_[kPlotterSize], fade_[kFadeSize], totals_[kTotalsSize], texture_[kTextureSize];
    std::optional<csp::Cursor> cursors_[kIteratorCount], pattern_;
};

// How many pixels the tip can touch: bounding box of its four corners {x, y, u, v} inside the clip.
long reach(const Plotter& p, const void* corners) {
    const auto* c = static_cast<const double*>(corners);
    double left = c[0], right = c[0], top = c[1], bottom = c[1];
    for (int i = 1; i < 4; ++i) {
        left = std::min(left, c[i * 4]);
        right = std::max(right, c[i * 4]);
        top = std::min(top, c[i * 4 + 1]);
        bottom = std::max(bottom, c[i * 4 + 1]);
    }
    const auto whole = [](double v) { return int(std::clamp(v, -1e9, 1e9)); };
    const csp::Rect r = csp::Rect{whole(left), whole(top), whole(right) + 1, whole(bottom) + 1}.within(p.clip());
    return std::max(0L, long(r.right - r.left)) * std::max(0, r.bottom - r.top);
}

std::vector<TileRun> byTile(const std::vector<Span>& spans, const csp::Rect& tile) {
    std::vector<TileRun> runs;
    for (const Span& s : spans) {
        const int column = s.left / tile.right, row = s.y / tile.bottom;
        auto at = std::find_if(runs.rbegin(), runs.rend(), [&](const TileRun& r) { return r.column == column && r.row == row; });
        if (at == runs.rend()) {
            runs.push_back({column, row, {}});
            at = runs.rbegin();
        }
        at->spans.push_back(s);
    }
    return runs;
}

// CSP creates tiles when it first paints on them, starting from the paper colour. That part is not safe to share.
void createTiles(const Plotter& p, const std::vector<TileRun>& runs) {
    const bool mixes = p.moves(kColours) && p.iterator(kPaper) && at<int>(p.raw, csp::inPlotter(0x268)) && !at<int>(p.raw, csp::inPlotter(0x270)) && !at<int>(p.raw, csp::inPlotter(0x274));
    for (const TileRun& run : runs) {
        const Span& s = run.spans.front();
        if (mixes) csp::function<void (*)(void*, int, int, int)>(address::dabMix)(p.raw, s.left, s.y, 1);
        for (int offset : kIterators) {
            if (p.moves(offset)) csp::seek(p.iterator(offset), s.left, s.y);
        }
    }
}

bool withinTiles(const std::vector<Span>& spans, const csp::Rect& tile) {
    return std::all_of(spans.begin(), spans.end(), [&](const Span& s) {
        return s.left >= 0 && s.y >= 0 && s.right >= s.left && s.left / tile.right == s.right / tile.right;
    });
}

void paintInTurn(void* plotter, const std::vector<Span>& spans) {
    for (const Span& s : spans) {
        if (s.strength >= 0) {
            g_cspDab.span(plotter, s.left, s.right, s.y, s.strength);
        } else {
            at<TipRow>(plotter, TipRow::kOffset) = s.row;
            g_cspDab.tipSpan(plotter, s.left, s.right, s.y);
        }
    }
}

std::vector<Share> split(const std::vector<TileRun>& runs, long pixelsPerShare) {
    std::vector<Share> shares;
    for (const TileRun& run : runs) {
        const Span* first = run.spans.data();
        const Span* const end = first + run.spans.size();
        long pixels = 0;
        for (const Span* s = first; s != end; ++s) {
            if (pixels >= pixelsPerShare && s->y != s[-1].y) {
                shares.push_back({first, s});
                first = s;
                pixels = 0;
            }
            pixels += s->pixels();
        }
        shares.push_back({first, end});
    }
    return shares;
}

struct Work {
    const Plotter plotter;
    std::vector<Share> shares;
    std::vector<std::optional<PrivatePlotter>> own;  // kept until all are done, then their totals are added up
    std::optional<TipTiles> tip;

    void operator()(int i) {
        PrivatePlotter& mine = own[size_t(i)].emplace(plotter);
        const TipTiles::Use use(tip ? &*tip : nullptr);
        for (const Span* s = shares[size_t(i)].first; s != shares[size_t(i)].end; ++s) mine.paint(*s);
    }
};

#if TURBO_DEV
// Paints every dab a second time CSP's way and compares every byte. Works for brushes that are random by design, too.
class Check {
public:
    Check(const Plotter& p, const std::vector<TileRun>& runs) : plotter_(p) {
        for (const TileRun& run : runs) {
            for (int offset : {kMask, kColours}) {
                if (p.moves(offset)) tiles_.add(p.iterator(offset), run.spans.front().left, run.spans.front().y);
            }
        }
        before_ = tiles_.read();
        if (p.totals()) memcpy(totalsBefore_, p.totals(), kTotalsSize);
    }
    void compare(const std::vector<Span>& spans) const {
        void* const totals = plotter_.totals();
        const auto ours = tiles_.read();
        char ourTotals[kTotalsSize];
        if (totals) memcpy(ourTotals, totals, kTotalsSize), memcpy(totals, totalsBefore_, kTotalsSize);
        tiles_.write(before_);
        paintInTurn(plotter_.raw, spans);
        ++g_dabsChecked;
        if (tiles_.read() != ours || (totals && memcmp(ourTotals, totals, kTotalsSize))) ++g_dabsDiffering;
    }

private:
    const Plotter plotter_;
    TileBytes tiles_;
    std::vector<uint8_t> before_;
    char totalsBefore_[kTotalsSize];
};
#endif

struct Recording {
    explicit Recording(Recorder& recorder) { t_recorder = &recorder; }
    ~Recording() { t_recorder = nullptr; }
};

// Paints one dab; `whole` does it CSP's way.
template <class Whole>
void share(const Plotter& plotter, Whole whole) {
    if (t_recorder || !plotter.shareable()) return whole();
    Recorder recorder;
    {
        const Recording recording(recorder);
        whole();
    }
    if (recorder.spans.empty()) return;
    const csp::Rect tile = csp::Cursor::tileSize(plotter.target());
    const long perShare = std::max(plotter.pixelsPerShare(), recorder.pixels / kMaxShares);
    if (recorder.pixels < 2 * perShare || tile.right < 16 || tile.bottom < 16 || !withinTiles(recorder.spans, tile)) return paintInTurn(plotter.raw, recorder.spans);
    const std::vector<TileRun> runs = byTile(recorder.spans, tile);
    Work work{plotter, split(runs, perShare), {}, {}};
    if (plotter.tiledTip()) {
        work.tip.emplace(plotter.iterator(kTipPixels));
        if (!work.tip->usable()) work.tip.reset();
    }
    createTiles(plotter, runs);
#if TURBO_DEV
    std::optional<Check> check;
    if (g_dabCheck) check.emplace(plotter, runs);
#endif
    work.own = std::vector<std::optional<PrivatePlotter>>(work.shares.size());
    forkJoin(int(work.shares.size()), [](void* w, int i) { (*static_cast<Work*>(w))(i); }, &work);
    for (const auto& own : work.own) own->addTotalsTo(plotter.totals());
#if TURBO_DEV
    if (check) check->compare(recorder.spans);
#endif
}

template <class Whole>
void roundDab(void* raw, Whole whole) {
    const Plotter plotter{raw};
    const double side = 2 * plotter.radius();
    if (side <= kSmallestRound || !(plotter.carriesColour() || plotter.dressed()) || !plotter.worthSharing(side * side)) return whole();
    share(plotter, whole);
}

}  // namespace

void dabSpan(void* plotter, int left, int right, int y, int strength) {
    if (!t_recorder) return g_cspDab.span(plotter, left, right, y, strength);
    if (right < left) return;
    t_recorder->spans.push_back({left, right, y, strength, {}});
    t_recorder->pixels += t_recorder->spans.back().pixels();
}

void dabTipSpan(void* plotter, int left, int right, int y) {
    if (!t_recorder) return g_cspDab.tipSpan(plotter, left, right, y);
    if (right < left) return;
    t_recorder->spans.push_back({left, right, y, -1, at<TipRow>(plotter, TipRow::kOffset)});
    t_recorder->pixels += t_recorder->spans.back().pixels();
}

void dabSoftRound(void* plotter, long leftTop, long rightBottom, double fade) {
    roundDab(plotter, [=] { g_cspDab.softRound(plotter, leftTop, rightBottom, fade); });
}

void dabHardRound(void* plotter, long leftTop, long rightBottom) {
    roundDab(plotter, [=] { g_cspDab.hardRound(plotter, leftTop, rightBottom); });
}

void dabFlatRound(void* plotter, long leftTop, long rightBottom, int swap, double flatness, double angle) {
    roundDab(plotter, [=] { g_cspDab.flatRound(plotter, leftTop, rightBottom, swap, flatness, angle); });
}

void dabTip(void* raw, const void* corners, int clipped) {
    const Plotter plotter{raw};
    const auto whole = [=] { g_cspDab.tip(raw, corners, clipped); };
    if (!plotter.worthSharing(double(reach(plotter, corners)))) return whole();
    share(plotter, whole);
}

void dabUprightTip(void* raw, int width, int height, double scaleX, double scaleY) {
    const auto whole = [=] { g_cspDab.uprightTip(raw, width, height, scaleX, scaleY); };
    const Plotter plotter{raw};
    if (!plotter.worthSharing(width * scaleX * height * scaleY)) return whole();
    share(plotter, whole);
}

}  // namespace turbo
