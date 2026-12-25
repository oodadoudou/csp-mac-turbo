#include "grey.h"

#import <AppKit/AppKit.h>
#import <CoreImage/CoreImage.h>

#include "board.h"
#include "csp_build.h"
#include "extend.h"
#include "log.h"

// Lies on top of a canvas and takes the colour out of what is behind it. macOS does that on the GPU while it puts the
// window together, so painting costs CSP nothing extra. It has to be the canvas's neighbour: inside the canvas it would
// not see the picture.
@interface CSPMTGreyCover : NSView
- (instancetype)initOver:(NSView*)canvas;
@end

@implementation CSPMTGreyCover {
@public
    __weak NSView* _canvas;
}
- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    self.wantsLayer = YES;
    self.layerUsesCoreImageFilters = YES;
    self.layer.masksToBounds = YES;  // otherwise the whole window turns grey
    // Core Image works in linear light, where these weights give the luminance.
    CIVector* luminance = [CIVector vectorWithX:0.2126 Y:0.7152 Z:0.0722 W:0];
    self.backgroundFilters = @[ [CIFilter filterWithName:@"CIColorMatrix"
                                     withInputParameters:@{@"inputRVector" : luminance, @"inputGVector" : luminance, @"inputBVector" : luminance}] ];
    return self;
}
- (instancetype)initOver:(NSView*)canvas {
    if (!(self = [self initWithFrame:canvas.frame])) return nil;
    _canvas = canvas;
    self.hidden = canvas.hidden;
    canvas.postsFrameChangedNotifications = YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(follow) name:NSViewFrameDidChangeNotification object:canvas];
    return self;
}
- (void)follow {
    if (NSView* canvas = _canvas) self.frame = canvas.frame;
}
- (NSView*)hitTest:(NSPoint)point { return nil; }
- (BOOL)isAccessibilityElement { return NO; }
@end

namespace turbo {
namespace {

using Moved = void (*)(id, SEL);
using SetHidden = void (*)(id, SEL, BOOL);
Moved g_moved = nullptr;
SetHidden g_setHidden = nullptr;
NSMutableArray<CSPMTGreyCover*>* g_covers = nil;  // nil while colours are shown

Class canvasClass() { return NSClassFromString(@"PWLegacyNormalBoardViewMac"); }

void uncover(NSView* canvas) {
    for (CSPMTGreyCover* cover in [g_covers copy]) {
        if (cover->_canvas && cover->_canvas != canvas) continue;
        [cover removeFromSuperview];
        [g_covers removeObject:cover];
    }
}

void cover(NSView* canvas) {
    uncover(canvas);
    if (!g_covers || !canvas.window || !canvas.superview) return;
    CSPMTGreyCover* cover = [[CSPMTGreyCover alloc] initOver:canvas];
    [canvas.superview addSubview:cover positioned:NSWindowAbove relativeTo:canvas];
    [g_covers addObject:cover];
}

void coverAll(NSView* view) {
    if ([view isKindOfClass:canvasClass()]) return cover(view);
    for (NSView* child in [view.subviews copy]) coverAll(child);
}

// CSP opens, closes and hides canvases while they are shown in grey.
void movedToWindow(NSView* canvas, SEL selector) {
    g_moved(canvas, selector);
    if (g_covers) dispatch_async(dispatch_get_main_queue(), ^{ cover(canvas); });  // not while AppKit is changing the views
}

void setHidden(NSView* canvas, SEL selector, BOOL hidden) {
    g_setHidden(canvas, selector, hidden);
    for (CSPMTGreyCover* cover in g_covers)
        if (cover->_canvas == canvas) cover.hidden = hidden;
}

bool hasCanvasAt(NSPoint point, NSView* view) {
    if (view.hidden) return false;
    if ([view isKindOfClass:canvasClass()]) return NSPointInRect([view convertPoint:point fromView:nil], view.bounds);
    for (NSView* child in view.subviews)
        if (hasCanvasAt(point, child)) return true;
    return false;
}

bool watchCanvases() {
    if (g_moved) return true;
    const Class type = canvasClass();
    if (!type) return false;
    extend(type, @selector(viewDidMoveToWindow), g_moved, Moved(&movedToWindow));
    extend(type, @selector(setHidden:), g_setHidden, SetHidden(&setHidden));
    return true;
}

// ---- canvases that are not views of their own ----

void place(NSWindow* window) {
    NSView* content = window.contentView;
    const std::vector<NSRect> places = shownCanvases(window);
    NSMutableArray<CSPMTGreyCover*>* covers = [NSMutableArray array];
    for (CSPMTGreyCover* cover in g_covers)
        if (cover.superview == content) [covers addObject:cover];
    while (covers.count > places.size()) {
        [covers.lastObject removeFromSuperview];
        [g_covers removeObject:covers.lastObject];
        [covers removeLastObject];
    }
    for (size_t i = 0; i < places.size(); ++i) {
        if (i < covers.count) {
            if (!NSEqualRects(covers[i].frame, places[i])) covers[i].frame = places[i];
            continue;
        }
        CSPMTGreyCover* cover = [[CSPMTGreyCover alloc] initWithFrame:places[i]];
        [content addSubview:cover];
        [g_covers addObject:cover];
    }
}

void placeAll() {
    for (NSWindow* window in NSApp.windows)
        if (window.visible) place(window);
}

// CSP says nothing when a canvas moves, so they are looked up before each time the screen is brought up to date.
void followCanvases(bool on) {
    static CFRunLoopObserverRef observer = nullptr;
    if (on == bool(observer)) return;
    if (!on) {
        CFRunLoopObserverInvalidate(observer);
        CFRelease(observer);
        observer = nullptr;
        return;
    }
    observer = CFRunLoopObserverCreateWithHandler(nullptr, kCFRunLoopBeforeWaiting, true, 0, ^(CFRunLoopObserverRef, CFRunLoopActivity) { placeAll(); });
    CFRunLoopAddObserver(CFRunLoopGetMain(), observer, kCFRunLoopCommonModes);
}

}  // namespace

// CSP's main window takes the presses for its canvases, so the place decides, not the view that is hit.
bool isOnCanvas(NSEvent* press) {
    NSWindow* window = press.window;
    if (!window) return false;
    if (!hasParts()) return canvasClass() && hasCanvasAt(press.locationInWindow, window.contentView);
    const NSPoint point = [window.contentView convertPoint:press.locationInWindow fromView:nil];
    for (const NSRect& canvas : shownCanvases(window))
        if (NSPointInRect(point, canvas)) return true;
    return false;
}

bool hasGrey() { return layout::ownCanvas || hasParts(); }

void showGrey(bool on) {
    if (!hasGrey() || on == bool(g_covers)) return;
    if (hasParts()) followCanvases(on);
    if (!on) {
        for (CSPMTGreyCover* cover in g_covers) [cover removeFromSuperview];
        g_covers = nil;
        return;
    }
    if (hasParts()) {
        g_covers = [NSMutableArray array];
        return placeAll();
    }
    if (!watchCanvases()) return logf("no canvas view in this CSP, no grey view");
    g_covers = [NSMutableArray array];
    for (NSWindow* window in NSApp.windows) coverAll(window.contentView);
}

}  // namespace turbo
