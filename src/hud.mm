#include "hud.h"

#import <AppKit/AppKit.h>

namespace turbo {
namespace {

constexpr NSTimeInterval kFade = 0.2;
constexpr CGFloat kHeight = 36, kPadding = 18, kRadius = 3, kFromTop = 96;

NSPanel* makePanel() {
    NSPanel* panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 100, kHeight)
                                                styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                                  backing:NSBackingStoreBuffered
                                                    defer:YES];
    panel.releasedWhenClosed = NO;
    panel.opaque = NO;
    panel.backgroundColor = NSColor.clearColor;
    panel.ignoresMouseEvents = YES;
    panel.level = NSStatusWindowLevel;
    panel.contentView.wantsLayer = YES;
    panel.contentView.layer.cornerRadius = kRadius;
    panel.contentView.layer.backgroundColor = [NSColor colorWithWhite:0.25 alpha:1].CGColor;
    panel.contentView.layer.borderWidth = 1;
    panel.contentView.layer.borderColor = [NSColor colorWithWhite:0.44 alpha:1].CGColor;
    NSTextField* label = [NSTextField labelWithString:@""];
    label.font = [NSFont systemFontOfSize:14 weight:NSFontWeightMedium];
    label.textColor = [NSColor colorWithWhite:0.95 alpha:1];
    [panel.contentView addSubview:label];
    return panel;
}

}  // namespace

void showHud(NSString* text, NSTimeInterval seconds) {
    static NSPanel* panel = makePanel();
    static NSUInteger shown = 0;
    NSTextField* label = panel.contentView.subviews.firstObject;
    label.stringValue = text;
    [label sizeToFit];
    const NSSize size = label.frame.size;
    const NSRect over = NSApp.mainWindow ? NSApp.mainWindow.frame : NSScreen.mainScreen.visibleFrame;
    const CGFloat width = size.width + kPadding * 2;
    [panel setFrame:NSMakeRect(NSMidX(over) - width / 2, NSMaxY(over) - kFromTop, width, kHeight) display:YES];
    [label setFrameOrigin:NSMakePoint(kPadding, (kHeight - size.height) / 2)];
    panel.alphaValue = 1;
    [panel orderFrontRegardless];
    const NSUInteger mine = ++shown;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (mine != shown) return;
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext* context) {
            context.duration = kFade;
            panel.animator.alphaValue = 0;
        } completionHandler:^{
            if (mine == shown) [panel orderOut:nil];
        }];
    });
}

}  // namespace turbo
