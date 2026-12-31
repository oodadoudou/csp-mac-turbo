#if TURBO_DEV
#import <AppKit/AppKit.h>
#include "dev.h"

#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <notify.h>
#include <objc/runtime.h>

#include <algorithm>
#include <string>
#include <atomic>
#include <thread>
#include <utility>
#include <vector>

#include "compositor.h"
#include "csp_layout.h"
#include "dab.h"
#include "liquify.h"
#include "log.h"
#include "tracking.h"

namespace turbo::dev {
namespace {

const mach_header_64* g_csp = nullptr;
std::atomic<bool> g_on{true};

double nowMs() {
    static const double k = [] {
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        return double(t.numer) / t.denom / 1e6;
    }();
    return double(mach_absolute_time()) * k;
}

// ---- job timers ----
struct Sample {
    float ms;
    int pixels;
};
constexpr int kMaxSamples = 1 << 17;
struct Timer {
    const char* name;
    std::atomic<int> count;
    Sample samples[kMaxSamples];
};
Timer g_timers[2] = {{"jobDab", 0, {}}, {"jobComposite", 0, {}}};

using Job = uint64_t (*)(void*, uint64_t);

std::atomic<void*> g_canvas{nullptr};  // the layer that was painted on last

template <int Index>
uint64_t timedJob(void* self, uint64_t arg) {
    if (Index == 1) g_canvas = csp::at<void*>(csp::at<void*>(self, 0x28), 0x50);
    static const Job run = reinterpret_cast<Job>(original(g_timers[Index].name));
    const csp::Rect r = csp::at<csp::Rect>(self, layout::plotterCut ? 0x294 : 0x2a4);
    const double t0 = nowMs();
    const uint64_t result = run(self, arg);
    const int i = g_timers[Index].count.fetch_add(1, std::memory_order_relaxed);
    if (i < kMaxSamples) g_timers[Index].samples[i] = {float(nowMs() - t0), std::max(0, r.right - r.left) * std::max(0, r.bottom - r.top)};
    return result;
}

// ---- side-by-side check ----
// In check mode every kernel call runs CSP's code and ours on the same input and compares the bytes written.
std::atomic<bool> g_check{false};

template <class F>
F callable(const void* p) { return reinterpret_cast<F>(const_cast<void*>(p)); }

struct Verdict {
    const char* name;
    const void* ours;
    std::atomic<long> calls, pixels, wrong;
};
constexpr int kMaxChecked = 16;
Verdict g_verdicts[kMaxChecked];
int g_checked = 0;

using Bytes = std::vector<uint8_t>;

void note(Verdict& v, long pixels, bool same) {
    ++v.calls;
    v.pixels += pixels;
    v.wrong += !same;
}

struct Canvas {
    csp::Block dst;
    int width, height;
    template <class Visit>
    void rows(Visit visit) const {
        for (long y = 0; y < height; ++y) {
            if (dst.plane0()) visit(dst.plane0() + y * dst.pitch0(), size_t(width));
            visit(dst.plane1() + y * dst.pitch1(), size_t(width) * 4);
        }
    }
    Bytes save() const {
        Bytes b;
        rows([&](uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); });
        return b;
    }
    void load(const Bytes& b) const {
        const uint8_t* from = b.data();
        rows([&](uint8_t* p, size_t n) { memcpy(p, from, n); from += n; });
    }
};

template <int I>
void checkedPaint(void* self, uint64_t lt, uint64_t rb) {
    Verdict& v = g_verdicts[I];
    const auto ours = callable<csp::KernelFn>(v.ours);
    if (!g_check) return ours(self, lt, rb);
    const csp::Rect r = csp::unpack(lt, rb);
    const Canvas canvas{csp::Composite{self}.dst(), r.right - r.left, r.bottom - r.top};
    const Bytes before = canvas.save();
    reinterpret_cast<csp::KernelFn>(original(v.name))(self, lt, rb);
    const Bytes expected = canvas.save();
    canvas.load(before);
    ours(self, lt, rb);
    note(v, long(canvas.width) * canvas.height, canvas.save() == expected);
}

template <int I>
void checkedTip(void* self, int left, int right, int y, unsigned opacity) {
    using Tip = void (*)(void*, int, int, int, unsigned);
    Verdict& v = g_verdicts[I];
    const auto ours = callable<Tip>(v.ours);
    if (!g_check || right < left) return ours(self, left, right, y, opacity);
    constexpr size_t kState = 0x300, kSteps = csp::inPlotter(0x208);  // tips also advance their sampling position inside the plotter
    auto* state = static_cast<uint8_t*>(self);
    auto* row = csp::at<uint8_t*>(csp::at<void*>(self, 0x148), 0x58);
    const size_t n = size_t(right - left + 1) * 2;
    const Bytes row0(row, row + n), state0(state, state + kState);
    reinterpret_cast<Tip>(original(v.name))(self, left, right, y, opacity);
    const Bytes row1(row, row + n), state1(state, state + kState);
    memcpy(row, row0.data(), n);
    memcpy(state + kSteps, state0.data() + kSteps, 0x20);
    ours(self, left, right, y, opacity);
    note(v, long(n / 2), !memcmp(row, row1.data(), n) && !memcmp(state + kSteps, state1.data() + kSteps, 0x20));
}

template <int... I>
const void* checker(bool tip, int index, std::integer_sequence<int, I...>) {
    const void* paints[] = {reinterpret_cast<const void*>(&checkedPaint<I>)...};
    const void* tips[] = {reinterpret_cast<const void*>(&checkedTip<I>)...};
    return tip ? tips[index] : paints[index];
}

void setCheck(bool on) {
    if (on)
        for (int i = 0; i < g_checked; ++i) g_verdicts[i].calls = g_verdicts[i].pixels = g_verdicts[i].wrong = 0;
    g_check = on;
}

void reportCheck() {
    for (int i = 0; i < g_checked; ++i) {
        const Verdict& v = g_verdicts[i];
        if (v.calls) logf("check %-22s calls=%ld pixels=%ld different=%ld", v.name, v.calls.load(), v.pixels.load(), v.wrong.load());
    }
}

void report(const char* title, std::vector<double> ms) {
    if (ms.empty()) return;
    std::sort(ms.begin(), ms.end());
    double sum = 0;
    for (double v : ms) sum += v;
    const auto at = [&](double q) { return ms[size_t(q * double(ms.size() - 1))]; };
    logf("%-14s n=%zu total=%.1fms median=%.3f p95=%.3f max=%.3f", title, ms.size(), sum, at(.5), at(.95), ms.back());
}

void resetTimers() {
    for (auto& t : g_timers) t.count = 0;
}

void reportTimers() {
    for (auto& t : g_timers) {
        const int n = std::min(t.count.load(), kMaxSamples);
        std::vector<double> ms;
        double pixels = 0;
        for (int i = 0; i < n; ++i) {
            ms.push_back(t.samples[i].ms);
            pixels += t.samples[i].pixels;
        }
        report(t.name, ms);
        if (n) logf("%-14s %.1f Mpx", t.name, pixels / 1e6);
    }
}

// ---- sampling profiler ----
constexpr int kDepth = 48;
constexpr int kMaxStacks = 60000;
struct Stack {
    unsigned thread;
    float ms;
    uint64_t pc[kDepth];
};

int walk(thread_t thread, uint64_t* out) {
    arm_thread_state64_t s;
    mach_msg_type_number_t n = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(thread, ARM_THREAD_STATE64, reinterpret_cast<thread_state_t>(&s), &n)) return 0;
    constexpr uint64_t mask = (1ull << 47) - 1;
    out[0] = arm_thread_state64_get_pc(s) & mask;
    uint64_t fp = arm_thread_state64_get_fp(s);
    int depth = 1;
    while (depth < kDepth && fp && !(fp & 7)) {
        uint64_t frame[2];
        vm_size_t got = 0;
        if (vm_read_overwrite(mach_task_self(), fp, sizeof frame, reinterpret_cast<vm_address_t>(frame), &got)) break;
        if (!frame[1]) break;
        out[depth++] = frame[1] & mask;
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
    return depth;
}

// Nothing here may allocate or log while another thread is suspended: it could hold the malloc lock.
void sampleOnce(std::vector<Stack>& out, size_t& used, double now) {
    thread_act_array_t threads;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count)) return;
    const thread_t self = mach_thread_self();
    for (unsigned i = 0; i < count; ++i) {
        thread_basic_info_data_t info;
        mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
        const bool busy = threads[i] != self && used < out.size() &&
                          !thread_info(threads[i], THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &n) &&
                          (i == 0 || info.run_state == TH_STATE_RUNNING);  // the main thread also while it waits
        if (busy && !thread_suspend(threads[i])) {
            Stack& s = out[used];
            s = {threads[i], float(now), {}};
            const int depth = walk(threads[i], s.pc);
            thread_resume(threads[i]);
            if (depth) ++used;
        }
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    mach_port_deallocate(mach_task_self(), self);
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof *threads);
}

