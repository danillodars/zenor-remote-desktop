#include "display/DisplayGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace zenor::display {

std::vector<Size> resolutionPresets(Size largest) {
    static constexpr std::array<Size, 22> kSizes = {{
        {640, 480},   {800, 600},   {1024, 768},  {1280, 720},  {1280, 768},  {1280, 800},
        {1280, 1024}, {1360, 768},  {1366, 768},  {1440, 900},  {1600, 900},  {1600, 1200},
        {1680, 1050}, {1920, 1080}, {1920, 1200}, {2048, 1152}, {2560, 1080}, {2560, 1440},
        {2560, 1600}, {3440, 1440}, {3840, 2160}, {5120, 2880},
    }};
    std::vector<Size> out;
    for (const auto& s : kSizes)
        if (s.width <= largest.width && s.height <= largest.height)
            out.push_back(s);
    if (out.empty())
        out.push_back(kSizes.front());
    return out;
}

Size clampDisplayControlSize(std::int64_t width, std::int64_t height) {
    auto w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(width, 200, 8192));
    const auto h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(height, 200, 8192));
    w &= ~1U; // largura par
    return {w, h};
}

std::uint32_t desktopScaleFactorFor(double devicePixelRatio) {
    if (!(devicePixelRatio > 0.0))
        return 100;
    const auto percent = static_cast<std::int64_t>(std::lround(devicePixelRatio * 100.0));
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(percent, 100, 500));
}

std::uint32_t deviceScaleFactorFor(std::uint32_t desktopScaleFactor) {
    if (desktopScaleFactor >= 180)
        return 180;
    if (desktopScaleFactor >= 140)
        return 140;
    return 100;
}

} // namespace zenor::display
