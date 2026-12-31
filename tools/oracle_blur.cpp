// The sliding average of blur brushes: CSP's compiled code versus ours. Usage: oracle_blur <thin arm64 CSP binary>
#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/blur.h"
#include "../src/csp_layout.h"
#include "../src/pool.h"
#include "curves.h"
#include "image.h"

using namespace turbo;
using csp::at;

using LineFn = void (*)(void* const* locals, int index);
constexpr uint32_t kOne = 0x8000;
constexpr bool kPlain = address::blurPlainDown;  // the simpler blur of 4.1

struct Picture {
    alignas(16) char raw[0x50]{};
    std::vector<uint8_t> bytes;
    int step, pitch;
    Picture(int width, int height, int s) : bytes(size_t(width) * height * s), step(s), pitch(width * s) {
        at<int>(raw, 0x8) = width, at<int>(raw, 0xc) = height, at<int>(raw, 0x14) = pitch, at<int>(raw, 0x28) = s;
        at<void*>(raw, 0x40) = bytes.data();
    }
    void* pixel(int x, int y) { return bytes.data() + long(y) * pitch + long(x) * step; }
};

struct Settings {
    int width, height, radius;
    csp::Rect area, inside;
    uint32_t keep;
    int outside, masked, perceptual, linearity;
};

struct Rig {
    Settings s;
    Picture original, half, result, mask, weights;
    alignas(16) char job[0xc0]{};
    explicit Rig(const Settings& set, std::mt19937& rng) : s(set), original(s.width, s.height, 8), half(original), result(original), mask(s.width, s.height, 1), weights(s.width, s.height, 2) {
        for (Picture* p : {&original, &half, &result}) {
            at<void*>(p->raw, 0x40) = p->bytes.data();
            auto* v = reinterpret_cast<uint16_t*>(p->bytes.data());
            const bool even = rng() % 4 == 0;
            for (size_t i = 0; i < p->bytes.size() / 2; ++i) v[i] = uint16_t(i % 4 < 3 ? (even ? 0x8123 : rng()) : rng() % 5 == 0 ? 0 : rng() % 5 == 0 ? 0xffff : rng() % 3 ? rng() % 0x8001 : 0x8000);
            const int hole = int(rng() % (s.width * s.height));  // a stretch without anything
            for (int i = hole; i < std::min(hole + int(rng() % (4 * s.width + 1)), s.width * s.height); ++i) v[4 * i + 3] = 0;
        }
        const bool solid = rng() % 3 == 0;
        for (auto& v : mask.bytes) v = uint8_t(solid || rng() % 3 == 0 ? 255 : rng() % 4 ? rng() : 0);
        for (auto& v : weights.bytes) v = 0xee;
        at<void*>(job, 0x8) = original.raw;
        if (kPlain) at<void*>(job, 0x18) = result.raw, at<void*>(job, 0x28) = half.raw, at<int>(job, 0x3c) = s.radius, at<uint32_t>(job, 0x40) = s.keep, at<int>(job, 0x7c) = !s.outside;
        else at<void*>(job, 0x48) = mask.raw, at<void*>(job, 0x58) = weights.raw;
        at<csp::Rect>(job, 0x74 - layout::copyCut) = s.area, at<csp::Rect>(job, 0x84 - layout::copyCut) = s.inside;
        at<int>(job, 0xa4 - layout::copyCut) = s.perceptual, at<int>(job, 0xa8 - layout::copyCut) = s.linearity;
        if (kPlain && !s.outside) at<int>(job, 0x6c) = at<int>(job, 0x70) = 1 << 20;  // a larger dab came before
    }
    Rig(const Rig&) = delete;

