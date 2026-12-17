#include "SessionItem.h"

#include "DesktopEnvironment.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QQuickWindow>
#include <QScreen>

#include <algorithm>
#include <cmath>

using zenor::rdp::MouseButton;

namespace {
bool toRdpButton(Qt::MouseButton button, MouseButton& out) {
    switch (button) {
    case Qt::LeftButton:
        out = MouseButton::Left;
        return true;
    case Qt::RightButton:
        out = MouseButton::Right;
        return true;
    case Qt::MiddleButton:
        out = MouseButton::Middle;
        return true;
    case Qt::BackButton:
        out = MouseButton::X1;
        return true;
    case Qt::ForwardButton:
        out = MouseButton::X2;
        return true;
    default:
        return false;
    }
}
} // namespace

SessionItem::SessionItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::AllButtons);
    setAcceptHoverEvents(true);
    setFlag(ItemAcceptsInputMethod, false); // teclas físicas: o layout é do Windows
    setFlag(ItemIsFocusScope, false);
    setOpaquePainting(true);
    setFillColor(Qt::black);
    grabRetry_.setSingleShot(true);
    connect(&grabRetry_, &QTimer::timeout, this, [this] { updateSystemCapture(); });
    resizeDebounce_.setSingleShot(true);
    resizeDebounce_.setInterval(300); // ao terminar de arrastar a borda (PRD TEL-04)
    connect(&resizeDebounce_, &QTimer::timeout, this, [this] {
        // Minimizada, o tamanho é passageiro (animação do sistema): o
        // Windows não muda de resolução (PRD janela e tela inteira, JAN-12).
        // Ao restaurar, a mudança de visibilidade confere de novo.
        if (window() != nullptr && window()->visibility() == QWindow::Minimized)
            return;
        if (session_ != nullptr && drivesResolution_)
            session_->requestResize(static_cast<int>(width()), static_cast<int>(height()),
                                    devicePixelRatio());
    });
}

SessionItem::~SessionItem() {
    grab_.ungrab();
}

void SessionItem::setSession(SessionViewModel* session) {
    if (session_ == session)
        return;
    if (session_ != nullptr)
        disconnect(session_, nullptr, this, nullptr);
    session_ = session;
    if (session_ != nullptr) {
        connect(session_, &SessionViewModel::frameUpdated, this, &SessionItem::onFrameUpdated);
        connect(session_, &SessionViewModel::desktopResized, this, [this] {
            emit contentSizeChanged();
            applyCursor();
            update();
        });
        connect(session_, &SessionViewModel::smartSizingChanged, this, [this] { update(); });
        connect(session_, &SessionViewModel::pointerShapeChanged, this,
                [this](const QImage& shape, const QPoint& hot) {
                    cursorShape_ = shape;
                    cursorHotspot_ = hot;
                    cursorMode_ = CursorMode::Shape;
                    applyCursor();
                });
        connect(session_, &SessionViewModel::pointerHidden, this, [this] {
            cursorMode_ = CursorMode::Hidden;
            applyCursor();
        });
        connect(session_, &SessionViewModel::pointerDefault, this, [this] {
            cursorMode_ = CursorMode::Default;
            applyCursor();
        });
        connect(session_, &SessionViewModel::stateChanged, this, [this] {
            if (session_ == nullptr)
                return;
            if (session_->state() == SessionViewModel::Connected && hasActiveFocus())
                syncLocks(desktop::lockStates());
            if (session_->state() != SessionViewModel::Connected)
                releaseButtons();
            updateSystemCapture();
        });
    }
    emit sessionChanged();
    emit contentSizeChanged();
}

void SessionItem::setViewport(const QRect& viewport) {
    if (viewport_ == viewport)
        return;
    viewport_ = viewport;
    emit viewportChanged();
    emit contentSizeChanged();
    update();
}

void SessionItem::setFitToWindow(bool fit) {
    if (fitToWindow_ == fit)
        return;
    fitToWindow_ = fit;
    emit fitToWindowChanged();
    applyCursor();
    update();
}

void SessionItem::setDrivesResolution(bool drives) {
    if (drivesResolution_ == drives)
        return;
    drivesResolution_ = drives;
    emit drivesResolutionChanged();
    scheduleResize();
}

double SessionItem::devicePixelRatio() const {
    return window() != nullptr ? window()->effectiveDevicePixelRatio() : qGuiApp->devicePixelRatio();
}

