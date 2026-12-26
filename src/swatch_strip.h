#pragma once
#include "picker_more.h"

// The colours the user keeps, or the last ones painted with. Both outlive CSP.
@interface CSPMTSwatchStrip : NSView {
@public
    std::function<void(turbo::Rgb)> onPick;
}
- (void)applyLanguage;
- (void)fit:(const turbo::layout::Parts&)parts;
- (void)show:(turbo::Rgb)colour;  // the one the plus would keep
- (void)painted:(turbo::Rgb)colour;
@end
