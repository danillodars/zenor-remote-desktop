#pragma once

#include <cstdint>
#include <vector>

namespace zenor::clipboard {

// Conversão entre DIB (CF_DIB/CF_DIBV5, conteúdo do clipboard do Windows,
// sem BITMAPFILEHEADER) e arquivo BMP completo (que toolkits de imagem leem
// e gravam diretamente).

// Prepara um BMP completo a partir de um DIB, calculando bfOffBits a partir
// do cabeçalho (BITMAPINFOHEADER/V4/V5, paleta e máscaras). Vazio se inválido.
[[nodiscard]] std::vector<std::uint8_t> dibToBmp(const std::vector<std::uint8_t>& dib);

// Remove o BITMAPFILEHEADER (14 bytes) de um BMP. Vazio se inválido.
[[nodiscard]] std::vector<std::uint8_t> bmpToDib(const std::vector<std::uint8_t>& bmp);

} // namespace zenor::clipboard
