#pragma once

#include "display/WindowMode.h"

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <vector>

// Modo da janela da sessão como no Windows (PRD janela e tela inteira,
// JAN-01 a JAN-16): minimizar não muda o modo; restaurar volta à tela
// inteira ou à janela maximizada; maximizar fica em janela; a tela inteira
// alterna com o último modo em janela.
//
// O modo é guardado aqui, não deduzido da visibilidade (que vira
// "minimizada" e esqueceria a tela inteira). As janelas dos monitores
// extras (companheiras) somem e voltam junto com a janela da sessão e ficam
// fora da barra de tarefas (JAN-10, JAN-11).
class WindowModeController : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QWindow* window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(Mode mode READ mode NOTIFY modeChanged)
    Q_PROPERTY(bool fullscreen READ fullscreen NOTIFY modeChanged)
    Q_PROPERTY(bool maximized READ maximized NOTIFY modeChanged)
    Q_PROPERTY(bool minimized READ minimized NOTIFY minimizedChanged)

  public:
    enum Mode { Windowed, Maximized, FullScreen };
    Q_ENUM(Mode)

    explicit WindowModeController(QObject* parent = nullptr);

    [[nodiscard]] QWindow* window() const { return window_; }
    void setWindow(QWindow* window);
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] bool fullscreen() const { return mode() == FullScreen; }
    [[nodiscard]] bool maximized() const { return mode() == Maximized; }
    [[nodiscard]] bool minimized() const { return tracker_.minimized() || companionsHidden_; }

    // Minimiza mantendo a tela inteira ou a maximização (JAN-01, JAN-03).
    Q_INVOKABLE void minimize();
    // Ctrl+Alt+Break e o botão da barra: tela inteira <-> último modo em
    // janela (JAN-04).
    Q_INVOKABLE void toggleFullscreen();
    // Janela de um monitor extra, em tela inteira (TEL-11).
    Q_INVOKABLE void addCompanion(QWindow* window);
    Q_INVOKABLE void removeCompanion(QWindow* window);

  signals:
    void windowChanged();
    void modeChanged();
    void minimizedChanged();
    // A janela voltou de minimizada (JAN-14: devolver o foco à sessão).
    void restored();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void onVisibility(QWindow::Visibility visibility);
    void apply(zenor::display::WindowMode mode);
    void hideCompanions();
    void showCompanions();

    QPointer<QWindow> window_;
    zenor::display::WindowModeTracker tracker_;
    std::vector<QPointer<QWindow>> companions_;
    // Companheiras escondidas por minimize(): no Wayland o sistema não
    // informa a minimização, e elas voltam quando a janela é ativada.
    bool companionsHidden_ = false;
    QMetaObject::Connection visibilityConnection_;
    QMetaObject::Connection activeConnection_;
};
