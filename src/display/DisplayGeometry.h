#pragma once

#include <cstdint>
#include <vector>

namespace zenor::display {

struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    bool operator==(const Size&) const = default;
};

// Resoluções do controle deslizante "Configuração da tela" do MSTSC que
// cabem no maior monitor local (em pixels físicos), da menor para a maior.
// O último passo do controle é "Tela Inteira" (fora desta lista).
[[nodiscard]] std::vector<Size> resolutionPresets(Size largestMonitor);

// Tamanho aceito pelo canal de controle de exibição (MS-RDPEDISP): largura
// par, ambos entre 200 e 8192.
[[nodiscard]] Size clampDisplayControlSize(std::int64_t width, std::int64_t height);

// Fator de escala da área de trabalho (100..500) para a razão de pixels do
// monitor local (1.0, 1.25, 2.0...).
[[nodiscard]] std::uint32_t desktopScaleFactorFor(double devicePixelRatio);
// Fator de escala do dispositivo correspondente (100, 140 ou 180).
[[nodiscard]] std::uint32_t deviceScaleFactorFor(std::uint32_t desktopScaleFactor);

} // namespace zenor::display
