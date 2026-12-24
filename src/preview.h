#pragma once
#include <cstdint>

namespace turbo {
// Tonal corrections: CSP waits until a slider has rested for 200 ms before it starts on the preview, on one thread.
// Here the preview follows the slider.
using PreviewEventFn = int (*)(void* dialog, void* event);
using HsvStepFn = int (*)(void* filter);
using PanelFn = int (*)(void* panel);
extern PreviewEventFn g_cspPreviewEvent;
extern PanelFn g_cspCurveChanged, g_cspCurveTick, g_cspLevelsChanged, g_cspLevelsTick;
extern HsvStepFn g_cspHsvStep;

int previewEvent(void* dialog, void* event);
using CurveDialogFn = int (*)(void*, void*, void*, void*);
using CurvePointFn = void (*)(void* view, uint64_t mouse, void* area);
extern CurveDialogFn g_cspCurveDialog;
extern CurvePointFn g_cspCurvePoint;

int curveDialog(void* filter, void* parent, void* a, void* b);
void curvePoint(void* view, uint64_t mouse, void* area);
int curveChanged(void* panel);
int curveTick(void* panel);
int levelsChanged(void* panel);
int levelsTick(void* panel);
int hsvStep(void* filter);  // one tile
}  // namespace turbo
