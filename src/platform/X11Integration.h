#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace zenor::platform {

// Integração X11. Compilada apenas quando libX11 está disponível
// (ZENOR_HAVE_X11); em Wayland as funções retornam vazio/false e a UI
// comunica a limitação em vez de fingir sucesso.
//
// Segurança do grab: o servidor X libera grabs automaticamente quando o
// cliente encerra ou trava, então um crash do Zenor nunca deixa o teclado
// do usuário preso. A liberação em perda de foco é feita pela camada de UI.
class X11KeyboardGrab {
  public:
    X11KeyboardGrab() = default;
    ~X11KeyboardGrab();

    X11KeyboardGrab(const X11KeyboardGrab&) = delete;
    X11KeyboardGrab& operator=(const X11KeyboardGrab&) = delete;

    // display: Display* do Xlib; window: XID da janela com foco. Falha quando
    // outro cliente segura o teclado (por exemplo o gerenciador de janelas
    // durante o Alt+Tab); a UI tenta de novo em seguida.
    bool grab(void* display, std::uint64_t window);
    void ungrab();
    [[nodiscard]] bool active() const { return active_; }

  private:
    void* display_ = nullptr;
    bool active_ = false;
};

// Define _NET_WM_FULLSCREEN_MONITORS para a janela abranger vários monitores
// em tela cheia (índices Xinerama do topo, base, esquerda e direita).
bool x11SetFullscreenMonitors(void* display, std::uint64_t window, std::uint32_t top, std::uint32_t bottom,
                              std::uint32_t left, std::uint32_t right);

// Tira a janela da barra de tarefas e do seletor de janelas
// (_NET_WM_STATE_SKIP_TASKBAR e _SKIP_PAGER): as janelas dos monitores
// extras de uma sessão (PRD janela e tela inteira, JAN-11). Vale enquanto a
// janela está mapeada; pedir de novo a cada vez que ela é mostrada.
bool x11SkipTaskbar(void* display, std::uint64_t window);

// Estado de Caps/Num/Scroll Lock nos bits do RDP (0x04 Caps, 0x02 Num,
// 0x01 Scroll). Vazio sem X11.
[[nodiscard]] std::optional<std::uint16_t> x11LockStates(void* display);

// Conteúdo bruto da propriedade _XKB_RULES_NAMES (campos separados por NUL)
// e o grupo XKB ativo, para descobrir o layout de teclado em uso.
[[nodiscard]] std::optional<std::string> x11XkbRulesNames(void* display, unsigned& activeGroup);

} // namespace zenor::platform
