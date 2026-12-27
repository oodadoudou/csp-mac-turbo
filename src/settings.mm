#include "settings.h"

#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <notify.h>

#include "extend.h"
#include "grey.h"
#include "hooks.h"
#include "hud.h"
#include "language.h"
#include "picker.h"
#include "spacing.h"

namespace turbo {

NSUserDefaults* settingsStore() {
    static NSUserDefaults* store = [[NSUserDefaults alloc] initWithSuiteName:@"local.csp-mac-turbo"];
    return store;
}

bool inChinese() {
    NSString* chosen = [settingsStore() stringForKey:@"language"];
    return [(chosen ?: NSLocale.preferredLanguages.firstObject) hasPrefix:@"zh"];
}

bool isOn(const char* key, bool otherwise) {
    id value = [settingsStore() objectForKey:@(key)];
    return [value isKindOfClass:NSNumber.class] ? [value boolValue] : otherwise;
}

namespace {

constexpr char kChanged[] = "local.csp-mac-turbo.changed";
constexpr char kGrey[] = "grey", kPickerShown[] = "picker";
constexpr NSEventModifierFlags kModifiers =
    NSEventModifierFlagCommand | NSEventModifierFlagOption | NSEventModifierFlagControl | NSEventModifierFlagShift;

void (*g_apply)(bool, uint32_t) = nullptr;
bool g_active = false;  // CSP's code has been redirected at least once

bool enabled() { return isOn("enabled", true); }

uint32_t features() {
    return kBrushes | (isOn("liquify", true) ? kLiquify : 0) | (isOn("preview", true) ? kPreview : 0) | (isOn("spacing", false) ? kSpacing : 0) |
           (isOn(kPickerShown, false) ? kPicker : 0);
}

int spacingStep() {
    id value = [settingsStore() objectForKey:@"spacingStep"];
    return [value isKindOfClass:NSNumber.class] ? [value intValue] : 3;
}

void apply() {
    setSpacing(spacingStep());
    g_apply(enabled(), features());
    showGrey(isOn(kGrey, false));
}

// Read while loading: an update can replace the files on disk while this copy keeps running.
NSString* loadedBuild() {
    static NSString* build = [] {
        Dl_info self{};
        if (!dladdr(reinterpret_cast<const void*>(&announceActive), &self)) return @"";
        NSURL* contents = [NSURL fileURLWithPath:@(self.dli_fname)].URLByDeletingLastPathComponent.URLByDeletingLastPathComponent;
        id version = [NSDictionary dictionaryWithContentsOfURL:[contents URLByAppendingPathComponent:@"Info.plist"] error:nil][@"CFBundleVersion"];
        return [version isKindOfClass:NSString.class] ? (NSString*)version : @"";
    }();
    return build;
}

// ⌥⌘B until another one is chosen, as in the control panel. An empty entry means none.
NSDictionary* greyShortcut() {
    return [settingsStore() dictionaryForKey:@"greyShortcut"] ?: @{@"code" : @11, @"flags" : @(NSEventModifierFlagOption | NSEventModifierFlagCommand)};
}

bool matches(NSEvent* event, NSDictionary* wanted) {
    NSNumber *code = wanted[@"code"], *flags = wanted[@"flags"];
    if (![code isKindOfClass:NSNumber.class] || ![flags isKindOfClass:NSNumber.class]) return false;
    return event.keyCode == code.intValue && (event.modifierFlags & kModifiers) == (flags.unsignedLongValue & kModifiers);
}

void toggle() {
    const bool on = !enabled();
    choose("enabled", on);
    showHud(on ? say(@"加速中", @"Acceleration on") : say(@"已暂停", @"Acceleration paused"));
}

void toggleGrey() { choose(kGrey, !isOn(kGrey, false)); }

// CSP takes the keys it knows before event monitors hear of them, so this looks first. It only sees keys pressed
// inside CSP: that needs no permission and never gets in the way of other apps.
using SendEvent = void (*)(id, SEL, NSEvent*);
SendEvent g_sendEvent = nullptr;

void sendEvent(id app, SEL selector, NSEvent* event) {
    if (event.type == NSEventTypeLeftMouseDown) notePress(event);
    if (event.type != NSEventTypeKeyDown) return g_sendEvent(app, selector, event);
    const auto action = matches(event, [settingsStore() dictionaryForKey:@"shortcut"]) ? toggle : hasGrey() && matches(event, greyShortcut()) ? toggleGrey : nullptr;
    if (!action) return g_sendEvent(app, selector, event);
    if (!event.isARepeat) action();
}

void greet() {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{
        if (enabled()) showHud(say(@"加速中", @"Acceleration on"), 1.8);
    });
}

// Once per start, as soon as CSP's own window is there. Says nothing while paused.
void greetWhenOpen() {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (NSApp.mainWindow) return greet();
        static id observer = nil;
        observer = [NSNotificationCenter.defaultCenter addObserverForName:NSWindowDidBecomeMainNotification object:nil queue:nil usingBlock:^(NSNotification*) {
            [NSNotificationCenter.defaultCenter removeObserver:observer];
            greet();
        }];
    });
}

}  // namespace

void watchSettings(void (*use)(bool, uint32_t)) {
    g_apply = use;
    loadedBuild();
    // Every start is in colour and without the picker.
    [settingsStore() removeObjectForKey:@(kGrey)];
    [settingsStore() removeObjectForKey:@(kPickerShown)];
    notify_post(kChanged);
    int token;
    notify_register_dispatch(kChanged, &token, dispatch_get_main_queue(), ^(int) { apply(); });
    dispatch_async(dispatch_get_main_queue(), ^{ extend(NSApp.class, @selector(sendEvent:), g_sendEvent, SendEvent(&sendEvent)); });
    apply();
    if (g_active) greetWhenOpen();
}

void choose(const char* key, bool on) {
    [settingsStore() setBool:on forKey:@(key)];
    apply();
    notify_post(kChanged);
}

void announceActive() {
    [settingsStore() setObject:@{@"pid" : @(getpid()), @"build" : loadedBuild()} forKey:@"active"];
    notify_post(kChanged);
    g_active = true;
}

}  // namespace turbo