void writeStacks(const std::vector<Stack>& stacks, size_t used) {
    const std::string path = std::string(dataDir()) + "/stacks.txt";
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return logf("cannot write %s", path.c_str());
    for (size_t i = 0; i < used; ++i) {
        fprintf(f, "%u", stacks[i].thread);
        fprintf(f, "\t@%.1f", stacks[i].ms);
        for (const uint64_t pc : stacks[i].pc) {
            if (!pc) break;
            Dl_info d{};
            const bool known = dladdr(reinterpret_cast<void*>(pc), &d);
            const uint64_t csp = pc - reinterpret_cast<uint64_t>(g_csp);
            if (csp < 0x4ca4000) fprintf(f, "\tcsp:%llx", csp);  // also covers our mapped pages
            else fprintf(f, "\t%s", known && d.dli_sname ? d.dli_sname : "?");
        }
        fputc('\n', f);
    }
    fclose(f);
    logf("%zu stacks in %s", used, path.c_str());
}

void record(double seconds) {
    std::vector<Stack> stacks(kMaxStacks);
    size_t used = 0;
    resetTimers();
    logf("recording %.0f s, mode %s", seconds, g_on ? "ours" : "csp");
    const double end = nowMs() + seconds * 1000;
    while (nowMs() < end) {
        sampleOnce(stacks, used, nowMs() - end + seconds * 1000);
        usleep(2000);
    }
    reportTimers();
    writeStacks(stacks, used);
}