    // The two functions that CSP hands to its threads, with the variables they refer to.
    void csp(LineFn row, LineFn column) {
        if (kPlain) return plain(row, column);
        void *from = original.pixel(0, s.area.top), *to = half.pixel(0, s.area.top), *strength = mask.pixel(0, s.area.top), *weight = weights.pixel(0, s.area.top);
        int pitch = original.pitch / 2, step = 4, weightPitch = weights.pitch / 2, weightStep = 1, maskPitch = mask.pitch, maskStep = 1;
        int left = s.area.left, top = s.area.top, right = s.area.right, bottom = s.area.bottom, perceptual = s.perceptual, linearity = s.linearity;
        uint16_t radius = uint16_t(s.radius);
        uint64_t size = 2 * uint64_t(radius) + 1, full = size * 255 * 65535;
        void* across[] = {&from, &pitch, &to, &perceptual, &step, &left, &right, &linearity, &strength, &maskPitch, &weight, &weightPitch, &weightStep, &maskStep, &radius, &full, &size};
        void* locals = across;
        for (int y = 0; y < bottom - top; ++y) row(&locals, y);
        from = half.pixel(left, top), to = result.pixel(left, top), strength = mask.pixel(left, top), weight = weights.pixel(left, top);
        void* sharp = original.pixel(left, top);
        uint32_t keep = s.keep, give = kOne - keep;
        int outside = s.outside, masked = s.masked;
        csp::Rect inside = s.inside;
        void* down[] = {&from, &step, &weight, &weightStep, &strength, &maskStep, &sharp, &to, &top, &radius, &bottom, &pitch, &weightPitch, &left, &full, &masked, &maskPitch, &perceptual, &linearity, &keep, &inside, &keep, &give, &outside};
        locals = down;
        for (int x = 0; x < right - left; ++x) column(&locals, x);
    }
    // 4.1 hands over the values themselves.
    void plain(LineFn row, LineFn column) {
        const int pitch = original.pitch / 2, full = (2 * s.radius + 1) * 65535, height = s.area.bottom - s.area.top, width = s.area.right - s.area.left;
        const struct {
            void *from, *to;
            int pitch, perceptual, first, end, linearity, radius, left, right, full;
        } across{original.pixel(0, s.area.top), half.pixel(0, s.area.top), pitch, s.perceptual, 4 * s.area.left, 4 * s.area.right, s.linearity, s.radius, s.area.left, s.area.right, full};
        void* locals = const_cast<void*>(static_cast<const void*>(&across));
        for (int y = 0; y < height; ++y) row(&locals, y);
        const struct {
            void *from, *to;
            int radius, top, bottom, pitch, left, full, perceptual, linearity;
            uint32_t load;
            csp::Rect inside;
            uint32_t give, keep;
            int outside;
        } down{half.pixel(s.area.left, s.area.top), result.pixel(s.area.left, s.area.top), s.radius, s.area.top, s.area.bottom, pitch, s.area.left, full, s.perceptual, s.linearity, s.keep, s.inside, kOne - s.keep, s.keep,
               csp::function<int (*)(void*)>(address::blurPlainOutside)(job)};
        static_assert(offsetof(decltype(down), inside) == 0x34 && offsetof(decltype(down), outside) == 0x4c);
        locals = const_cast<void*>(static_cast<const void*>(&down));
        for (int x = 0; x < width; ++x) column(&locals, x);
    }
    void ours() {
        if (kPlain) return blurPlainAcross(job), blurPlainDown(job);
        void *a = original.raw, *b = half.raw, *c = result.raw;
        blurAcross(job, unsigned(s.radius), &a, &b, 1);
        blurDown(job, unsigned(s.radius), &b, &c, s.keep, s.outside, s.masked, 1);
    }
};

static Settings random(std::mt19937& rng) {
    const auto below = [&](int n) { return int(rng() % unsigned(n)); };
    Settings s{};
    s.width = 1 + below(150), s.height = 1 + below(90);
    s.area.left = below(s.width), s.area.top = below(s.height);
    s.area.right = s.area.left + 1 + below(s.width - s.area.left), s.area.bottom = s.area.top + 1 + below(s.height - s.area.top);
    if (rng() % 3 == 0) s.area = {0, 0, s.width, s.height};
    s.inside = {below(s.width) - 9, below(s.height) - 9, 0, 0};
    s.inside.right = s.inside.left + below(s.width + 12), s.inside.bottom = s.inside.top + below(s.height + 12);
    s.radius = rng() % 4 ? below(20) : below(200);
    s.keep = rng() % 3 ? rng() % 0x8001 : rng() % 3 ? 0 : kOne;
    s.outside = below(2), s.masked = below(2), s.perceptual = below(2), s.linearity = below(5);
    return s;
}

