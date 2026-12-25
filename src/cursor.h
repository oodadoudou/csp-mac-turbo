#pragma once
#include <cstring>

#include "csp_layout.h"

namespace turbo::csp {
// A private copy of one of CSP's tiled surface iterators, so that another thread can walk over other tiles of the part
// that the original has locked. The original has to stay locked while copies exist.
class Cursor {
public:
    // Tiles that CSP keeps compressed go through a cache inside the iterator; those stay with the original.
    static bool copyable(void* it) { return !it || at<int>(it, 0xbc) == 0; }

    static bool usable(void* it) { return it && at<void*>(it, 0x8) && at<int>(it, 0x14); }

    explicit Cursor(void* original) : used_(original != nullptr) {
        if (!used_) return;
        memcpy(raw_, original, kSize);
        at<int>(raw_, 0x14) = 0;  // the lock belongs to the original
        at<void*>(raw_, 0x120) = at<void*>(raw_, 0x128) = at<void*>(raw_, 0x130) = nullptr;
        if (!at<void*>(raw_, 0x8)) at<Rect>(raw_, 0x28) = {};  // without a surface CSP never sets the locked part
        at<int64_t>(raw_, 0x40) = -1;  // position
        at<int>(raw_, 0x48) = -1;      // tile
        at<void*>(raw_, 0x50) = at<void*>(raw_, 0x58) = at<void*>(raw_, 0x60) = at<void*>(raw_, 0x68) = nullptr;
        at<Rect>(raw_, 0x70) = {};
        at<void*>(raw_, 0x100) = nullptr;
        at<void*>(raw_, 0x108) = at<void*>(raw_, 0x110) = at<void*>(raw_, 0x118) = nullptr;
    }
    ~Cursor() {
        if (!used_) return;
        function<void (*)(void*, int, int)>(address::iteratorSeek)(raw_, -1, -1);  // gives the current tile back
        function<void (*)(void*)>(address::iteratorEnd)(raw_);
    }
    Cursor(const Cursor&) = delete;
    Cursor& operator=(const Cursor&) = delete;

    void* get() { return used_ ? raw_ : nullptr; }
    static Rect tileSize(void* it) { return {0, 0, at<int>(it, 0xa8), at<int>(it, 0xac)}; }

private:
    static constexpr int kSize = 0x138;
    bool used_;
    alignas(16) char raw_[kSize];
};
}  // namespace turbo::csp