// ---- stroke benchmark ----
// Posts one mouse stroke into the key window; bench.txt holds "x0 y0 x1 y1 events hz" in window points.
struct Bench {
    double from[2], to[2];
    int events, hz;
};

void runBench() {
    const std::string path = std::string(dataDir()) + "/bench.txt";
    FILE* f = fopen(path.c_str(), "r");
    Bench b{};
    const bool ok = f && fscanf(f, "%lf %lf %lf %lf %d %d", b.from, b.from + 1, b.to, b.to + 1, &b.events, &b.hz) == 6;
    if (f) fclose(f);
    NSWindow* window = NSApp.keyWindow ?: NSApp.orderedWindows.firstObject;
    if (!ok || !window || b.events < 2 || b.hz < 1) return logf("bench: no window or bad bench.txt");
    const NSInteger number = window.windowNumber;
    resetTimers();
    srand(7);  // brushes with random tips draw the same stroke every time
    srandom(7);
    logf("bench: %d events at %d Hz, mode %s", b.events, b.hz, g_on ? "ours" : "csp");

    NSMutableArray<NSNumber*>* delays = [NSMutableArray new];
    NSMutableArray<NSNumber*>* waiting = [NSMutableArray new];
    NSMutableArray<NSNumber*>* shown = [NSMutableArray new];
    NSMutableArray* monitor = [NSMutableArray new];
    const double origin = nowMs() - NSProcessInfo.processInfo.systemUptime * 1000;
    const double t0 = nowMs();
    // Core Animation hands the new picture over from an observer of order 2000000; this one runs right after it.
    const CFRunLoopObserverRef committed = CFRunLoopObserverCreateWithHandler(nullptr, kCFRunLoopBeforeWaiting, true, 2000001, ^(CFRunLoopObserverRef, CFRunLoopActivity) {
        for (NSNumber* sent in waiting) [shown addObject:@(nowMs() - sent.doubleValue)];
        [waiting removeAllObjects];
    });
    CFRunLoopAddObserver(CFRunLoopGetMain(), committed, kCFRunLoopCommonModes);
    [monitor addObject:[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDragged | NSEventMaskLeftMouseUp | NSEventMaskApplicationDefined
        handler:^NSEvent*(NSEvent* e) {
            if (e.type != NSEventTypeApplicationDefined) {
                [delays addObject:@(nowMs() - (e.timestamp * 1000 + origin))];
                [waiting addObject:@(e.timestamp * 1000 + origin)];
                return e;
            }
            if (e.subtype != 0x7475) return e;
            std::vector<double> ms;
            for (NSNumber* d in delays) ms.push_back(d.doubleValue);
            report("event delay", ms);
            ms.clear();
            for (NSNumber* d in shown) ms.push_back(d.doubleValue);
            report("sent to screen", ms);
            CFRunLoopRemoveObserver(CFRunLoopGetMain(), committed, kCFRunLoopCommonModes);
            logf("stroke finished after %.1f ms", nowMs() - t0);
            reportTimers();
            reportCheck();
            if (g_dabCheck) logf("twice: %d dabs, %d differ; %d composites, %d differ", g_dabsChecked.exchange(0), g_dabsDiffering.exchange(0),
                                 g_compositesChecked.exchange(0), g_compositesDiffering.exchange(0));
            [NSEvent removeMonitor:monitor.firstObject];
            return nil;
        }]];
    std::thread([=] {
        for (int i = 0; i <= b.events; ++i) {
            const double k = std::min(1.0, double(i) / (b.events - 1));
            const NSPoint p = NSMakePoint(b.from[0] + k * (b.to[0] - b.from[0]), b.from[1] + k * (b.to[1] - b.from[1]));
            const NSEventType type = i == 0 ? NSEventTypeLeftMouseDown : i == b.events ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDragged;
            @autoreleasepool {
                [NSApp postEvent:[NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                                      windowNumber:number context:nil eventNumber:i clickCount:1 pressure:1] atStart:NO];
            }
            usleep(useconds_t(1000000 / b.hz));
        }
        @autoreleasepool {
            [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
                                  windowNumber:number context:nil subtype:0x7475 data1:0 data2:0] atStart:NO];
        }
    }).detach();
}

