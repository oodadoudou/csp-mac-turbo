// The adjustable spacing step: which dabs it moves apart, how far, and that the covered amount stays the same.
#include <cmath>
#include <cstdio>

#include "../src/csp_layout.h"
#include "../src/spacing.h"

using turbo::csp::at;
static int g_failures = 0;
static void check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); g_failures += !ok; }

static double g_radius, g_distance;
static void csp(double, void*, const void*, int, int, int, void* dab, void* next) {
    at<double>(dab, 0) = g_radius;
    at<double>(dab, 0x10) = 0.2;
    at<double>(next, 8) = g_distance;
}

struct Placed { double distance, density; };
static Placed place(double radius, double distance, int percent) {
    alignas(8) char dab[0x40]{}, next[0x40]{};
    g_radius = radius;
    g_distance = distance;
    turbo::setSpacing(percent);
    turbo::placeDab(0, nullptr, nullptr, 0, 0, 0, dab, next);
    return {at<double>(next, 8), at<double>(dab, 0x10)};
}

int main() {
    turbo::g_cspPlaceDab = csp;
    bool steps = true, cover = true;
    for (int percent = 1; percent <= 10; ++percent) {
        const Placed p = place(500, 5, percent);  // CSP itself uses 0.5 %
        steps &= std::abs(p.distance - 10.0 * percent) < 1e-9;
        cover &= std::abs(std::pow(1 - p.density, 5 / p.distance) - 0.8) < 1e-9;
    }
    check(steps, "every step from 1 to 10 % gives that distance");
    check(cover, "fewer dabs cover as much as before");
    check(place(500, 60, 5).distance == 60 && place(500, 60, 5).density == 0.2, "dabs further apart are left alone");
    check(place(20, 0.2, 10).distance == 0.2, "small brushes are left alone");
    check(place(500, 5, 0).distance == 10 && place(500, 5, 90).distance == 100, "values out of range are limited");
    return g_failures != 0;
}
