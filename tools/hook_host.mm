// End-to-end check without CSP running: CSP's code is mapped into this process, the real bundle redirects it,
// then the redirected entries are called and compared. Usage: hook_host <thin arm64 CSP binary> <bundle executable>
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <notify.h>

#include <atomic>
#include <thread>
#include <vector>

#include "image.h"
#include "../src/csp_layout.h"

using turbo::csp::at;
static int g_failures = 0;
static void check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); g_failures += !ok; }

struct Row {
    alignas(16) char self[0x300]{}, block[0x140]{};
    std::vector<uint16_t> px = std::vector<uint16_t>(256);
    Row() {
        for (int i = 0; i < 256; ++i) px[i] = uint16_t(i * 97 % 0x8001);
        at<void*>(self, 0x148) = block; at<void*>(self, 0xf0) = block;
        at<void*>(block, 0x58) = px.data();
        at<unsigned>(self, 0x1e0) = 0x8000;
    }
};

constexpr uint64_t kPage = turbo::address::tipSolid & ~0x3fffull;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    char* image = loadImage(argv[1]);
    const auto solid = reinterpret_cast<void (*)(void*, int, int, int, unsigned)>(image + (turbo::address::tipSolid - kBase));
    const auto neighbour = reinterpret_cast<void* (*)(void*)>(image + (turbo::address::planePixels - kBase));
    const auto run = [&] { Row r; solid(r.self, 0, 255, 0, 0x3000); return r.px; };
    const auto before = run();
    const std::vector<char> untouched(image + (kPage - kBase), image + (kPage - kBase) + 0x4000);

    void* h = dlopen(argv[2], RTLD_NOW);
    if (!h) return puts(dlerror()), 1;
    const auto activate = reinterpret_cast<bool (*)(const mach_header_64*)>(dlsym(h, "turboActivateForTest"));
    const auto enable = reinterpret_cast<void (*)(bool)>(dlsym(h, "turboEnableForTest"));

    char* wrong = image + sizeof(mach_header_64);
    const auto* mh = reinterpret_cast<const mach_header_64*>(image);
    for (uint32_t i = 0; i < mh->ncmds && reinterpret_cast<load_command*>(wrong)->cmd != LC_UUID; ++i) wrong += reinterpret_cast<load_command*>(wrong)->cmdsize;
    mprotect(image, 0x4000, PROT_READ | PROT_WRITE);
    wrong[8] ^= 1;
    check(!activate(mh), "another CSP build is left alone");
    wrong[8] ^= 1;
    mprotect(image, 0x4000, PROT_READ | PROT_EXEC);

    check(activate(mh), "bundle activates on CSP's code");
    check(memcmp(untouched.data(), image + (kPage - kBase), 0x4000) != 0, "code page is redirected");
    Dl_info info{};
    const auto slot = at<void*>(image, turbo::address::slots - kBase + 16);
    check(dladdr(slot, &info) && strstr(info.dli_fname, "CSPMacTurbo"), "entry goes to the bundle");
    check(run() == before, "accelerated result equals CSP's");
    enable(false);
    check(at<void*>(image, turbo::address::slots - kBase + 16) != slot, "switching off restores CSP's code");
    check(run() == before, "CSP's code still runs through the trampoline");
    enable(true);
    Row r;
    check(neighbour(r.block) == r.px.data(), "other functions are unaffected");

    std::atomic<bool> stop{false};
    std::thread flip([&] { while (!stop) { enable(false); enable(true); } });
    bool steady = true;
    for (int i = 0; i < 200000; ++i) steady &= run() == before;
    stop = true;
    flip.join();
    check(steady, "switching while drawing never changes a result");

    if (argc > 3) {  // developer tools: profiler and stroke benchmark in an off-screen window
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyAccessory;
        NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-6000, -6000, 400, 300) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        [w orderBack:nil];
        std::atomic<bool> done{false};
        std::thread busy([&] { while (!done) run(); });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 5), dispatch_get_main_queue(), ^{ notify_post("local.csp-mac-turbo.record"); notify_post("local.csp-mac-turbo.bench"); });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [NSApp stop:nil]; [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO]; });
        [NSApp run];
        done = true;
        busy.join();
    }
    return g_failures != 0;
}
