#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>

#include <vector>

#include "blur.h"
#include "compositor.h"
#include "dab.h"
#include "dev.h"
#include "edge.h"
#include "hooks.h"
#include "kernels.h"
#include "liquify.h"
#include "log.h"
#include "mix.h"
#include "pickup.h"
#include "smear.h"
#include "paint.h"
#include "parallel.h"
#include "picker.h"
#include "preview.h"
#include "settings.h"
#include "spacing.h"
#include "texture.h"
#include "tips.h"
#include "tracking.h"
#include "wait.h"

namespace turbo {
namespace {

template <class F>
Replacement with(const char* name, F* f, Feature feature = kBrushes) { return {name, reinterpret_cast<const void*>(f), feature}; }

std::vector<Replacement> replacements() {
    std::vector<Replacement> list = {
        with("compositeNormalOpaque", compositeNormalOpaque), with("compositeNormal", compositeNormal),
        with("tipSolid", tipSolid),                           with("tipRound", tipRound),
        with("tipRoundRotated", tipRoundRotated),             with("tipImageNearest", tipImageNearest),
        with("tipImageSmooth", tipImageSmooth),               with("tipImageNearestFull", tipImageNearestFull),
        with("tipImageSmoothFull", tipImageSmoothFull),       with("paintNormal", paintNormal),
        with("paintNormalColours", paintNormalColours),       with("paintMultiply", paintMultiply),
        with("edgeDistance", edgeDistance),                   with("texturePixel", texturePixel),
        with("waitForWorker", waitForWorker),                 with("compositeTiles", compositeTiles),
        with("compositePrepared", compositePrepared),         with("blurAcross", blurAcross),
        with("blurDown", blurDown),                           with("blurPlainAcross", blurPlainAcross),
        with("blurPlainDown", blurPlainDown),
        with("warpFieldNearest", warpFieldNearest, kLiquify), with("warpFieldSmooth", warpFieldSmooth, kLiquify),
        with("warpImageNearest", warpImageNearest, kLiquify), with("warpImageSmooth", warpImageSmooth, kLiquify),
        with("previewEvent", previewEvent, kPreview),         with("hsvStep", hsvStep, kPreview),
        with("curveChanged", curveChanged, kPreview),         with("curveTick", curveTick, kPreview),
        with("levelsChanged", levelsChanged, kPreview),       with("levelsTick", levelsTick, kPreview),
        with("curveDialog", curveDialog, kPreview),           with("curvePoint", curvePoint, kPreview),
        with("dabSpan", dabSpan),                             with("dabTipSpan", dabTipSpan),
        with("dabSoftRound", dabSoftRound),                   with("dabHardRound", dabHardRound),
        with("dabFlatRound", dabFlatRound),                   with("dabTip", dabTip),
        with("dabUprightTip", dabUprightTip),                 with("placeDab", placeDab, kSpacing),
        with("mixTip", mixTip),                               with("mixRound", mixRound),
        with("mixSolid", mixSolid),                           with("mixSumRound", mixSumRound),
        with("mixSumTip", mixSumTip),                         with("tipRoundFull", tipRoundFull),
        with("smearSum", smearSum),                           with("smearSolid", smearSolid),
        with("smearRound", smearRound),                       with("smearTip", smearTip),
        with("colourRound", colourRound),                     with("colourTip", colourTip),
        with("blurRound", blurRound),                         with("blurTip", blurTip),
        with("parallelLoop", parallelLoop),
        with("pickupCopy", pickupCopy),                       with("pickupMix", pickupMix),
    };
#if TURBO_DEV
    dev::wrap(list);
#endif
    return list;
}

template <class F>
void link(F& target, const char* name) { target = reinterpret_cast<F>(original(name)); }

template <class F>
F* cspVersion(const char* name) { return reinterpret_cast<F*>(original(name)); }

void linkOriginals() {
    g_cspEdgeDistance = cspVersion<int(void*, int, int, double*, uint16_t*)>("edgeDistance");
    g_cspPaint = {cspVersion<void(void*, uint64_t, uint64_t)>("paintNormal"), cspVersion<void(void*, uint64_t, uint64_t)>("paintNormalColours"),
                  cspVersion<void(void*, uint64_t, uint64_t)>("paintMultiply")};
    g_cspCompositeTiles = cspVersion<void(void*, uint64_t, uint64_t)>("compositeTiles");
    g_cspBlurAcross = cspVersion<std::remove_pointer_t<BlurAcrossFn>>("blurAcross");
    g_cspBlurDown = cspVersion<std::remove_pointer_t<BlurDownFn>>("blurDown");
    g_cspBlurPlainAcross = cspVersion<std::remove_pointer_t<BlurPlainFn>>("blurPlainAcross");
    g_cspBlurPlainDown = cspVersion<std::remove_pointer_t<BlurPlainFn>>("blurPlainDown");
    g_cspCompositePrepared = cspVersion<void(void*, uint64_t, uint64_t)>("compositePrepared");
    link(g_cspWarpFieldNearest, "warpFieldNearest");
    link(g_cspWarpFieldSmooth, "warpFieldSmooth");
    link(g_cspWarpImageNearest, "warpImageNearest");
    link(g_cspWarpImageSmooth, "warpImageSmooth");
    link(g_cspPreviewEvent, "previewEvent");
    link(g_cspHsvStep, "hsvStep");
    link(g_cspCurveChanged, "curveChanged");
    link(g_cspCurveTick, "curveTick");
    link(g_cspLevelsChanged, "levelsChanged");
    link(g_cspLevelsTick, "levelsTick");
    link(g_cspCurveDialog, "curveDialog");
    link(g_cspCurvePoint, "curvePoint");
    link(g_cspDab.span, "dabSpan");
    link(g_cspDab.tipSpan, "dabTipSpan");
    link(g_cspDab.softRound, "dabSoftRound");
    link(g_cspDab.hardRound, "dabHardRound");
    link(g_cspDab.flatRound, "dabFlatRound");
    link(g_cspDab.tip, "dabTip");
    link(g_cspDab.uprightTip, "dabUprightTip");
    link(g_cspPlaceDab, "placeDab");
    link(g_cspMix.tip, "mixTip");
    link(g_cspMix.round, "mixRound");
    link(g_cspMix.solid, "mixSolid");
    link(g_cspMix.sumRound, "mixSumRound");
    link(g_cspMix.sumTip, "mixSumTip");
    link(g_cspSmear.sum, "smearSum");
    link(g_cspSmear.solid, "smearSolid");
    link(g_cspSmear.round, "smearRound");
    link(g_cspSmear.tip, "smearTip");
    link(g_cspSmear.colourRound, "colourRound");
    link(g_cspSmear.colourTip, "colourTip");
    link(g_cspSmear.blurRound, "blurRound");
    link(g_cspSmear.blurTip, "blurTip");
    link(g_cspPickup.copy, "pickupCopy");
    link(g_cspParallelLoop, "parallelLoop");
}

// CSP unloads filter plug-ins it has not used for a while; redirected code must stay.
bool pin() {
    Dl_info info{};
    return dladdr(reinterpret_cast<const void*>(&pin), &info) &&
           dlopen(info.dli_fname, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE) != nullptr;
}

bool activate(const mach_header_64* image) {
    static bool active = false;
    if (active) return true;
    if (!pin()) {
        logf("cannot stay loaded, staying idle");
        return false;
    }
    linkOriginals();
    const auto list = replacements();
    if (!installHooks(image, list.data(), int(list.size()))) return false;
#if TURBO_DEV
    dev::start(image);
#endif
    return active = true;
}

const mach_header_64* cspImage() { return reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(0)); }

// Until it is switched on for the first time, CSP's code is not touched at all.
void set(bool on, uint32_t features) {
    static bool current = false;
    chooseFeatures(features);
    showPicker(features & kPicker, cspImage());
    if (on == current || (on && !activate(cspImage()))) return;
    current = on;
    enableHooks(on);
    quickTracking(on);
    announceActive();
    logf("switched %s", on ? "on" : "off");
}

__attribute__((constructor)) void onLoad() {
    if ([NSBundle.mainBundle.bundleIdentifier hasPrefix:@"jp.co.celsys."] && openOwnFile()) watchSettings(set);
}

}  // namespace
}  // namespace turbo

#if TURBO_DEV
extern "C" __attribute__((visibility("default"))) bool turboActivateForTest(const mach_header_64* image) { return turbo::activate(image); }
extern "C" __attribute__((visibility("default"))) void turboEnableForTest(bool on) { turbo::enableHooks(on); }
#endif
