#include "preview.h"

#include <cstdint>
#include <utility>

#include "csp_layout.h"
#include "pool.h"

namespace turbo {

PreviewEventFn g_cspPreviewEvent = nullptr;
PanelFn g_cspCurveChanged = nullptr, g_cspCurveTick = nullptr, g_cspLevelsChanged = nullptr, g_cspLevelsTick = nullptr;
CurveDialogFn g_cspCurveDialog = nullptr;
CurvePointFn g_cspCurvePoint = nullptr;
HsvStepFn g_cspHsvStep = nullptr;

namespace {

using csp::at;
using csp::function;

constexpr int64_t kRestMs = 200;    // CSP's own delay after a change
constexpr int64_t kBudgetMs = 40;   // what is left after this continues on CSP's timer
constexpr int kPixelsPerBand = 6000;

int64_t nowMs() { return function<int64_t (*)()>(address::milliseconds)(); }

struct Dialog {
    void* raw;
    bool scheduled() const { return at<int>(raw, 0xe8) != 0; }
    int64_t& changedAt() const { return at<int64_t>(raw, 0xf0); }
    bool step() const { return function<int (*)(void*)>(address::previewStep)(raw) != 0; }
};

// boost::shared_ptr as CSP hands it out.
struct Shared {
    void* object = nullptr;
    void* count = nullptr;
    Shared() = default;
    Shared(const Shared&) = delete;
    ~Shared() { function<void (*)(void*)>(address::releaseShared)(&count); }
};

struct Point {
    int x, y;
};

struct Layers {
    int *begin = nullptr, *end = nullptr, *capacity = nullptr;
    ~Layers() {
        if (begin) function<void (*)(void*)>(address::freeMemory)(begin);
    }
};

struct Plane {
    uint8_t* pixels;
    long step, pitch;
};
Plane alpha(void* it) { return {at<uint8_t*>(it, 0x58), at<int>(it, 0x9c), at<int>(it, 0xa0)}; }
bool seek(void* it, int x, int y) { return function<int (*)(void*, int, int)>(address::iteratorSeek)(it, x, y) != 0; }
bool isColour(void* it) { return function<int (*)(void*)>(address::pixelKind)(it) == 1 && (function<int (*)(void*)>(address::pixelFlags)(it) & 0x20); }

struct HsvFilter {
    void* raw;
    void* handler() const { return static_cast<char*>(raw) + 8; }
    int hue() const { return at<int>(raw, 0x1ac); }
    int saturation() const { return at<int>(raw, 0x1b0); }
    int value() const { return at<int>(raw, 0x1b4); }
    int& restarted() const { return at<int>(raw, 0x1bc); }
    int& tile() const { return at<int>(raw, 0x1c0); }
    int steps() const { return at<int>(raw, 0x1c4); }
    int& done() const { return at<int>(raw, 0x1c8); }
};

void shiftTile(const HsvFilter& filter, void* layer, void* selection, int width, int height) {
    const Plane cover = alpha(layer), mask = selection ? alpha(selection) : Plane{};
    uint8_t* const colours = at<uint8_t*>(layer, 0x60);
    const long step = function<int (*)(void*)>(address::colourStep)(layer), pitch = function<int (*)(void*)>(address::colourPitch)(layer);
    const int h = filter.hue(), s = filter.saturation(), v = filter.value();
    const auto whole = function<void (*)(uint8_t*, uint8_t*, uint8_t*, int, int, int)>(address::hsvWhole);
    const auto partial = function<void (*)(uint8_t*, uint8_t*, uint8_t*, int, int, int, int)>(address::hsvPartial);
    forEachBand(height, width, kPixelsPerBand, [&](int first, int end) {
        for (long y = first; y < end; ++y) {
            const uint8_t* a = cover.pixels + y * cover.pitch;
            const uint8_t* m = mask.pixels + y * mask.pitch;
            uint8_t* c = colours + y * pitch;
            for (int x = 0; x < width; ++x, a += cover.step, m += mask.step, c += step) {
                if (!*a) continue;
                if (!selection) whole(c + 2, c + 1, c, h, s, v);
                else if (*m) partial(c + 2, c + 1, c, *m, h, s, v);
            }
        }
    });
}

void shiftLayer(const HsvFilter& filter, int id, const csp::Rect& rect) {
    const Point origin = function<Point (*)(void*, int)>(address::hsvOrigin)(filter.handler(), id);
    const Shared layer = function<Shared (*)(void*, int)>(address::hsvLayer)(filter.handler(), id);
    const bool selected = function<int (*)(void*)>(address::hsvSelected)(filter.handler()) != 0;
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (selected) {
        const Point at = function<Point (*)(void*)>(address::hsvSelectionAt)(filter.handler());
        const Shared selection = function<Shared (*)(void*)>(address::hsvSelection)(filter.handler());
        if (!seek(selection.object, rect.left - at.x, rect.top - at.y) || !seek(layer.object, rect.left - origin.x, rect.top - origin.y)) return;
        if (isColour(layer.object)) shiftTile(filter, layer.object, selection.object, width, height);
    } else {
        if (!seek(layer.object, rect.left - origin.x, rect.top - origin.y)) return;
        if (isColour(layer.object)) shiftTile(filter, layer.object, nullptr, width, height);
    }
    function<void (*)(void*, int, const csp::Rect*)>(address::hsvTouched)(filter.handler(), id, &rect);
}

// Curves and levels have a window of their own, built alike: "changed" starts the 200 ms, "tick" works for up to 50 ms
// and calls "changed" again if there is more to do.
bool g_inTick = false;

int tick(PanelFn csp, void* panel) {
    const bool outer = std::exchange(g_inTick, true);
    const int result = csp(panel);
    g_inTick = outer;
    return result;
}

int g_curveDialogs = 0;  // open right now

int changed(PanelFn csp, PanelFn cspTick, void* panel) {
    const int result = csp(panel);
    at<int64_t>(panel, 0x28) -= kRestMs + 1;
    if (!g_inTick && at<void*>(panel, 0x38)) tick(cspTick, panel);
    return result;
}

}  // namespace

int curveDialog(void* filter, void* parent, void* a, void* b) {
    struct Open {
        Open() { ++g_curveDialogs; }
        ~Open() { --g_curveDialogs; }
    } open;
    return g_cspCurveDialog(filter, parent, a, b);
}

// The curve reports a moved point only once it is let go. Other windows use the same view and must not hear of it earlier.
void curvePoint(void* view, uint64_t mouse, void* area) {
    g_cspCurvePoint(view, mouse, area);
    if (!g_curveDialogs) return;
    const int changedId = function<int (*)(void*)>(address::messageNumber)(function<void*>(address::curveMoved));
    function<void (*)(void*, int)>(address::sendMessage)(view, changedId);
}

int curveChanged(void* panel) { return changed(g_cspCurveChanged, g_cspCurveTick, panel); }
int curveTick(void* panel) { return tick(g_cspCurveTick, panel); }
int levelsChanged(void* panel) { return changed(g_cspLevelsChanged, g_cspLevelsTick, panel); }
int levelsTick(void* panel) { return tick(g_cspLevelsTick, panel); }

int previewEvent(void* raw, void* event) {
    const Dialog dialog{raw};
    const int64_t before = dialog.changedAt();
    const int result = g_cspPreviewEvent(raw, event);
    if (!dialog.scheduled() || dialog.changedAt() == before) return result;
    const int64_t start = nowMs();
    while (dialog.step()) {
        if (nowMs() - start < kBudgetMs) continue;
        dialog.changedAt() -= kRestMs;
        break;
    }
    return result;
}

int hsvStep(void* raw) {
    const HsvFilter filter{raw};
    if (filter.done() >= filter.steps()) return 0;
    if (filter.restarted()) {
        filter.restarted() = 0;
        function<void (*)(void*)>(address::hsvPrepare)(filter.handler());
    }
    if (filter.tile() < function<int (*)(void*)>(address::hsvTiles)(filter.handler())) {
        const csp::Rect rect = function<csp::Rect (*)(void*, int)>(address::hsvTile)(filter.handler(), filter.tile());
        Layers layers;
        function<void (*)(void*, Layers*, int)>(address::hsvLayers)(filter.handler(), &layers, filter.tile());
        for (const int* id = layers.begin; id != layers.end; ++id) shiftLayer(filter, *id, rect);
        ++filter.tile();
    }
    const bool more = ++filter.done() < filter.steps();
    if (!more) function<void (*)(void*)>(address::hsvDone)(filter.handler());
    return more;
}

}  // namespace turbo