QRect SessionItem::sourceRect() const {
    if (session_ == nullptr)
        return {};
    const QRect desktop(0, 0, session_->desktopWidth(), session_->desktopHeight());
    if (viewport_.isValid() && !viewport_.isEmpty())
        return viewport_.intersected(desktop.isEmpty() ? viewport_ : desktop);
    return desktop;
}

qreal SessionItem::contentWidth() const {
    return sourceRect().width() / devicePixelRatio();
}
qreal SessionItem::contentHeight() const {
    return sourceRect().height() / devicePixelRatio();
}

QRectF SessionItem::targetRect() const {
    const QRect src = sourceRect();
    if (src.isEmpty())
        return {};
    if (!fitToWindow_)
        return {0, 0, src.width() / devicePixelRatio(), src.height() / devicePixelRatio()};
    const QSizeF scaled = QSizeF(src.size()).scaled(size(), Qt::KeepAspectRatio);
    return {(width() - scaled.width()) / 2.0, (height() - scaled.height()) / 2.0, scaled.width(),
            scaled.height()};
}

bool SessionItem::systemCaptureSupported() const {
    return desktop::isX11();
}

void SessionItem::captureInput() {
    if (!inputCaptured_) {
        inputCaptured_ = true;
        emit inputCapturedChanged();
    }
    forceActiveFocus();
    updateSystemCapture();
}

void SessionItem::releaseInput() {
    if (inputCaptured_) {
        inputCaptured_ = false;
        emit inputCapturedChanged();
    }
    manualOverride_ = false;
    releaseButtons();
    if (session_ != nullptr)
        session_->releaseKeyboard();
    updateSystemCapture();
}

void SessionItem::toggleSystemCapture() {
    manualOverride_ = true;
    manualCapture_ = !grab_.active();
    if (manualCapture_)
        captureInput();
    updateSystemCapture();
}

void SessionItem::updateSystemCapture() {
    using zenor::core::KeyboardHook;
    bool want = false;
    if (session_ != nullptr && inputCaptured_ && hasActiveFocus() && window() != nullptr &&
        session_->state() == SessionViewModel::Connected) {
        if (manualOverride_) {
            want = manualCapture_;
        } else {
            switch (static_cast<KeyboardHook>(session_->keyboardHook())) {
            case KeyboardHook::Local:
                want = false;
                break;
            case KeyboardHook::Remote:
                want = true;
                break;
            case KeyboardHook::FullscreenOnly:
                want = window()->visibility() == QWindow::FullScreen;
                break;
            }
        }
    }
    const bool wasActive = grab_.active();
    if (want && !wasActive) {
        if (void* dpy = desktop::x11Display()) {
            // O gerenciador de janelas pode estar segurando o teclado (por
            // exemplo, ainda no Alt+Tab que trouxe a janela): tentar de novo.
            if (!grab_.grab(dpy, window()->winId()))
                grabRetry_.start(150);
        }
    } else if (!want && wasActive) {
        grab_.ungrab();
    }
    if (grab_.active() != wasActive)
        emit systemCaptureChanged();
}

void SessionItem::syncLocks(std::optional<std::uint16_t> states) {
    if (session_ == nullptr || session_->state() != SessionViewModel::Connected)
        return;
    if (states) {
        session_->session().sendFocusIn(*states);
        lockSyncPending_ = false;
    } else {
        lockSyncPending_ = true; // Wayland: usa o estado da próxima tecla
    }
}

void SessionItem::onFrameUpdated() {
    if (session_ == nullptr)
        return;
    const QRegion dirty = session_->takeDirtyRegion();
    const QRect src = sourceRect();
    const QRectF target = targetRect();
    if (src.isEmpty() || target.isEmpty())
        return;
    const qreal sx = target.width() / src.width();
    const qreal sy = target.height() / src.height();
    for (const QRect& r : dirty) {
        const QRect part = r.intersected(src);
        if (part.isEmpty())
            continue;
        const QRectF mapped(target.x() + (part.x() - src.x()) * sx, target.y() + (part.y() - src.y()) * sy,
                            part.width() * sx, part.height() * sy);
        update(mapped.toAlignedRect().adjusted(-1, -1, 1, 1));
    }
}

