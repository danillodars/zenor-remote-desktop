#pragma once

#include "display/MonitorLayout.h"

#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// O que o ambiente gráfico local oferece (X11 ou Wayland) e informações do
// computador usadas na conexão: layout de teclado, monitores, portas seriais.
namespace desktop {

[[nodiscard]] bool isX11();
[[nodiscard]] bool isWayland();
[[nodiscard]] void* x11Display(); // Display* do Xlib; nullptr fora do X11

// Caps/Num/Scroll Lock em bits do RDP. Vazio quando o ambiente não informa
// (Wayland): a sessão usa o estado da próxima tecla.
[[nodiscard]] std::optional<std::uint16_t> lockStates();
// Bits de lock a partir dos modificadores nativos de um evento de tecla
// (máscaras do XKB: Lock = 0x02, Mod2/Num Lock = 0x10).
[[nodiscard]] std::uint16_t lockStatesFromNativeModifiers(quint32 nativeModifiers);

// KLID do Windows para o layout de teclado ativo (X11, GNOME, KDE,
// /etc/default/keyboard e, por fim, o idioma). 0 = desconhecido.
[[nodiscard]] std::uint32_t keyboardLayoutId();

// Monitores locais em pixels físicos, na ordem do Qt (índices de /l).
[[nodiscard]] std::vector<zenor::display::Monitor> localMonitors();

// Portas seriais acessíveis (COMn -> /dev/tty...).
[[nodiscard]] std::vector<std::pair<std::string, std::string>> serialPorts();

} // namespace desktop