// CSP fills in its "no colour" through a stub that only the system's loader binds.
static void setPattern(void* to, const void* pattern, size_t size) {
    for (size_t i = 0; i < size; ++i) static_cast<char*>(to)[i] = static_cast<const char*>(pattern)[i % 16];
}
static void bindStub(char* image, uint64_t function) {
    const auto word = [&](uint64_t address) { return *reinterpret_cast<uint32_t*>(image + (address - kBase)); };
    for (uint64_t at = function; at < function + 0x700; at += 4) {
        if (word(at) >> 26 != 0x25) continue;
        const uint64_t stub = at + uint64_t(int64_t(int32_t(word(at) << 6)) >> 4);
        const uint32_t page = word(stub), load = word(stub + 4);
        if ((page & 0x9f00001f) != 0x90000010 || (load & 0xffc003ff) != 0xf9400210) continue;
        const int64_t pages = int64_t(int32_t(((page >> 5 & 0x7ffff) << 2 | (page >> 29 & 3)) << 11) >> 11);
        *reinterpret_cast<void**>(image + ((stub & ~0xfffull) + uint64_t(pages * 4096) + (load >> 10 & 0xfff) * 8 - kBase)) = reinterpret_cast<void*>(setPattern);
        return;
    }
    printf("blur               no stub found\n");
    exit(1);
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_blur <thin arm64 CSP binary>\n"), 2;
    if (!address::blurDown && !kPlain) return printf("blur               not redirected in this version\n"), 0;
    char* image = loadImage(argv[1]);
    std::mt19937 rng(20261227);
    Curves curves(rng);
    csp::g_image = image;
    *csp::function<void**>(address::mixCurves) = curves.raw;
    if (!kPlain) bindStub(image, address::blurColumn);
    const auto row = csp::function<LineFn>(address::blurRow), column = csp::function<LineFn>(address::blurColumn);
    constexpr int kRounds = 4000;
    for (int round = 0; round < kRounds; ++round) {
        const Settings s = random(rng);
        const unsigned seed = rng();
        std::mt19937 a(seed), b(seed);
        Rig theirs(s, a), ours(s, b);
        theirs.csp(row, column), ours.ours();
        const char* wrong = theirs.original.bytes != ours.original.bytes ? "picture" : theirs.half.bytes != ours.half.bytes ? "rows" : theirs.weights.bytes != ours.weights.bytes ? "weights" : theirs.result.bytes != ours.result.bytes ? "columns" : nullptr;
        if (wrong) return printf("blur               DIFFERS in round %d (%s; radius %d, keep %x, outside %d, masked %d, perceptual %d)\n", round, wrong, s.radius, s.keep, s.outside, s.masked, s.perceptual), 1;
    }
    printf("blur               identical over %d pictures\n", kRounds);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    printf("%-18s %-11s %10s %12s\n", "1500 px, blur", "mixing", "CSP 1 core", "ours, shared");
    for (const int perceptual : {0, 1}) {
        const Settings s{1500, 1500, 60, {0, 0, 1500, 1500}, {40, 40, 1460, 1460}, 0x3000, 0, 1, perceptual, 1};
        Rig theirs(s, rng), ours(s, rng);
        double best = 1e9, start = nowMs();
        theirs.csp(row, column);
        const double csp = nowMs() - start;
        for (int run = 0; run < 8; ++run) start = nowMs(), ours.ours(), best = std::min(best, nowMs() - start);
        printf("%-18s %-11s %7.1f ms %9.2f ms\n", "", perceptual ? "perceptual" : "plain", csp, best);
    }
    return 0;
}