void SessionItem::paint(QPainter* painter) {
    if (session_ == nullptr)
        return;
    const QMutexLocker lock(&session_->imageMutex());
    const QImage& image = session_->image();
    if (image.isNull())
        return;
    const QRect src = sourceRect().intersected(image.rect());
    const QRectF target = targetRect();
    if (src.isEmpty() || target.isEmpty())
        return;
    const bool scaled = std::abs(target.width() * devicePixelRatio() - src.width()) > 0.5 ||
                        std::abs(target.height() * devicePixelRatio() - src.height()) > 0.5;
    painter->setRenderHint(QPainter::SmoothPixmapTransform, scaled);
    painter->drawImage(target, image, src);
}

SessionItem::RemotePoint SessionItem::mapToRemote(const QPointF& pos, bool clamp) const {
    RemotePoint result;
    const QRect src = sourceRect();
    const QRectF target = targetRect();
    if (src.isEmpty() || target.isEmpty())
        return result;
    qreal fx = (pos.x() - target.x()) / target.width();
    qreal fy = (pos.y() - target.y()) / target.height();
    if (!clamp && (fx < 0.0 || fx >= 1.0 || fy < 0.0 || fy >= 1.0))
        return result;
    fx = std::clamp<qreal>(fx, 0.0, 0.999999);
    fy = std::clamp<qreal>(fy, 0.0, 0.999999);
    result.x = static_cast<std::uint16_t>(src.x() + static_cast<int>(fx * src.width()));
    result.y = static_cast<std::uint16_t>(src.y() + static_cast<int>(fy * src.height()));
    result.valid = true;
    return result;
}

void SessionItem::handleKey(QKeyEvent* event, bool down) {
    if (session_ == nullptr || !inputCaptured_ || session_->state() != SessionViewModel::Connected) {
        event->ignore();
        return;
    }
    if (lockSyncPending_ && down)
        syncLocks(desktop::lockStatesFromNativeModifiers(event->nativeModifiers()));

    const quint32 native = event->nativeScanCode(); // keycode XKB = evdev + 8
    zenor::input::TranslationResult result;
    if (native >= 8)
        result = session_->processKey({native - 8, down, event->isAutoRepeat()});
    else
        result.mapped = false;

    if (result.action == zenor::input::LocalAction::ShowConnectionBar) {
        releaseInput();
        emit connectionBarRequested();
    } else if (result.action == zenor::input::LocalAction::ToggleFullscreen) {
        emit fullscreenToggleRequested();
    }

    // Tecla sem scancode (algumas teclas compostas): envia o texto em
    // Unicode, pressionar+soltar no evento de pressionar.
    if (!result.mapped && down && !event->text().isEmpty() && !event->isAutoRepeat()) {
        for (const QChar ch : event->text()) {
            session_->session().sendUnicode(ch.unicode(), true);
            session_->session().sendUnicode(ch.unicode(), false);
        }
    }
    event->accept();
}

void SessionItem::keyPressEvent(QKeyEvent* event) {
    handleKey(event, true);
}
void SessionItem::keyReleaseEvent(QKeyEvent* event) {
    handleKey(event, false);
}

void SessionItem::releaseButtons() {
    if (session_ == nullptr || pressedButtons_ == Qt::NoButton) {
        pressedButtons_ = Qt::NoButton;
        return;
    }
    const auto point = lastRemote_;
    for (const auto b :
         {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton, Qt::BackButton, Qt::ForwardButton}) {
        MouseButton rb = MouseButton::Left;
        if (pressedButtons_.testFlag(b) && toRdpButton(b, rb))
            session_->session().sendMouseButton(rb, false, point.x, point.y);
    }
    pressedButtons_ = Qt::NoButton;
}

void SessionItem::mousePressEvent(QMouseEvent* event) {
    captureInput();
    MouseButton button = MouseButton::Left;
    const auto point = mapToRemote(event->position(), false);
    if (session_ == nullptr || !point.valid || !toRdpButton(event->button(), button) ||
        session_->state() != SessionViewModel::Connected) {
        event->accept();
        return;
    }
    pressedButtons_ |= event->button();
    lastRemote_ = point;
    session_->session().sendMouseButton(button, true, point.x, point.y);
    event->accept();
}

void SessionItem::mouseReleaseEvent(QMouseEvent* event) {
    MouseButton button = MouseButton::Left;
    // Solto fora da imagem: vale a borda mais próxima (PRD MOU-03).
    const auto point = mapToRemote(event->position(), true);
    if (session_ != nullptr && pressedButtons_.testFlag(event->button()) &&
        toRdpButton(event->button(), button)) {
        lastRemote_ = point;
        session_->session().sendMouseButton(button, false, point.x, point.y);
        pressedButtons_ &= ~event->button();
    }
    event->accept();
}

