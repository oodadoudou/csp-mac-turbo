#include "spacing.h"

#include <cmath>

#include "csp_layout.h"

namespace turbo {
namespace {
constexpr double kStep = 0.03;         // of the diameter
constexpr double kSmallestRadius = 25;  // finer brushes are fast enough as they are
}  // namespace

PlaceDabFn g_cspPlaceDab = nullptr;

void placeDab(double size, void* brush, const void* pen, int a, int b, int c, void* dab, void* next) {
    g_cspPlaceDab(size, brush, pen, a, b, c, dab, next);
    const double radius = csp::at<double>(dab, 0);
    double& distance = csp::at<double>(next, 8);
    double& density = csp::at<double>(dab, 0x10);
    const double wanted = 2 * radius * kStep;
    if (radius < kSmallestRadius || !(distance > 0) || distance >= wanted) return;
    // Fewer dabs on top of each other have to cover as much as before.
    density = 1 - std::pow(1 - density, wanted / distance);
    distance = wanted;
}

}  // namespace turbo
