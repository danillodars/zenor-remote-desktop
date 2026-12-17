#include "ztest.h"

#include "input/KeyboardMapper.h"

using zenor::input::KeyboardMapper;
using zenor::input::RdpScancode;

namespace {
RdpScancode must(std::uint32_t evdev) {
    const auto r = KeyboardMapper::fromEvdev(evdev);
    ZCHECK(r.has_value());
    return r.value_or(RdpScancode{});
}
} // namespace

ZTEST(bloco_principal_identidade) {
    ZCHECK((must(1) == RdpScancode{0x01, false}));  // Esc
    ZCHECK((must(30) == RdpScancode{0x1E, false})); // A
    ZCHECK((must(28) == RdpScancode{0x1C, false})); // Enter
    ZCHECK((must(42) == RdpScancode{0x2A, false})); // Shift esquerdo
    ZCHECK((must(29) == RdpScancode{0x1D, false})); // Ctrl esquerdo
    ZCHECK((must(56) == RdpScancode{0x38, false})); // Alt esquerdo
    ZCHECK((must(57) == RdpScancode{0x39, false})); // Espaço
    ZCHECK((must(87) == RdpScancode{0x57, false})); // F11
    ZCHECK((must(88) == RdpScancode{0x58, false})); // F12
}

ZTEST(abnt2) {
    ZCHECK((must(89) == RdpScancode{0x73, false}));  // "/" e "?" (ABNT C1)
    ZCHECK((must(121) == RdpScancode{0x7E, false})); // ponto extra do numpad (ABNT C2)
    ZCHECK((must(86) == RdpScancode{0x56, false}));  // tecla ISO extra ("\\" e "|")
}

ZTEST(teclas_estendidas) {
    ZCHECK((must(125) == RdpScancode{0x5B, true})); // Super esquerdo
    ZCHECK((must(103) == RdpScancode{0x48, true})); // seta cima
    ZCHECK((must(111) == RdpScancode{0x53, true})); // Delete
    ZCHECK((must(96) == RdpScancode{0x1C, true}));  // Enter do numpad
    ZCHECK((must(98) == RdpScancode{0x35, true}));  // "/" do numpad
    ZCHECK((must(100) == RdpScancode{0x38, true})); // Alt Gr
    ZCHECK((must(99) == RdpScancode{0x37, true}));  // Print Screen
}

ZTEST(keycode_xkb_descontado) {
    // Toolkits X11/Wayland entregam evdev+8: KEY_A=30 chega como 38.
    const auto r = KeyboardMapper::fromXkbKeycode(38);
    ZCHECK(r.has_value());
    ZCHECK((r.value_or(RdpScancode{}) == RdpScancode{0x1E, false}));
    ZCHECK(!KeyboardMapper::fromXkbKeycode(5).has_value());
}

ZTEST(tecla_desconhecida_sem_mapeamento) {
    ZCHECK(!KeyboardMapper::fromEvdev(0).has_value());
    ZCHECK(!KeyboardMapper::fromEvdev(600).has_value());
}

ZTEST_MAIN()