// Fingerprint of every pixel of the layer painted on last, to compare whole strokes between both modes.
void hashCanvas() {
    void* surface = g_canvas;
    if (!surface) return logf("canvas: nothing painted yet");
    alignas(16) char it[0x140] = {};
    csp::function<void (*)(void*, void*)>(address::iteratorInit)(it, surface);
    const csp::Rect all = {0, 0, csp::function<int (*)(void*)>(address::surfaceWidth)(surface), csp::function<int (*)(void*)>(address::surfaceHeight)(surface)};
    csp::function<void (*)(void*, int, const csp::Rect*)>(address::iteratorLock)(it, 0, &all);
    uint64_t hash = 14695981039346656037ull;
    long opaque = 0;
    const auto add = [&](const uint8_t* p, long n) {
        for (long i = 0; i < n; ++i) hash = (hash ^ p[i]) * 1099511628211ull, opaque += p[i] != 0;
    };
    const csp::Block block{it};
    for (int y = 0; y < all.bottom;) {
        int next = all.bottom;
        for (int x = 0; x < all.right;) {
            csp::seek(it, x, y);
            const csp::Rect r = csp::at<csp::Rect>(it, 0x70);
            if (!r.contains(x, y)) return logf("canvas: no tile at %d,%d", x, y);
            for (long row = 0; row < r.bottom - r.top; ++row) {
                if (block.plane0()) add(block.plane0() + row * block.pitch0(), r.right - r.left);
                if (block.plane1()) add(block.plane1() + row * block.pitch1(), (r.right - r.left) * 4);
            }
            x = r.right;
            next = r.bottom;
        }
        y = next;
    }
    csp::function<void (*)(void*)>(address::iteratorEnd)(it);
    logf("canvas %dx%d hash %016llx, %ld bytes set", all.right, all.bottom, hash, opaque);
}

