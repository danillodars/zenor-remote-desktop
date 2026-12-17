#pragma once

#include <optional>

namespace zenor::display {

// Visibilidade que o sistema informa para a janela (espelha
// QWindow::Visibility, sem depender do Qt).
enum class WindowVisibility { Hidden, Windowed, Minimized, Maximized, FullScreen };

// O modo que o usuário escolheu para a janela da sessão (PRD janela e tela
// inteira, seção 5). Minimizada não é um modo: é um estado passageiro.
enum class WindowMode { Windowed, Maximized, FullScreen };

// Regra do modo da janela da sessão (JAN-01 a JAN-06): minimizar não muda o
// modo; restaurar volta a ele; a tela inteira alterna com o último modo em
// janela (normal ou maximizada).
class WindowModeTracker {
  public:
    // Nova visibilidade informada pelo sistema. Devolve o modo a pedir de
    // novo quando a janela sai de minimizada num estado diferente do modo:
    // gerenciadores de janelas que esquecem a tela inteira ou a
    // maximização de uma janela minimizada (plano B do PRD, seção 11).
    std::optional<WindowMode> onVisibility(WindowVisibility visibility);

    [[nodiscard]] WindowMode mode() const { return mode_; }
    // O último modo em janela: Windowed ou Maximized (JAN-04).
    [[nodiscard]] WindowMode lastWindowed() const { return lastWindowed_; }
    [[nodiscard]] bool minimized() const { return minimized_; }
    // Para onde Ctrl+Alt+Break e o botão de tela inteira levam (JAN-04).
    [[nodiscard]] WindowMode toggleTarget() const;

  private:
    WindowMode mode_ = WindowMode::Windowed;
    WindowMode lastWindowed_ = WindowMode::Windowed;
    bool minimized_ = false;
};

// A visibilidade que corresponde a um modo.
[[nodiscard]] WindowVisibility visibilityFor(WindowMode mode);

} // namespace zenor::display
