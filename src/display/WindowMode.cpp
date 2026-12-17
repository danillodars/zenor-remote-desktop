#include "display/WindowMode.h"

namespace zenor::display {

WindowVisibility visibilityFor(WindowMode mode) {
    switch (mode) {
    case WindowMode::Maximized:
        return WindowVisibility::Maximized;
    case WindowMode::FullScreen:
        return WindowVisibility::FullScreen;
    case WindowMode::Windowed:
        break;
    }
    return WindowVisibility::Windowed;
}

std::optional<WindowMode> WindowModeTracker::onVisibility(WindowVisibility visibility) {
    switch (visibility) {
    case WindowVisibility::Hidden:
        return std::nullopt; // antes de mostrar ou ao fechar: nada muda
    case WindowVisibility::Minimized:
        minimized_ = true; // JAN-06: o modo fica
        return std::nullopt;
    case WindowVisibility::Windowed:
    case WindowVisibility::Maximized:
    case WindowVisibility::FullScreen:
        break;
    }
    if (minimized_) {
        minimized_ = false;
        // Voltou num estado diferente do modo: o sistema esqueceu o estado
        // da janela minimizada. Pedir o modo de novo, sem mudá-lo.
        if (visibility != visibilityFor(mode_))
            return mode_;
        return std::nullopt;
    }
    switch (visibility) {
    case WindowVisibility::FullScreen:
        mode_ = WindowMode::FullScreen;
        break;
    case WindowVisibility::Maximized:
        mode_ = lastWindowed_ = WindowMode::Maximized;
        break;
    default:
        mode_ = lastWindowed_ = WindowMode::Windowed;
        break;
    }
    return std::nullopt;
}

WindowMode WindowModeTracker::toggleTarget() const {
    return mode_ == WindowMode::FullScreen ? lastWindowed_ : WindowMode::FullScreen;
}

} // namespace zenor::display
