#pragma once

#include <cstdint>
#include <optional>

namespace zenor::input {

// Scancode RDP (conjunto 1 do PC/AT) + flag de tecla estendida (prefixo E0).
struct RdpScancode {
    std::uint16_t code = 0;
    bool extended = false;

    bool operator==(const RdpScancode&) const = default;
};

// Converte keycodes evdev do Linux em scancodes RDP.
//
// Contexto: no X11 e no Wayland (xkb), o keycode nativo entregue pelo toolkit
// é "evdev + 8". Para o bloco principal do teclado, os keycodes evdev já são
// idênticos aos scancodes do conjunto 1; teclas de navegação, keypad e as
// específicas ABNT2/JIS exigem tabela própria.
//
// Esta tabela é independente de layout: o layout (ABNT2, US, …) é aplicado
// pelo Windows remoto. Por isso Alt Gr, cedilha e acentos funcionam desde que
// o layout do servidor corresponda ao físico — a conversão por caractere
// (fallback Unicode) fica em outra camada.
class KeyboardMapper {
  public:
    // keycode evdev (ex.: KEY_A = 30). Retorna nulo para teclas sem scancode
    // RDP correspondente (teclas multimídia exóticas etc.).
    [[nodiscard]] static std::optional<RdpScancode> fromEvdev(std::uint32_t evdevCode);

    // Conveniência para toolkits X11/Wayland que entregam keycode xkb (evdev+8).
    [[nodiscard]] static std::optional<RdpScancode> fromXkbKeycode(std::uint32_t xkbKeycode) {
        return xkbKeycode >= 8 ? fromEvdev(xkbKeycode - 8) : std::nullopt;
    }
};

} // namespace zenor::input
