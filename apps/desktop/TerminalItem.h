#pragma once

#include "TerminalSession.h"

#include <QElapsedTimer>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRegularExpression>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>

// O terminal na tela (PRD SSH, 7.2): desenha, recebe teclado, métodos de
// entrada e mouse, e cuida de seleção, rolagem, busca e endereços clicáveis.
// Só as linhas que mudaram são redesenhadas, no máximo 60 vezes por segundo;
// parado, o terminal não gasta processador (NFR-19).
class TerminalItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(TerminalSession* session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool darkTheme READ darkTheme WRITE setDarkTheme NOTIFY darkThemeChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor NOTIFY appearanceChanged)
    Q_PROPERTY(int fontSize READ fontSize NOTIFY appearanceChanged)
    Q_PROPERTY(int columns READ columns NOTIFY gridChanged)
    Q_PROPERTY(int rows READ rows NOTIFY gridChanged)
    // Rolagem: 0 a 1, e o tamanho da parte visível (para a ScrollBar).
    Q_PROPERTY(double scrollPosition READ scrollPosition WRITE setScrollPosition NOTIFY scrollChanged)
    Q_PROPERTY(double scrollSize READ scrollSize NOTIFY scrollChanged)
    Q_PROPERTY(bool atBottom READ atBottom NOTIFY scrollChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)
    // none | searching | found | missing | invalid
    Q_PROPERTY(QString searchState READ searchState NOTIFY searchStateChanged)
    Q_PROPERTY(QString accessibleText READ accessibleText NOTIFY accessibleTextChanged)

  public:
    explicit TerminalItem(QQuickItem* parent = nullptr);
    ~TerminalItem() override;

    void paint(QPainter* painter) override;

    [[nodiscard]] TerminalSession* session() const { return session_; }
    void setSession(TerminalSession* session);
    [[nodiscard]] bool darkTheme() const { return dark_; }
    void setDarkTheme(bool dark);
    [[nodiscard]] QColor backgroundColor() const { return QColor(scheme().background); }
    [[nodiscard]] QColor foregroundColor() const { return QColor(scheme().foreground); }
    [[nodiscard]] int fontSize() const;
    [[nodiscard]] int columns() const { return cols_; }
    [[nodiscard]] int rows() const { return rows_; }
    [[nodiscard]] double scrollPosition() const;
    void setScrollPosition(double position);
    [[nodiscard]] double scrollSize() const;
    [[nodiscard]] bool atBottom() const { return !topLine_.has_value(); }
    [[nodiscard]] bool hasSelection() const;
    [[nodiscard]] QString hoveredLink() const {
        return link_ ? QString::fromStdString(link_->target) : QString();
    }
    [[nodiscard]] QString searchState() const { return searchState_; }
    [[nodiscard]] QString accessibleText() const { return accessible_; }

    Q_INVOKABLE void copy();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE QString selectedText() const;
    Q_INVOKABLE void zoom(int steps);        // 0 = tamanho original
    Q_INVOKABLE void scrollLines(int lines); // positivo = para baixo
    Q_INVOKABLE void scrollPages(int pages);
    Q_INVOKABLE void scrollToBottom();
    // Comando anterior ou seguinte (TER-17).
    Q_INVOKABLE void jumpToCommand(bool next);
    // Busca (TER-07). 'fresh': o texto mudou, recomeça do fim.
    Q_INVOKABLE void search(const QString& text, bool caseSensitive, bool regex, bool backwards, bool fresh);
    Q_INVOKABLE void endSearch();

  signals:
    void sessionChanged();
    void darkThemeChanged();
    void appearanceChanged();
    void gridChanged();
    void scrollChanged();
    void selectionChanged();
    void hoveredLinkChanged();
    void searchStateChanged();
    void accessibleTextChanged();
    void contextMenuRequested(qreal x, qreal y);
    void pathActivated(const QString& path);
    void painted(); // um quadro foi desenhado (medição de desempenho)

  protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void componentComplete() override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    [[nodiscard]] QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;

  private:
    using Position = zenor::terminal::Position;

    [[nodiscard]] const ColorScheme& scheme() const;
    void updateFont();
    void updateGrid();
    void scheduleFrame();
    void fetchFrame(bool everything = false);
    void setTopLine(std::optional<std::int64_t> line);
    [[nodiscard]] std::int64_t bottomTop() const {
        return frame_.totalLines + frame_.oldestLine - frame_.rows;
    }
    [[nodiscard]] QRectF rowRect(int row) const;
    void paintRow(QPainter& p, int row);
    void paintCells(QPainter& p, int row, int from, int to, const zenor::terminal::Style& style,
                    bool selected, bool cursor);
    bool paintBox(QPainter& p, const QRectF& cell, char32_t c, const QColor& color) const;
    void paintCursor(QPainter& p);
    [[nodiscard]] Position positionAt(const QPointF& point, bool nearest) const;
    [[nodiscard]] std::uint8_t modifiersOf(Qt::KeyboardModifiers m) const;
    void extendSelection(const QPointF& point);
    void finishSelection();
    bool sendMouse(const QPointF& point, int button, bool pressed, Qt::KeyboardModifiers modifiers);
    void sendKey(zenor::terminal::Key key, std::uint8_t modifiers, int number = 0);
    void typed(); // digitar volta ao fim e limpa a seleção
    void updateLink(const QPointF& point, Qt::KeyboardModifiers modifiers);
    void openLink();
    void updateBlink();
    void searchStep();
    void setSearchState(const QString& state);
    void updateAccessible();

    QPointer<TerminalSession> session_;
    bool dark_ = false;
    int zoom_ = 0;

    QFont font_;
    qreal cellWidth_ = 8;
    qreal cellHeight_ = 16;
    qreal ascent_ = 12;
    int cols_ = 0;
    int rows_ = 0;

    zenor::terminal::Frame frame_;
    std::vector<zenor::terminal::CommandMark> marks_; // as visíveis (TER-17)
    std::optional<std::int64_t> topLine_;             // rolado: a linha do alto; vazio = no fim
    QTimer frameTimer_;
    QElapsedTimer lastFrame_;
    QTimer blinkTimer_;
    bool cursorOn_ = true;

    std::optional<zenor::terminal::Selection> selection_;
    bool selecting_ = false;
    QPointF lastMouse_;
    QTimer autoScroll_;
    QElapsedTimer lastClick_;
    QPointF lastClickPoint_;
    int clicks_ = 0;
    int mouseButton_ = 0; // botão entregue ao programa remoto
    double wheelRest_ = 0;

    QString preedit_;

    std::optional<zenor::terminal::TextLink> link_;
    std::vector<Position> linkCells_;
    QPointF hoverPoint_;

    QRegularExpression searchPattern_;
    QString searchText_;
    QString searchState_ = QStringLiteral("none");
    bool searchBackwards_ = true;
    std::int64_t searchLine_ = 0;
    std::int64_t searchRemaining_ = 0;
    std::optional<Position> searchFrom_;
    QTimer searchTimer_;

    QString accessible_;
    QTimer accessibleTimer_;
};
