#pragma once
#include <array>
#include <cstdint>
#include <optional>

struct mach_header_64;

namespace turbo {
using Rgb8 = std::array<uint8_t, 3>;

// CSP's drawing colours. Main thread only.
class CspColour {
public:
    struct State {
        int index;  // 0 main, 1 sub, -1 transparent
        Rgb8 main, sub;
        bool operator==(const State&) const = default;
    };

    static std::optional<CspColour> in(const mach_header_64* image);
    std::optional<State> read() const;
    bool write(Rgb8 colour) const;  // the colour in use; false while CSP does not accept one

private:
    struct Value {
        uint32_t r, g, b;  // full scale is 1
    };
    char* const* state_;
    void (*read_)(void* slot, Value* out);
    void (*write_)(const Value* colour, int transparent);
    int (*mayChange_)(int* out);
    int (*dialogIsOpen_)();
};
}  // namespace turbo
