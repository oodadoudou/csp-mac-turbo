#include "tracking.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <atomic>

#include "csp_layout.h"

namespace turbo {
namespace {

using NextEvent = NSEvent* (*)(id, SEL, NSEventMask, NSDate*, NSRunLoopMode, BOOL);
constexpr uint64_t kCaller = address::dragLoop;  // CSP's own window class passes the request on from here
constexpr NSEventMask kKeyOrRelease = 0xc06;     // what the drag loop waits 16 ms for
constexpr NSEventMask kMovement = 0xf403ffe;     // what it takes next; other loops ask for other events
NextEvent g_next = nullptr;
std::atomic<bool> g_quick{false};

bool isDrag(NSEvent* event) {
    return event.type == NSEventTypeLeftMouseDragged;
}

NSEvent* nextEvent(id self, SEL selector, NSEventMask mask, NSDate* until, NSRunLoopMode mode, BOOL dequeue) {
    const bool ours = g_quick.load(std::memory_order_relaxed) && dequeue && __builtin_return_address(0) == csp::function<void*>(kCaller);
    if (ours && mask == kKeyOrRelease) {
        // A release must not overtake the movements before it, or the slider stops short of where it was dropped.
        NSEvent* first = g_next(self, selector, mask | NSEventMaskLeftMouseDragged, NSDate.distantPast, mode, NO);
        return !first || isDrag(first) ? nil : g_next(self, selector, mask, NSDate.distantPast, mode, YES);
    }
    NSEvent* event = g_next(self, selector, mask, until, mode, dequeue);
    if (!ours || mask != kMovement) return event;
    // Movements that piled up while the preview was drawn: only the latest position matters.
    while (event && isDrag(event)) {
        NSEvent* following = g_next(self, selector, mask, NSDate.distantPast, mode, NO);
        if (!following || !isDrag(following)) break;
        event = g_next(self, selector, mask, NSDate.distantPast, mode, YES);
    }
    return event;
}

// CSP sets the brush cursor again for every movement, and every time macOS asks the window server twice and waits.
// The same cursor is passed on again only after a moment, in case something else has changed it meanwhile.
using SetCursor = void (*)(id, SEL);
constexpr NSTimeInterval kCursorHolds = 0.1;
SetCursor g_setCursor = nullptr;

void setCursor(NSCursor* self, SEL selector) {
    static NSCursor* last = nil;
    static NSTimeInterval at = 0;
    const NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
    if (g_quick.load(std::memory_order_relaxed) && self == last && now - at < kCursorHolds) return;
    if (NSThread.isMainThread) last = self, at = now;
    g_setCursor(self, selector);
}

template <class F>
void swizzle(Class owner, SEL selector, F& original, F replacement) {
    Method method = class_getInstanceMethod(owner, selector);
    original = reinterpret_cast<F>(method_getImplementation(method));
    method_setImplementation(method, reinterpret_cast<IMP>(replacement));
}

}  // namespace

void quickTracking(bool on) {
    if (on && !g_next) {
        swizzle(NSWindow.class, @selector(nextEventMatchingMask:untilDate:inMode:dequeue:), g_next, NextEvent(&nextEvent));
        swizzle(NSCursor.class, @selector(set), g_setCursor, SetCursor(&setCursor));
    }
    g_quick = on;
}

}  // namespace turbo
