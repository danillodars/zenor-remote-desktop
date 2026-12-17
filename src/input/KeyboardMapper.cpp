#include "input/KeyboardMapper.h"

namespace zenor::input {

std::optional<RdpScancode> KeyboardMapper::fromEvdev(std::uint32_t evdevCode) {
    // Bloco principal: keycodes evdev 1..88 coincidem com o conjunto 1
    // (KEY_ESC=1=0x01 ... KEY_F12=88=0x58), incluindo KEY_102ND=86=0x56
    // (tecla <> dos teclados ISO) usados por ABNT2 e layouts europeus.
    if (evdevCode >= 1 && evdevCode <= 88)
        return RdpScancode{static_cast<std::uint16_t>(evdevCode), false};

    switch (evdevCode) {
    // --- Teclas específicas ABNT2 / JIS ---
    case 89:
        return RdpScancode{0x73, false}; // KEY_RO: "/" e "?" do ABNT2 (ABNT_C1)
    case 121:
        return RdpScancode{0x7E, false}; // KEY_KPCOMMA: ponto extra do numpad ABNT2 (ABNT_C2)
    case 124:
        return RdpScancode{0x7D, false}; // KEY_YEN (JIS)
    case 93:
        return RdpScancode{0x70, false}; // KEY_KATAKANAHIRAGANA (JIS)
    case 92:
        return RdpScancode{0x79, false}; // KEY_HENKAN: 変換 (JIS)
    case 94:
        return RdpScancode{0x7B, false}; // KEY_MUHENKAN: 無変換 (JIS)
    case 122:
        return RdpScancode{0x72, false}; // KEY_HANGEUL (coreano)
    case 123:
        return RdpScancode{0x71, false}; // KEY_HANJA (coreano)

    // --- F13..F24 ---
    case 183:
        return RdpScancode{0x64, false};
    case 184:
        return RdpScancode{0x65, false};
    case 185:
        return RdpScancode{0x66, false};
    case 186:
        return RdpScancode{0x67, false};
    case 187:
        return RdpScancode{0x68, false};
    case 188:
        return RdpScancode{0x69, false};
    case 189:
        return RdpScancode{0x6A, false};
    case 190:
        return RdpScancode{0x6B, false};
    case 191:
        return RdpScancode{0x6C, false};
    case 192:
        return RdpScancode{0x6D, false};
    case 193:
        return RdpScancode{0x6E, false};
    case 194:
        return RdpScancode{0x76, false};

    // --- Keypad e controles com prefixo estendido ---
    case 96:
        return RdpScancode{0x1C, true}; // KEY_KPENTER
    case 97:
        return RdpScancode{0x1D, true}; // KEY_RIGHTCTRL
    case 98:
        return RdpScancode{0x35, true}; // KEY_KPSLASH
    case 99:
        return RdpScancode{0x37, true}; // KEY_SYSRQ (Print Screen)
    case 100:
        return RdpScancode{0x38, true}; // KEY_RIGHTALT (Alt Gr)
    // KEY_PAUSE (119) não tem scancode simples: o RDP usa a sequência E1 1D 45
    // (ver KeyboardTranslator). Mapeá-la para 0x45 enviava Num Lock.

    // --- Navegação ---
    case 102:
        return RdpScancode{0x47, true}; // KEY_HOME
    case 103:
        return RdpScancode{0x48, true}; // KEY_UP
    case 104:
        return RdpScancode{0x49, true}; // KEY_PAGEUP
    case 105:
        return RdpScancode{0x4B, true}; // KEY_LEFT
    case 106:
        return RdpScancode{0x4D, true}; // KEY_RIGHT
    case 107:
        return RdpScancode{0x4F, true}; // KEY_END
    case 108:
        return RdpScancode{0x50, true}; // KEY_DOWN
    case 109:
        return RdpScancode{0x51, true}; // KEY_PAGEDOWN
    case 110:
        return RdpScancode{0x52, true}; // KEY_INSERT
    case 111:
        return RdpScancode{0x53, true}; // KEY_DELETE

    // --- Teclas de sistema ---
    case 125:
        return RdpScancode{0x5B, true}; // KEY_LEFTMETA (Super/Win)
    case 126:
        return RdpScancode{0x5C, true}; // KEY_RIGHTMETA
    case 127:
        return RdpScancode{0x5D, true}; // KEY_COMPOSE (menu de contexto)
    case 117:
        return RdpScancode{0x59, false}; // KEY_KPEQUAL

    // --- Multimídia comuns (scancodes estendidos padrão MS) ---
    case 113:
        return RdpScancode{0x20, true}; // KEY_MUTE
    case 114:
        return RdpScancode{0x2E, true}; // KEY_VOLUMEDOWN
    case 115:
        return RdpScancode{0x30, true}; // KEY_VOLUMEUP
    case 163:
        return RdpScancode{0x19, true}; // KEY_NEXTSONG
    case 164:
        return RdpScancode{0x22, true}; // KEY_PLAYPAUSE
    case 165:
        return RdpScancode{0x10, true}; // KEY_PREVIOUSSONG
    case 166:
        return RdpScancode{0x24, true}; // KEY_STOPCD
    case 140:
        return RdpScancode{0x21, true}; // KEY_CALC
    case 155:
        return RdpScancode{0x6C, true}; // KEY_MAIL
    case 150:
        return RdpScancode{0x32, true}; // KEY_WWW
    case 158:
        return RdpScancode{0x6A, true}; // KEY_BACK (navegador)
    case 159:
        return RdpScancode{0x69, true}; // KEY_FORWARD (navegador)

    default:
        return std::nullopt;
    }
}

} // namespace zenor::input