void pressUndo(NSMenu* menu) {
    for (NSMenuItem* item in menu.itemArray) {
        if (item.submenu) pressUndo(item.submenu);
        else if ([item.keyEquivalent isEqualToString:@"z"] && item.keyEquivalentModifierMask == NSEventModifierFlagCommand) {
            logf("undo %d", int([NSApp sendAction:item.action to:item.target from:item]));
        }
    }
}

void on(const char* name, void (^action)()) {
    int token;
    const std::string full = std::string("local.csp-mac-turbo.") + name;
    notify_register_dispatch(full.c_str(), &token, dispatch_get_main_queue(), ^(int) { action(); });
}

void listViews(NSView* view, int depth) {
    const NSRect r = view.frame;
    logf("%*s%s %g,%g %gx%g%s%s%s", depth * 2, "", object_getClassName(view), r.origin.x, r.origin.y, r.size.width, r.size.height, view.hidden ? " hidden" : "",
         view.layer ? " layer " : "", view.layer ? object_getClassName(view.layer) : "");
    for (NSView* child in view.subviews) listViews(child, depth + 1);
}

void setMode(bool ours) {
    g_on = ours;
    enableHooks(ours);
    quickTracking(ours);
    logf("mode %s", ours ? "ours" : "csp");
}

}  // namespace

template <int I>
void watchedWarp(void* to, void* field, void* from, const csp::Rect* rect) {
    g_canvas = csp::at<void*>(to, 8);
    (I ? warpImageSmooth : warpImageNearest)(to, field, from, rect);
}

void wrap(std::vector<Replacement>& list) {
    for (Replacement& r : list) {
        if (!strcmp(r.name, "warpImageNearest")) r.function = reinterpret_cast<const void*>(&watchedWarp<0>);
        if (!strcmp(r.name, "warpImageSmooth")) r.function = reinterpret_cast<const void*>(&watchedWarp<1>);
    }
    for (Replacement& r : list) {
        const bool tip = !strncmp(r.name, "tip", 3), paint = !strncmp(r.name, "paint", 5) || !strncmp(r.name, "compositeNormal", 15);  // one tile each
        if ((!tip && !paint) || g_checked == kMaxChecked) continue;
        g_verdicts[g_checked].name = r.name;
        g_verdicts[g_checked].ours = r.function;
        r.function = checker(tip, g_checked++, std::make_integer_sequence<int, kMaxChecked>{});
    }
    list.push_back({"jobDab", reinterpret_cast<const void*>(&timedJob<0>), kBrushes, true});
    list.push_back({"jobComposite", reinterpret_cast<const void*>(&timedJob<1>), kBrushes, true});
}

// CSP ignores strokes while another app is in front; a measurement should not depend on that.
void pretendActive() {
    const auto always = [](Class owner, SEL question) {
        class_replaceMethod(owner, question, imp_implementationWithBlock(^BOOL(id) { return YES; }), "c@:");
    };
    always(NSApplication.class, @selector(isActive));
    always(NSWindow.class, @selector(isKeyWindow));
}

void start(const mach_header_64* csp) {
    g_csp = csp;
    pretendActive();
    on("on", ^{ setCheck(false); g_dabCheck = g_compositeCheck = false; setMode(true); });
    on("off", ^{ setCheck(false); g_dabCheck = g_compositeCheck = false; setMode(false); });
    on("twice", ^{ setMode(true); g_dabCheck = g_compositeCheck = true; });
    on("check", ^{ setMode(true); setCheck(true); });
    on("record", ^{ std::thread(record, 8.0).detach(); });
    on("hash", ^{ hashCanvas(); });
    on("undo", ^{ pressUndo(NSApp.mainMenu); });
    on("bench", ^{ runBench(); });
    on("views", ^{
        logf("%lu windows, %lu ordered, key %p main %p", NSApp.windows.count, NSApp.orderedWindows.count, NSApp.keyWindow, NSApp.mainWindow);
        for (NSWindow* window in NSApp.windows) {
            logf("window %ld %s visible %d", window.windowNumber, object_getClassName(window), window.visible);
            if (window.visible) listViews(window.contentView, 0);
        }
        for (NSWindow* window in NSApp.orderedWindows) logf("ordered %ld %s", window.windowNumber, object_getClassName(window));
    });
}

}  // namespace turbo::dev
#endif
