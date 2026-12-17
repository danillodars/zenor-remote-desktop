#pragma once

#include "SessionViewModel.h"
#include "platform/X11Integration.h"

#include <QCursor>
#include <QImage>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

// Superfície da sessão remota: pinta os quadros do FreeRDP (só as regiões
// alteradas) e converte a entrada do Qt em eventos RDP.
//
// Exibição (PRD TEL-02/TEL-03): com 'fitToWindow' a imagem é escalada para
// caber no item, mantendo a proporção; sem ele, cada pixel remoto ocupa um
// pixel físico e o QML põe o item numa área com barras de rolagem.
//
// Teclado (PRD TEC-01..TEC-08): o teclado compartilhado da sessão traduz os
// atalhos do MSTSC; a captura dos atalhos do sistema (grab do X11) segue o
// modo "Aplicar combinações de teclas do Windows"; perder o foco solta
// todas as teclas e botões no remoto e sincroniza os locks ao voltar.
class SessionItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(SessionViewModel* session READ session WRITE setSession NOTIFY sessionChanged)
    // Região do desktop remoto mostrada por este item (vazio = tudo); usada
    // com uma janela por monitor.
    Q_PROPERTY(QRect viewport READ viewport WRITE setViewport NOTIFY viewportChanged)
    Q_PROPERTY(bool fitToWindow READ fitToWindow WRITE setFitToWindow NOTIFY fitToWindowChanged)
    // Este item pede ao servidor a resolução do seu tamanho (resolução dinâmica).
    Q_PROPERTY(
        bool drivesResolution READ drivesResolution WRITE setDrivesResolution NOTIFY drivesResolutionChanged)
    // Tamanho em pixels lógicos para exibir a região 1:1 (pixels físicos).
    Q_PROPERTY(qreal contentWidth READ contentWidth NOTIFY contentSizeChanged)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY contentSizeChanged)
    Q_PROPERTY(bool inputCaptured READ inputCaptured NOTIFY inputCapturedChanged)
    // Atalhos do sistema (Alt+Tab, Super...) indo para o remoto agora.
    Q_PROPERTY(bool systemCaptureActive READ systemCaptureActive NOTIFY systemCaptureChanged)
    // false no Wayland: o compositor não permite o grab.
    Q_PROPERTY(bool systemCaptureSupported READ systemCaptureSupported CONSTANT)

  public:
    explicit SessionItem(QQuickItem* parent = nullptr);
    ~SessionItem() override;

    [[nodiscard]] SessionViewModel* session() const { return session_; }
    void setSession(SessionViewModel* session);
    [[nodiscard]] QRect viewport() const { return viewport_; }
    void setViewport(const QRect& viewport);
    [[nodiscard]] bool fitToWindow() const { return fitToWindow_; }
    void setFitToWindow(bool fit);
    [[nodiscard]] bool drivesResolution() const { return drivesResolution_; }
    void setDrivesResolution(bool drives);
    [[nodiscard]] qreal contentWidth() const;
    [[nodiscard]] qreal contentHeight() const;
    [[nodiscard]] bool inputCaptured() const { return inputCaptured_; }
    [[nodiscard]] bool systemCaptureActive() const { return grab_.active(); }
    [[nodiscard]] bool systemCaptureSupported() const;

    Q_INVOKABLE void captureInput();
    Q_INVOKABLE void releaseInput();
    // Liga/desliga na hora a captura dos atalhos do sistema (botão da barra).
    Q_INVOKABLE void toggleSystemCapture();

    void paint(QPainter* painter) override;

  signals:
    void sessionChanged();
    void viewportChanged();
    void fitToWindowChanged();
    void drivesResolutionChanged();
    void contentSizeChanged();
    void inputCapturedChanged();
    void systemCaptureChanged();
    void connectionBarRequested();    // Ctrl+Alt+Home
    void fullscreenToggleRequested(); // Ctrl+Alt+Break

  protected:
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

  private:
    struct RemotePoint {
        std::uint16_t x = 0;
        std::uint16_t y = 0;
        bool valid = false;
    };
    [[nodiscard]] QRect sourceRect() const;  // viewport efetivo
    [[nodiscard]] QRectF targetRect() const; // onde a imagem é desenhada no item
    // clamp: limita às bordas (arrasto com botão pressionado sai da imagem).
    [[nodiscard]] RemotePoint mapToRemote(const QPointF& pos, bool clamp) const;
    void handleKey(QKeyEvent* event, bool down);
    void onFrameUpdated();
    void applyCursor();
    void releaseButtons();
    void syncLocks(std::optional<std::uint16_t> states);
    // Reavalia o grab conforme o modo de captura, o foco e a tela cheia.
    void updateSystemCapture();
    void scheduleResize();
    [[nodiscard]] double devicePixelRatio() const;

    QPointer<SessionViewModel> session_;
    RemotePoint lastRemote_; // última posição enviada (soltura de botões)
    QRect viewport_;
    bool fitToWindow_ = true;
    bool drivesResolution_ = false;
    bool inputCaptured_ = true;
    bool manualOverride_ = false; // o usuário alternou a captura pela barra
    bool manualCapture_ = false;
    bool lockSyncPending_ = false; // Wayland: sincronizar na próxima tecla
    Qt::MouseButtons pressedButtons_;
    zenor::platform::X11KeyboardGrab grab_;
    QTimer grabRetry_;
    QTimer resizeDebounce_;
    QImage cursorShape_;
    QPoint cursorHotspot_;
    enum class CursorMode { Default, Hidden, Shape } cursorMode_ = CursorMode::Default;
    QMetaObject::Connection visibilityConnection_;
};
