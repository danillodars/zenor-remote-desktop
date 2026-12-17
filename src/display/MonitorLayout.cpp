#include "display/MonitorLayout.h"

#include <algorithm>
#include <limits>

namespace zenor::display {

namespace {
bool touchesOrOverlaps(const Rect& a, const Rect& b) {
    // Compartilhar borda conta como tocar.
    const bool xOverlap = a.x <= b.x + b.width && b.x <= a.x + a.width;
    const bool yOverlap = a.y <= b.y + b.height && b.y <= a.y + a.height;
    return xOverlap && yOverlap;
}
} // namespace

NormalizedLayout MonitorLayout::normalize(const std::vector<Monitor>& all,
                                          const std::vector<std::uint32_t>& selectedIds) {
    NormalizedLayout out;
    if (all.empty())
        return out;

    std::vector<Monitor> chosen;
    if (selectedIds.empty()) {
        chosen = all;
    } else {
        for (const auto id : selectedIds) {
            const auto it =
                std::find_if(all.begin(), all.end(), [&](const Monitor& m) { return m.id == id; });
            if (it != all.end())
                chosen.push_back(*it);
        }
        if (chosen.empty())
            chosen = all;
    }

    std::int32_t minX = std::numeric_limits<std::int32_t>::max();
    std::int32_t minY = std::numeric_limits<std::int32_t>::max();
    std::int32_t maxX = std::numeric_limits<std::int32_t>::min();
    std::int32_t maxY = std::numeric_limits<std::int32_t>::min();
    for (const auto& m : chosen) {
        minX = std::min(minX, m.geometry.x);
        minY = std::min(minY, m.geometry.y);
        maxX = std::max(maxX, m.geometry.x + m.geometry.width);
        maxY = std::max(maxY, m.geometry.y + m.geometry.height);
    }

    out.monitors = std::move(chosen);
    for (auto& m : out.monitors) {
        m.geometry.x -= minX;
        m.geometry.y -= minY;
    }
    out.totalWidth = static_cast<std::uint32_t>(maxX - minX);
    out.totalHeight = static_cast<std::uint32_t>(maxY - minY);

    // Primário: o marcado como primário se estiver na seleção; senão o que
    // contém a origem; senão o primeiro.
    out.primaryIndex = 0;
    bool found = false;
    for (std::size_t i = 0; i < out.monitors.size() && !found; ++i) {
        if (out.monitors[i].primary) {
            out.primaryIndex = static_cast<std::uint32_t>(i);
            found = true;
        }
    }
    if (!found) {
        for (std::size_t i = 0; i < out.monitors.size(); ++i) {
            const auto& g = out.monitors[i].geometry;
            if (g.x == 0 && g.y == 0) {
                out.primaryIndex = static_cast<std::uint32_t>(i);
                break;
            }
        }
    }
    return out;
}

bool MonitorLayout::isContiguous(const std::vector<Monitor>& monitors) {
    if (monitors.size() <= 1)
        return true;
    // Busca em largura a partir do primeiro monitor.
    std::vector<bool> visited(monitors.size(), false);
    std::vector<std::size_t> queue{0};
    visited[0] = true;
    std::size_t reached = 1;
    while (!queue.empty()) {
        const auto current = queue.back();
        queue.pop_back();
        for (std::size_t i = 0; i < monitors.size(); ++i) {
            if (!visited[i] && touchesOrOverlaps(monitors[current].geometry, monitors[i].geometry)) {
                visited[i] = true;
                queue.push_back(i);
                ++reached;
            }
        }
    }
    return reached == monitors.size();
}

} // namespace zenor::display
