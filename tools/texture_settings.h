#pragma once
// Random but valid settings for CSP's paper texture object.
#include <cmath>
#include <cstdint>
#include <random>

#include "../src/csp_layout.h"

inline void randomTexture(void* raw, uint8_t* pixels, int w, int h, int mode, std::mt19937& rng) {
    using turbo::csp::at;
    const auto pick = [&](uint32_t n) { return int(rng() % n); };
    const bool plain = !pick(4);  // neither turned nor scaled, which has its own shortcut
    const double angle = !plain && pick(3) ? pick(6283) / 1000.0 : 0, scale = plain ? 1 : 0.1 + pick(300) / 100.0;
    at<uint8_t*>(raw, 0x40) = pixels;
    at<int>(raw, 0x48) = mode;
    at<int>(raw, 0x4c) = pick(4) ? pick(1025) : pick(10241);
    at<int>(raw, 0x50) = pick(0x8001);
    at<int>(raw, 0x54) = pick(2);
    at<int64_t>(raw, 0x58) = llround(sin(angle) * scale * 4294967296.0);
    at<int64_t>(raw, 0x60) = llround(cos(angle) * scale * 4294967296.0);
    at<int>(raw, 0x68) = pick(4000) - 2000;
    at<int>(raw, 0x6c) = pick(4000) - 2000;
    at<int>(raw, 0x70) = w;
    at<int>(raw, 0x74) = h;
    at<int>(raw, 0x78) = w;
    at<int>(raw, 0x7c) = pick(2);
    at<int>(raw, 0x80) = pick(2);
    at<int>(raw, 0x84) = pick(0x8001);
    at<int>(raw, 0x88) = pick(2);
    const int low = pick(0x4000), high = low + 1 + pick(0x4000), first = pick(0x4000), last = first + pick(0x4001);
    at<int>(raw, 0x8c) = low;
    at<int>(raw, 0x90) = high;
    at<int>(raw, 0x94) = first;
    at<int>(raw, 0x98) = last;
    at<int>(raw, 0x9c) = int(int64_t(last - first) * 32768 / (high - low));
}
