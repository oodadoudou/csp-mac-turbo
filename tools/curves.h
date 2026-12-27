#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "../src/csp_layout.h"

// Curves and matrices like the ones CSP prepares when it starts; ours find them where CSP keeps its own.
struct Curves {
    alignas(16) char raw[0x1b0]{};
    std::vector<uint16_t> first[5], second = std::vector<uint16_t>(0x8001), firstBack = std::vector<uint16_t>(0x10001), secondBack[5];
    const uint16_t *firsts[5], *seconds[5];
    explicit Curves(std::mt19937& rng) {
        for (int i = 0; i < 5; ++i) {
            first[i].resize(0x8001), secondBack[i].resize(0x8001);
            for (size_t k = 0; k < first[i].size(); ++k) first[i][k] = uint16_t(32768 * pow(k / 32768.0, 1 + i * 0.35));
            for (size_t k = 0; k < secondBack[i].size(); ++k) secondBack[i][k] = uint16_t(32768 * pow(k / 32768.0, 1 / (1 + i * 0.35)));
            firsts[i] = first[i].data(), seconds[i] = secondBack[i].data();
        }
        for (size_t k = 0; k < second.size(); ++k) second[k] = uint16_t(32768 * cbrt(k / 32768.0));
        for (size_t k = 0; k < firstBack.size(); ++k) firstBack[k] = uint16_t(std::min(32768.0, 32768 * pow(k / 32768.0, 3)));
        for (int i = 0; i < 18; ++i) turbo::csp::at<int32_t>(raw, 4 * i) = int32_t(rng() % 200000) - (i < 9 ? 60000 : 90000);
        using turbo::csp::at;
        at<const void*>(raw, 0x160) = second.data(), at<const void*>(raw, 0x168) = firstBack.data();
        at<const void*>(raw, 0x180) = firsts, at<const void*>(raw, 0x198) = seconds;
    }
};
