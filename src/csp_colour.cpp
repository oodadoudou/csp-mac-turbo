#include "csp_colour.h"

#include "csp_layout.h"
#include "hooks.h"

namespace turbo {
namespace {

constexpr long kIndex = 0x8, kFirstSlot = 0x10, kSlotSize = layout::colourSlot;

template <class F>
bool find(const mach_header_64* image, const char* name, F& target) {
    target = reinterpret_cast<F>(used(image, name));
    return target != nullptr;
}

}  // namespace

std::optional<CspColour> CspColour::in(const mach_header_64* image) {
    CspColour c;
    const bool ok = find(image, "colourState", c.state_) && find(image, "colourRead", c.read_) && find(image, "colourWrite", c.write_) &&
                    find(image, "colourMayChange", c.mayChange_) && find(image, "dialogIsOpen", c.dialogIsOpen_);
    return ok ? std::optional(c) : std::nullopt;
}

std::optional<CspColour::State> CspColour::read() const {
    char* state = *state_;
    if (!state) return std::nullopt;  // CSP is still starting
    const auto slot = [&](int i) {
        Value v{};
        read_(state + kFirstSlot + i * kSlotSize, &v);
        return Rgb8{uint8_t(v.r >> 24), uint8_t(v.g >> 24), uint8_t(v.b >> 24)};
    };
    return State{csp::at<int>(state, kIndex), slot(0), slot(1)};
}

bool CspColour::write(Rgb8 c) const {
    int allowed = 0;
    if (!*state_ || !mayChange_(&allowed) || !allowed || dialogIsOpen_()) return false;
    const Value v{c[0] * 0x01010101u, c[1] * 0x01010101u, c[2] * 0x01010101u};
    write_(&v, 0);
    return true;
}

}  // namespace turbo
