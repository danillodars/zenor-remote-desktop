#include "input/PointerEncoding.h"

#include <algorithm>

namespace zenor::input {

std::vector<std::uint16_t> encodeWheel(int delta, WheelAxis axis) {
    constexpr int kNotch = 120;
    std::vector<std::uint16_t> out;
    const std::uint16_t base = axis == WheelAxis::Vertical ? kPtrFlagsWheel : kPtrFlagsHWheel;
    // Limita giros absurdos (evento corrompido) a 40 cliques.
    int remaining = std::clamp(delta, -40 * kNotch, 40 * kNotch);
    while (remaining != 0) {
        const int chunk = std::clamp(remaining, -kNotch, kNotch);
        remaining -= chunk;
        // Complemento de dois em 9 bits: o bit 0x100 é o próprio sinal
        // (PTR_FLAGS_WHEEL_NEGATIVE), então -120 vira 0x188.
        out.push_back(
            static_cast<std::uint16_t>(base | (static_cast<std::uint16_t>(chunk) & kWheelRotationMask)));
    }
    return out;
}

int decodeWheelRotation(std::uint16_t flags) {
    int value = flags & kWheelRotationMask;
    if ((flags & kPtrFlagsWheelNegative) != 0)
        value -= 0x200;
    return value;
}

} // namespace zenor::input
