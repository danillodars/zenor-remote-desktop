#pragma once

#include <cstdint>
#include <vector>

namespace zenor::display {

struct Rect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;

    bool operator==(const Rect&) const = default;
};

struct Monitor {
    Rect geometry;      // em pixels físicos
    double scale = 1.0; // fator HiDPI do compositor
    bool primary = false;
    std::uint32_t id = 0; // índice estável na ordem do toolkit
};

// Camada pura de geometria multi-monitor (plano §4.3). O RDP exige que o
// conjunto enviado seja normalizado (bounding box começando em 0,0) e que o
// monitor primário contenha a origem.
struct NormalizedLayout {
    std::vector<Monitor> monitors;  // deslocados para origem 0,0
    std::uint32_t primaryIndex = 0; // índice dentro de 'monitors'
    std::uint32_t totalWidth = 0;
    std::uint32_t totalHeight = 0;
};

class MonitorLayout {
  public:
    // Seleciona (por id) e normaliza. Seleção vazia = todos. Ids inexistentes
    // são ignorados; se nada restar, usa todos.
    [[nodiscard]] static NormalizedLayout normalize(const std::vector<Monitor>& all,
                                                    const std::vector<std::uint32_t>& selectedIds);

    // Verifica contiguidade da seleção: todo monitor deve tocar outro da
    // seleção (requisito prático do RDP para multimon utilizável).
    [[nodiscard]] static bool isContiguous(const std::vector<Monitor>& monitors);
};

} // namespace zenor::display
