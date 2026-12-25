#pragma once
#import <AppKit/AppKit.h>

#include <vector>

namespace turbo {
// Before 5.0 CSP paints its canvases and palettes into one view, from a tree of parts of its own. The tree tells where
// the canvases are.
bool hasParts();  // false in a CSP other than the one this was made for
std::vector<NSRect> shownCanvases(NSWindow* window);  // in the coordinates of its content view; main thread only
}  // namespace turbo