void SessionItem::mouseMoveEvent(QMouseEvent* event) {
    // Arrasto: o movimento continua sendo enviado fora da imagem (limitado).
    const auto point = mapToRemote(event->position(), pressedButtons_ != Qt::NoButton);
    if (session_ != nullptr && point.valid) {
        lastRemote_ = point;
        session_->session().sendMouseMove(point.x, point.y);
    }
    event->accept();
}

void SessionItem::mouseUngrabEvent() {
    releaseButtons();
}

void SessionItem::hoverMoveEvent(QHoverEvent* event) {
    if (pressedButtons_ != Qt::NoButton)
        return;
    const auto point = mapToRemote(event->position(), false);
    if (session_ != nullptr && point.valid && session_->state() == SessionViewModel::Connected) {
        lastRemote_ = point;
        session_->session().sendMouseMove(point.x, point.y);
    }
}

void SessionItem::wheelEvent(QWheelEvent* event) {
    if (session_ == nullptr || session_->state() != SessionViewModel::Connected) {
        event->ignore();
        return;
    }
    const auto point = mapToRemote(event->position(), false);
    if (!point.valid) {
        event->ignore();
        return;
    }
    // Unidades de 1/120 de clique, como no RDP. No Qt, x positivo é para a
    // esquerda; no RDP, positivo é para a direita.
    const QPoint delta = event->angleDelta();
    if (delta.y() != 0)
        session_->session().sendMouseWheel(delta.y(), false, point.x, point.y);
    if (delta.x() != 0)
        session_->session().sendMouseWheel(-delta.x(), true, point.x, point.y);
    event->accept();
}

void SessionItem::focusInEvent(QFocusEvent* event) {
    QQuickPaintedItem::focusInEvent(event);
    if (inputCaptured_)
        syncLocks(desktop::lockStates());
    updateSystemCapture();
}

void SessionItem::focusOutEvent(QFocusEvent* event) {
    // Nunca deixar tecla ou botão presos no servidor nem grab sem foco.
    releaseButtons();
    if (session_ != nullptr)
        session_->releaseKeyboard();
    grabRetry_.stop();
    if (grab_.active()) {
        grab_.ungrab();
        emit systemCaptureChanged();
    }
    QQuickPaintedItem::focusOutEvent(event);
}

void SessionItem::scheduleResize() {
    if (drivesResolution_)
        resizeDebounce_.start();
}

void SessionItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        scheduleResize();
        applyCursor();
    }
}

void SessionItem::applyCursor() {
    switch (cursorMode_) {
    case CursorMode::Default:
        unsetCursor();
        return;
    case CursorMode::Hidden:
        setCursor(QCursor(Qt::BlankCursor));
        return;
    case CursorMode::Shape:
        break;
    }
    if (cursorShape_.isNull()) {
        unsetCursor();
        return;
    }
    // O cursor acompanha a escala da imagem remota na tela.
    const QRect src = sourceRect();
    const QRectF target = targetRect();
    qreal logicalPerRemote = 1.0 / devicePixelRatio();
    if (!src.isEmpty() && !target.isEmpty())
        logicalPerRemote = target.width() / src.width();
    logicalPerRemote = std::clamp<qreal>(logicalPerRemote, 0.25, 4.0);
    QPixmap pixmap = QPixmap::fromImage(cursorShape_);
    pixmap.setDevicePixelRatio(1.0 / logicalPerRemote);
    setCursor(QCursor(pixmap, static_cast<int>(cursorHotspot_.x() * logicalPerRemote),
                      static_cast<int>(cursorHotspot_.y() * logicalPerRemote)));
}

void SessionItem::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickPaintedItem::itemChange(change, data);
    if (change == ItemSceneChange) {
        disconnect(visibilityConnection_);
        if (data.window != nullptr) {
            // Tela cheia liga/desliga a captura no modo "somente em tela
            // inteira"; trocar de monitor muda a escala.
            visibilityConnection_ = connect(data.window, &QWindow::visibilityChanged, this, [this](auto) {
                updateSystemCapture();
                scheduleResize();
            });
            connect(data.window, &QWindow::screenChanged, this, [this](QScreen*) {
                emit contentSizeChanged();
                scheduleResize();
                applyCursor();
            });
        }
    }
}
