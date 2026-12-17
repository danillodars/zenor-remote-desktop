#pragma once

#include <cstdint>
#include <vector>

namespace zenor::input {

// Flags de evento de ponteiro do RDP (MS-RDPBCGR 2.2.8.1.1.3.1.1.3).
constexpr std::uint16_t kPtrFlagsHWheel = 0x0400;
constexpr std::uint16_t kPtrFlagsWheel = 0x0200;
constexpr std::uint16_t kPtrFlagsWheelNegative = 0x0100;
constexpr std::uint16_t kWheelRotationMask = 0x01FF;

enum class WheelAxis : std::uint8_t { Vertical, Horizontal };

// Codifica um giro de roda no campo de 9 bits em complemento de dois do RDP.
// 'delta' em unidades de 1/120 de "clique" (as mesmas do Qt e do Windows),
// na convenção do RDP: positivo = para cima (vertical) / para a direita
// (horizontal). Giros grandes viram vários eventos de no máximo um clique,
// como um mouse comum enviaria; deltas pequenos de touchpad seguem como são.
[[nodiscard]] std::vector<std::uint16_t> encodeWheel(int delta, WheelAxis axis);

// Valor de rotação que o servidor lê de um campo de flags (para testes).
[[nodiscard]] int decodeWheelRotation(std::uint16_t flags);

} // namespace zenor::input
