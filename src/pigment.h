#pragma once
#include "colour.h"

namespace turbo {
// Mixes the way paint does: blue and yellow give green. Ends exactly at the two colours.
Rgb mixPaint(Rgb from, Rgb to, double t);
}  // namespace turbo
