#include "WindowModeController.h"

#include "DesktopEnvironment.h"
#include "platform/X11Integration.h"

#include <QEvent>
#include <QTimer>
#include <QVariant>

#include <algorithm>

namespace {

using zenor::display::WindowMode;
using zenor::display::WindowVisibility;

WindowVisibility toVisibility(QWindow::Visibility v) {
    switch (v) {
    case QWindow::Windowed:
    case QWindow::AutomaticVisibility:
        return WindowVisibility::Windowed;
    case QWindow::Minimized:
        return WindowVisibility::Minimized;
    case QWindow::Maximized:
        return WindowVisibility::Maximized;
    case QWindow::FullScreen:
        return WindowVisibility::FullScreen;
    case QWindow::Hidden:
        break;
    }
    return WindowVisibility::Hidden;
}

// Pede ao sistema para tirar a companheira da barra de tarefas quando ela
// aparece de fato (o pedido não vale para uma janela ainda não mapeada).
const char* const kSkipPending = "zenorSkipTaskbarPending";

} // namespace

WindowModeController::WindowModeController(QObject* parent) : QObject(parent) {}

void WindowModeController::setWindow(QWindow* window) {
    if (window_ == window)
        return;
    disconnect(visibilityConnection_);
    disconnect(activeConnection_);
    window_ = window;
    tracker_ = {};
    if (window_ != nullptr) {
        visibilityConnection_ = connect(window_, &QWindow::visibilityChanged, this,
                                        [this](QWindow::Visibility v) { onVisibility(v); });
        // Wayland: a janela ativada de novo depois de minimize() traz as
        // companheiras (o sistema não informa a restauração).
        activeConnection_ = connect(window_, &QWindow::activeChanged, this, [this] {
            if (window_ != nullptr && window_->isActive() && companionsHidden_ && !tracker_.minimized()) {
                showCompanions();
                emit minimizedChanged();
                emit restored();
            }
        });
        onVisibility(window_->visibility());
    }
    emit windowChanged();
    emit modeChanged();
    emit minimizedChanged();
}

WindowModeController::Mode WindowModeController::mode() const {
    switch (tracker_.mode()) {
    case WindowMode::Maximized:
        return Maximized;
    case WindowMode::FullScreen:
        return FullScreen;
    case WindowMode::Windowed:
        break;
    }
    return Windowed;
}

void WindowModeController::onVisibility(QWindow::Visibility visibility) {
    const Mode before = mode();
    const bool wasMinimized = tracker_.minimized();
    const auto again = tracker_.onVisibility(toVisibility(visibility));
    if (tracker_.minimized() != wasMinimized) {
        if (tracker_.minimized()) {
            hideCompanions();
        } else {
            showCompanions();
        }
        emit minimizedChanged();
        if (!tracker_.minimized())
            emit restored();
    }
    if (mode() != before)
        emit modeChanged();
    // O sistema devolveu a janela num estado diferente do modo: pedir o
    // modo de novo, fora deste sinal (plano B, PRD seção 11).
    if (again) {
        const WindowMode target = *again;
        QTimer::singleShot(0, this, [this, target] { apply(target); });
    }
}

void WindowModeController::apply(WindowMode mode) {
    if (window_ == nullptr)
        return;
    switch (mode) {
    case WindowMode::FullScreen:
        window_->showFullScreen();
        return;
    case WindowMode::Maximized:
        window_->showMaximized();
        return;
    case WindowMode::Windowed:
        break;
    }
    window_->showNormal();
}

void WindowModeController::minimize() {
    if (window_ == nullptr)
        return;
    // showMinimized() trocaria a tela inteira por "minimizada" (JAN-01).
    hideCompanions();
    window_->setWindowStates((window_->windowStates() & ~Qt::WindowActive) | Qt::WindowMinimized);
    emit minimizedChanged();
    // Gerenciador de janelas que recusou minimizar: a janela continua ativa
    // e as companheiras voltam.
    QTimer::singleShot(1000, this, [this] {
        if (window_ != nullptr && window_->isActive() && companionsHidden_ && !tracker_.minimized()) {
            showCompanions();
            emit minimizedChanged();
        }
    });
}

void WindowModeController::toggleFullscreen() {
    apply(tracker_.toggleTarget());
}

void WindowModeController::addCompanion(QWindow* window) {
    if (window == nullptr)
        return;
    companions_.erase(std::remove(companions_.begin(), companions_.end(), nullptr), companions_.end());
    if (std::find(companions_.begin(), companions_.end(), window) != companions_.end())
        return;
    companions_.emplace_back(window);
    window->installEventFilter(this);
    window->setProperty(kSkipPending, true);
    if (window->isExposed())
        zenor::platform::x11SkipTaskbar(desktop::x11Display(), window->winId());
    if (minimized())
        window->hide();
}

void WindowModeController::removeCompanion(QWindow* window) {
    if (window != nullptr)
        window->removeEventFilter(this);
    const auto gone = [window](const QPointer<QWindow>& w) { return w == nullptr || w == window; };
    companions_.erase(std::remove_if(companions_.begin(), companions_.end(), gone), companions_.end());
}

void WindowModeController::hideCompanions() {
    companionsHidden_ = true;
    for (const auto& companion : companions_)
        if (companion != nullptr)
            companion->hide();
}

void WindowModeController::showCompanions() {
    const bool wasHidden = companionsHidden_;
    companionsHidden_ = false;
    if (!wasHidden)
        return;
    for (const auto& companion : companions_) {
        if (companion == nullptr)
            continue;
        companion->setProperty(kSkipPending, true);
        companion->showFullScreen();
    }
}

bool WindowModeController::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Expose) {
        auto* companion = qobject_cast<QWindow*>(watched);
        if (companion != nullptr && companion->isExposed() && companion->property(kSkipPending).toBool()) {
            companion->setProperty(kSkipPending, false);
            zenor::platform::x11SkipTaskbar(desktop::x11Display(), companion->winId());
            // A companheira que aparece fica com o foco: devolvê-lo à
            // janela da sessão.
            if (window_ != nullptr && !minimized())
                window_->requestActivate();
        }
    }
    return QObject::eventFilter(watched, event);
}
