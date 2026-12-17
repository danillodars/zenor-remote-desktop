#include "TerminalItem.h"

#include "terminal/TerminalText.h"

#include <QAccessible>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QStyleHints>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace zenor::terminal;

namespace {

constexpr int kFrameMs = 16;
constexpr int kBlinkMs = 530;
constexpr int kPadding = 4;

bool drawnAlone(const Cell& c) {
    return c.width != 1 || c.chars[1] != 0 || c.chars[0] > 0x7e;
}

QString cellText(const Cell& c) {
    QString text;
    for (const char32_t ch : c.chars) {
        if (ch == 0)
            break;
        text += QString::fromUcs4(&ch, 1);
    }
    return text;
}

} // namespace

TerminalItem::TerminalItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::AllButtons);
    setAcceptHoverEvents(true);
    setFlag(ItemAcceptsInputMethod, true);
    setFlag(ItemIsFocusScope, false);
    setActiveFocusOnTab(true);
    setOpaquePainting(true);
    setCursor(Qt::IBeamCursor);

    frameTimer_.setSingleShot(true);
    connect(&frameTimer_, &QTimer::timeout, this, [this] { fetchFrame(); });
    blinkTimer_.setInterval(kBlinkMs);
    connect(&blinkTimer_, &QTimer::timeout, this, [this] {
        cursorOn_ = !cursorOn_;
        const auto row = static_cast<int>(frame_.cursor.line - frame_.firstLine);
        update(rowRect(row).toAlignedRect());
    });
    autoScroll_.setInterval(40);
    connect(&autoScroll_, &QTimer::timeout, this, [this] {
        const int step = lastMouse_.y() < 0 ? -1 : lastMouse_.y() > height() ? 1 : 0;
        if (step == 0)
            return;
        scrollLines(step *
                    std::max(1, static_cast<int>(std::abs(lastMouse_.y() < 0 ? lastMouse_.y()
                                                                             : lastMouse_.y() - height()) /
                                                 cellHeight_)));
        extendSelection(lastMouse_);
    });
    searchTimer_.setSingleShot(true);
    connect(&searchTimer_, &QTimer::timeout, this, &TerminalItem::searchStep);
    accessibleTimer_.setSingleShot(true);
    accessibleTimer_.setInterval(500);
    connect(&accessibleTimer_, &QTimer::timeout, this, &TerminalItem::updateAccessible);
    lastFrame_.start();
}

TerminalItem::~TerminalItem() = default;

void TerminalItem::setSession(TerminalSession* session) {
    if (session_ == session)
        return;
    if (session_)
        disconnect(session_, nullptr, this, nullptr);
    session_ = session;
    topLine_.reset();
    selection_.reset();
    if (session_) {
        connect(session_, &TerminalSession::outputChanged, this, &TerminalItem::scheduleFrame);
        connect(session_, &TerminalSession::statusChanged, this, [this] { fetchFrame(true); });
        connect(session_->settings(), &TerminalSettings::changed, this, [this] {
            updateFont();
            updateGrid();
            emit appearanceChanged();
            fetchFrame(true);
        });
    }
    updateFont();
    updateGrid();
    emit sessionChanged();
    emit appearanceChanged();
    fetchFrame(true);
}

void TerminalItem::setDarkTheme(bool dark) {
    if (dark_ == dark)
        return;
    dark_ = dark;
    emit darkThemeChanged();
    emit appearanceChanged();
    update();
}

const ColorScheme& TerminalItem::scheme() const {
    QString id;
    if (session_) {
        id = QString::fromStdString(session_->profile().colorScheme);
        if (id.isEmpty())
            id = session_->settings()->colorScheme();
    }
    return TerminalSettings::scheme(id, dark_);
}

// --- Fonte e grade ------------------------------------------------------------------

int TerminalItem::fontSize() const {
    int size = 11;
    if (session_)
        size = session_->profile().fontSize > 0 ? session_->profile().fontSize
                                                : session_->settings()->fontSize();
    return std::clamp(size + zoom_, TerminalSettings::kMinFontSize, TerminalSettings::kMaxFontSize);
}

void TerminalItem::updateFont() {
    if (!session_)
        return;
    const auto& p = session_->profile();
    QFont f(p.fontFamily.empty() ? session_->settings()->fontFamily() : QString::fromStdString(p.fontFamily));
    f.setStyleHint(QFont::Monospace, QFont::PreferDefault);
    f.setFixedPitch(true);
    f.setPointSize(fontSize());
    f.setKerning(false);
    f.setHintingPreference(QFont::PreferVerticalHinting);
    // A célula tem um número inteiro de pixels da tela: as letras ficam
    // alinhadas, e as linhas dos quadros se encontram.
    const qreal dpr = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const QFontMetricsF m(f);
    const qreal advance = m.horizontalAdvance(QStringLiteral("MMMMMMMMMM")) / 10.0;
    cellWidth_ = std::max(1.0, std::round(advance * dpr)) / dpr;
    cellHeight_ = std::max(1.0, std::ceil((m.ascent() + m.descent()) * dpr)) / dpr;
    ascent_ = std::round(m.ascent() * dpr) / dpr;
    f.setLetterSpacing(QFont::AbsoluteSpacing, cellWidth_ - advance);
    font_ = f;
}

void TerminalItem::updateGrid() {
    if (!session_ || width() < 20 || height() < 10)
        return;
    const int cols = std::max(2, static_cast<int>((width() - 2 * kPadding) / cellWidth_));
    const int rows = std::max(1, static_cast<int>((height() - 2 * kPadding) / cellHeight_));
    if (cols == cols_ && rows == rows_ && session_->terminal().cols() == cols &&
        session_->terminal().rows() == rows)
        return;
    cols_ = cols;
    rows_ = rows;
    session_->resizeTerminal(cols, rows);
    emit gridChanged();
    fetchFrame(true);
}

void TerminalItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        updateGrid();
}

void TerminalItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || (change == ItemSceneChange && value.window != nullptr)) {
        updateFont();
        updateGrid();
        update();
    } else if (change == ItemVisibleHasChanged) {
        if (value.boolValue)
            fetchFrame(true);
        updateBlink();
    }
}

void TerminalItem::componentComplete() {
    QQuickPaintedItem::componentComplete();
    updateFont();
    updateGrid();
}

void TerminalItem::zoom(int steps) {
    zoom_ = steps == 0 ? 0 : std::clamp(zoom_ + steps, -30, 30);
    updateFont();
    updateGrid();
    emit appearanceChanged();
    fetchFrame(true);
}

// --- Quadro -------------------------------------------------------------------------------

void TerminalItem::scheduleFrame() {
    if (!isVisible() || frameTimer_.isActive())
        return;
    const qint64 since = lastFrame_.elapsed();
    if (since >= kFrameMs) // o eco de uma tecla sai na hora (NFR-17)
        fetchFrame();
    else
        frameTimer_.start(static_cast<int>(kFrameMs - since));
}

void TerminalItem::fetchFrame(bool everything) {
    if (!session_ || !isVisible())
        return;
    frameTimer_.stop();
    lastFrame_.restart();
    auto& t = session_->terminal();
    std::int64_t back = 0;
    if (topLine_) {
        const auto [first, last] = t.lineRange();
        const std::int64_t bottom = last - t.rows() + 1;
        if (*topLine_ >= bottom)
            topLine_.reset();
        else
            back = bottom - std::max(*topLine_, first);
    }
    Frame next = t.frame(back);
    if (selection_ && !selecting_ && selection_->anchor.line < next.oldestLine &&
        selection_->head.line < next.oldestLine) {
        selection_.reset();
        emit selectionChanged();
    }
    std::vector<CommandMark> marks;
    for (const auto& m : t.marks())
        if (m.line >= next.firstLine && m.line < next.firstLine + next.rows && m.finished && m.known)
            marks.push_back(m);
    const bool sameMarks = std::equal(
        marks.begin(), marks.end(), marks_.begin(), marks_.end(),
        [](const CommandMark& a, const CommandMark& b) { return a.line == b.line && a.status == b.status; });
    marks_ = std::move(marks);
    const bool sameShape =
        next.rows == frame_.rows && next.cols == frame_.cols && next.reverseScreen == frame_.reverseScreen;
    const bool scrolled = next.totalLines != frame_.totalLines || next.firstLine != frame_.firstLine ||
                          next.oldestLine != frame_.oldestLine;
    const auto cursorRow = [](const Frame& f) { return static_cast<int>(f.cursor.line - f.firstLine); };
    std::swap(frame_, next); // 'next' é o anterior
    if (everything || !sameShape || !sameMarks ||
        (scrolled && (selection_ || searchState_ != QLatin1String("none") || link_))) {
        update();
    } else {
        // Só as linhas que mudaram.
        const auto cols = static_cast<std::size_t>(frame_.cols);
        int from = -1;
        const auto same = [](const Cell& a, const Cell& b) {
            return a.chars == b.chars && a.width == b.width && a.style == b.style;
        };
        for (int row = 0; row <= frame_.rows; ++row) {
            bool changed = false;
            if (row < frame_.rows) {
                const auto begin = static_cast<std::size_t>(row) * cols;
                changed = row == cursorRow(frame_) || row == cursorRow(next) ||
                          !std::equal(frame_.cells.begin() + static_cast<std::ptrdiff_t>(begin),
                                      frame_.cells.begin() + static_cast<std::ptrdiff_t>(begin + cols),
                                      next.cells.begin() + static_cast<std::ptrdiff_t>(begin), same);
            }
            if (changed && from < 0)
                from = row;
            if (!changed && from >= 0) {
                update(rowRect(from).united(rowRect(row - 1)).toAlignedRect());
                from = -1;
            }
        }
    }
    if (!(frame_.cursor == next.cursor)) {
        cursorOn_ = true;
        if (blinkTimer_.isActive())
            blinkTimer_.start();
        updateInputMethod(Qt::ImCursorRectangle);
    }
    updateBlink();
    if (scrolled)
        emit scrollChanged();
    if (QAccessible::isActive() && !accessibleTimer_.isActive())
        accessibleTimer_.start();
}

void TerminalItem::updateBlink() {
    const bool wanted = isVisible() && hasActiveFocus() && session_ && session_->settings()->cursorBlink() &&
                        frame_.cursorBlink && frame_.cursorVisible && session_->active() &&
                        QGuiApplication::styleHints()->cursorFlashTime() > 0;
    if (wanted == blinkTimer_.isActive())
        return;
    cursorOn_ = true;
    if (wanted)
        blinkTimer_.start();
    else
        blinkTimer_.stop();
}

QRectF TerminalItem::rowRect(int row) const {
    return {0, kPadding + row * cellHeight_, width(), cellHeight_};
}

void TerminalItem::paint(QPainter* painter) {
    QPainter& p = *painter;
    const auto& s = scheme();
    const QRectF clip = p.clipBoundingRect().isEmpty() ? boundingRect() : p.clipBoundingRect();
    p.fillRect(clip, QColor(frame_.reverseScreen ? s.foreground : s.background));
    if (!session_ || frame_.rows == 0)
        return;
    p.setFont(font_);
    p.setRenderHint(QPainter::TextAntialiasing);
    const int first = std::max(0, static_cast<int>((clip.top() - kPadding) / cellHeight_));
    const int last = std::min(frame_.rows - 1, static_cast<int>((clip.bottom() - kPadding) / cellHeight_));
    for (int row = first; row <= last; ++row)
        paintRow(p, row);
    paintCursor(p);
    emit painted();
}

void TerminalItem::paintRow(QPainter& p, int row) {
    const auto cols = frame_.cols;
    const Cell* cells = frame_.cells.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(cols);
    const std::int64_t line = frame_.firstLine + row;

    // Colunas selecionadas desta linha.
    int selectedFrom = cols;
    int selectedTo = 0;
    if (selection_) {
        const auto [a, b] = session_->terminal().selectionBounds(*selection_);
        if (line >= a.line && line <= b.line) {
            if (selection_->mode == SelectionMode::Column) {
                selectedFrom = std::min(a.column, b.column);
                selectedTo = std::max(a.column, b.column);
            } else {
                selectedFrom = line == a.line ? a.column : 0;
                selectedTo = line == b.line ? b.column : cols;
            }
        }
    }
    int column = 0;
    while (column < cols) {
        const Style style = cells[column].style;
        const bool selected = column >= selectedFrom && column < selectedTo;
        int end = column + 1;
        while (end < cols && cells[end].style == style &&
               (end >= selectedFrom && end < selectedTo) == selected)
            ++end;
        paintCells(p, row, column, end, style, selected, false);
        column = end;
    }

    // Ocorrências da busca.
    if (searchState_ != QLatin1String("none") && !searchText_.isEmpty() && searchPattern_.isValid()) {
        QString text;
        std::vector<int> columnOf;
        for (int c = 0; c < cols; ++c) {
            if (cells[c].width == 0)
                continue;
            const QString t = cells[c].chars[0] == 0 ? QStringLiteral(" ") : cellText(cells[c]);
            for (int i = 0; i < t.size(); ++i)
                columnOf.push_back(c);
            text += t;
        }
        columnOf.push_back(cols);
        auto it = searchPattern_.globalMatch(text);
        QColor mark(scheme().ansi[3]);
        p.setPen(QPen(mark, 1));
        mark.setAlpha(90);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedLength() == 0)
                continue;
            const int from = columnOf[static_cast<std::size_t>(m.capturedStart())];
            const int to = columnOf[static_cast<std::size_t>(m.capturedEnd())];
            p.fillRect(QRectF(kPadding + from * cellWidth_, rowRect(row).top(), (to - from) * cellWidth_,
                              cellHeight_),
                       mark);
        }
    }

    // Comando terminado (TER-17): ponto = deu certo; barra inteira = falhou.
    for (const auto& m : marks_) {
        if (m.line != line)
            continue;
        const QRectF r = rowRect(row);
        if (m.status == 0)
            p.fillRect(QRectF(0.5, r.center().y() - 1.5, 3, 3), QColor(scheme().ansi[2]));
        else
            p.fillRect(QRectF(0, r.top() + 1, 3, r.height() - 2), QColor(scheme().ansi[1]));
    }

    // Endereço sob o mouse com Ctrl (TER-12).
    if (link_) {
        p.setPen(QPen(QColor(scheme().foreground), 1));
        for (const auto& pos : linkCells_)
            if (pos.line == line)
                p.drawLine(QPointF(kPadding + pos.column * cellWidth_, rowRect(row).bottom() - 1),
                           QPointF(kPadding + (pos.column + 1) * cellWidth_, rowRect(row).bottom() - 1));
    }
}

void TerminalItem::paintCells(QPainter& p, int row, int from, int to, const Style& style, bool selected,
                              bool cursor) {
    const auto& s = scheme();
    const bool screenReversed = frame_.reverseScreen;
    QRgb fg = s.resolve(style.foreground, screenReversed);
    QRgb bg = s.resolve(style.background, !screenReversed);
    // Negrito com uma das 8 primeiras cores: a versão clara, como no xterm.
    if ((style.flags & Style::Bold) != 0 && (style.foreground & kPaletteFlag) != 0 &&
        (style.foreground & 0xff) < 8)
        fg = s.ansi[(style.foreground & 0xff) + 8];
    if ((style.flags & Style::Reverse) != 0)
        std::swap(fg, bg);
    if (selected) {
        bg = s.selection;
        if ((style.flags & Style::Reverse) != 0)
            fg = s.foreground;
    }
    if (cursor) {
        fg = s.background;
        bg = s.cursor;
    }
    const Cell* cells =
        frame_.cells.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(frame_.cols);
    const QRectF area(kPadding + from * cellWidth_, rowRect(row).top(), (to - from) * cellWidth_,
                      cellHeight_);
    const QRgb plain = screenReversed ? s.foreground : s.background;
    if (bg != plain)
        p.fillRect(area, QColor(bg));
    if ((style.flags & Style::Conceal) != 0)
        return;

    const bool bold = (style.flags & Style::Bold) != 0;
    const bool italic = (style.flags & Style::Italic) != 0;
    QFont f = font_;
    if (bold || italic) {
        f.setBold(bold);
        f.setItalic(italic);
    }
    p.setFont(f);
    p.setPen(QColor(fg));
    const qreal baseline = area.top() + ascent_;
    int c = from;
    while (c < to) {
        if (cells[c].width == 0 || cells[c].chars[0] == 0 || cells[c].chars[0] == ' ') {
            ++c;
            continue;
        }
        const qreal x = kPadding + c * cellWidth_;
        if (drawnAlone(cells[c])) {
            const QRectF cell(x, area.top(), cellWidth_ * std::max<int>(1, cells[c].width), cellHeight_);
            if (!paintBox(p, cell, cells[c].chars[0], QColor(fg))) {
                p.save();
                p.setClipRect(cell.adjusted(-1, 0, 1, 0),
                              Qt::IntersectClip); // um emoji largo demais não invade
                p.drawText(QPointF(x, baseline), cellText(cells[c]));
                p.restore();
            }
            c += std::max<int>(1, cells[c].width);
            continue;
        }
        QString text;
        int end = c;
        for (; end < to && !drawnAlone(cells[end]); ++end)
            text += cells[end].chars[0] == 0 ? QLatin1Char(' ')
                                             : QChar(static_cast<char16_t>(cells[end].chars[0]));
        p.drawText(QPointF(x, baseline), text);
        c = end;
    }

    constexpr auto kLines = Style::Underline | Style::DoubleUnderline | Style::CurlyUnderline | Style::Strike;
    if ((style.flags & kLines) == 0)
        return;
    p.setPen(QPen(QColor(fg), 1));
    const qreal y = std::min(baseline + 2, area.bottom() - 1);
    if ((style.flags & (Style::Underline | Style::DoubleUnderline)) != 0)
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    if ((style.flags & Style::DoubleUnderline) != 0)
        p.drawLine(QPointF(area.left(), y - 2), QPointF(area.right(), y - 2));
    if ((style.flags & Style::CurlyUnderline) != 0) {
        QPainterPath wave(QPointF(area.left(), y));
        for (qreal x = area.left(); x < area.right(); x += 4) {
            wave.quadTo(QPointF(x + 1, y - 2), QPointF(x + 2, y - 1));
            wave.quadTo(QPointF(x + 3, y + 1), QPointF(x + 4, y));
        }
        p.drawPath(wave);
    }
    if ((style.flags & Style::Strike) != 0)
        p.drawLine(QPointF(area.left(), baseline - ascent_ * 0.3),
                   QPointF(area.right(), baseline - ascent_ * 0.3));
}

// Linhas de quadro e blocos desenhados aqui: com a fonte, sobram falhas
// entre uma célula e a outra (htop, mc, tmux).
bool TerminalItem::paintBox(QPainter& p, const QRectF& r, char32_t c, const QColor& color) const {
    if (c < 0x2500 || c > 0x259f)
        return false;
    if (c >= 0x2580) {
        const qreal w = r.width();
        const qreal h = r.height();
        const auto fill = [&](qreal x, qreal y, qreal fw, qreal fh) {
            p.fillRect(QRectF(r.left() + x * w, r.top() + y * h, fw * w, fh * h), color);
        };
        if (c == 0x2580)
            fill(0, 0, 1, 0.5);
        else if (c <= 0x2588)
            fill(0, 1 - (c - 0x2580) / 8.0, 1, (c - 0x2580) / 8.0);
        else if (c <= 0x258f)
            fill(0, 0, (0x2590 - c) / 8.0, 1);
        else if (c == 0x2590)
            fill(0.5, 0, 0.5, 1);
        else if (c <= 0x2593) {
            QColor shade = color;
            shade.setAlphaF(static_cast<float>(0.25 * (c - 0x2590)));
            p.fillRect(r, shade);
        } else if (c == 0x2594)
            fill(0, 0, 1, 0.125);
        else if (c == 0x2595)
            fill(0.875, 0, 0.125, 1);
        else {
            // Quadrantes: 1 = alto esquerdo, 2 = alto direito, 4 e 8 embaixo.
            static constexpr std::array<int, 10> kQuadrants = {4,         8,         1, 1 | 4 | 8, 1 | 8,
                                                               1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4,     2 | 4 | 8};
            const int q = kQuadrants[c - 0x2596];
            if ((q & 1) != 0)
                fill(0, 0, 0.5, 0.5);
            if ((q & 2) != 0)
                fill(0.5, 0, 0.5, 0.5);
            if ((q & 4) != 0)
                fill(0, 0.5, 0.5, 0.5);
            if ((q & 8) != 0)
                fill(0.5, 0.5, 0.5, 0.5);
        }
        return true;
    }
    // Traços a partir do centro: esquerda, direita, cima, baixo.
    struct Box {
        char32_t ch;
        int arms;
        bool heavy;
    };
    constexpr int L = 1;
    constexpr int R = 2;
    constexpr int U = 4;
    constexpr int D = 8;
    static constexpr std::array<Box, 28> kBoxes = {{{0x2500, L | R, false},
                                                    {0x2501, L | R, true},
                                                    {0x2502, U | D, false},
                                                    {0x2503, U | D, true},
                                                    {0x250c, R | D, false},
                                                    {0x250f, R | D, true},
                                                    {0x2510, L | D, false},
                                                    {0x2513, L | D, true},
                                                    {0x2514, R | U, false},
                                                    {0x2517, R | U, true},
                                                    {0x2518, L | U, false},
                                                    {0x251b, L | U, true},
                                                    {0x251c, R | U | D, false},
                                                    {0x2523, R | U | D, true},
                                                    {0x2524, L | U | D, false},
                                                    {0x252b, L | U | D, true},
                                                    {0x252c, L | R | D, false},
                                                    {0x2533, L | R | D, true},
                                                    {0x2534, L | R | U, false},
                                                    {0x253b, L | R | U, true},
                                                    {0x253c, L | R | U | D, false},
                                                    {0x254b, L | R | U | D, true},
                                                    {0x2574, L, false},
                                                    {0x2575, U, false},
                                                    {0x2576, R, false},
                                                    {0x2577, D, false},
                                                    {0x2578, L, true},
                                                    {0x257a, R, true}}};
    const auto it = std::find_if(kBoxes.begin(), kBoxes.end(), [c](const Box& b) { return b.ch == c; });
    if (it == kBoxes.end())
        return false;
    const qreal dpr = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const qreal thin = std::max(1.0, std::round(cellWidth_ * dpr / 9.0)) / dpr;
    const qreal t = it->heavy ? thin * 2 : thin;
    const qreal cx = r.left() + std::floor((r.width() - t) / 2 * dpr) / dpr;
    const qreal cy = r.top() + std::floor((r.height() - t) / 2 * dpr) / dpr;
    if ((it->arms & L) != 0)
        p.fillRect(QRectF(r.left(), cy, cx + t - r.left(), t), color);
    if ((it->arms & R) != 0)
        p.fillRect(QRectF(cx, cy, r.right() - cx, t), color);
    if ((it->arms & U) != 0)
        p.fillRect(QRectF(cx, r.top(), t, cy + t - r.top()), color);
    if ((it->arms & D) != 0)
        p.fillRect(QRectF(cx, cy, t, r.bottom() - cy), color);
    return true;
}

void TerminalItem::paintCursor(QPainter& p) {
    const auto row = static_cast<int>(frame_.cursor.line - frame_.firstLine);
    if (row < 0 || row >= frame_.rows)
        return;
    const int column = std::clamp(frame_.cursor.column, 0, frame_.cols - 1);
    const auto& cell = frame_.cells[static_cast<std::size_t>(row) * static_cast<std::size_t>(frame_.cols) +
                                    static_cast<std::size_t>(column)];
    const QRectF r(kPadding + column * cellWidth_, rowRect(row).top(),
                   cellWidth_ * std::max<int>(1, cell.width), cellHeight_);
    const auto& s = scheme();
    if (!preedit_.isEmpty()) { // texto ainda em composição (IME)
        const QFontMetricsF m(font_);
        const QRectF box(r.left(), r.top(), m.horizontalAdvance(preedit_) + 2, cellHeight_);
        p.fillRect(box, QColor(s.selection));
        p.setFont(font_);
        p.setPen(QColor(s.foreground));
        p.drawText(QPointF(r.left(), r.top() + ascent_), preedit_);
        p.drawLine(box.bottomLeft() - QPointF(0, 1), box.bottomRight() - QPointF(0, 1));
        return;
    }
    if (!frame_.cursorVisible || !session_->active())
        return;
    if (!hasActiveFocus()) {
        p.setPen(QPen(QColor(s.cursor), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
        return;
    }
    if (!cursorOn_)
        return;
    // O programa remoto pode trocar o formato; bloco é o padrão dele.
    const int shape = frame_.cursorShape == CursorShape::Block ? session_->settings()->cursorShape()
                                                               : static_cast<int>(frame_.cursorShape);
    if (shape == 1)
        p.fillRect(QRectF(r.left(), r.bottom() - 2, r.width(), 2), QColor(s.cursor));
    else if (shape == 2)
        p.fillRect(QRectF(r.left(), r.top(), 2, r.height()), QColor(s.cursor));
    else
        paintCells(p, row, column, std::min(frame_.cols, column + std::max<int>(1, cell.width)), cell.style,
                   false, true);
}

// --- Rolagem ---------------------------------------------------------------------------------

double TerminalItem::scrollSize() const {
    return frame_.totalLines <= 0
               ? 1.0
               : std::min(1.0, static_cast<double>(frame_.rows) / static_cast<double>(frame_.totalLines));
}

double TerminalItem::scrollPosition() const {
    return frame_.totalLines <= 0 ? 0.0
                                  : static_cast<double>(frame_.firstLine - frame_.oldestLine) /
                                        static_cast<double>(frame_.totalLines);
}

void TerminalItem::setScrollPosition(double position) {
    setTopLine(frame_.oldestLine +
               static_cast<std::int64_t>(std::llround(position * static_cast<double>(frame_.totalLines))));
}

void TerminalItem::setTopLine(std::optional<std::int64_t> line) {
    if (line) {
        line = std::max(*line, frame_.oldestLine);
        if (*line >= bottomTop())
            line.reset();
    }
    if (line == topLine_)
        return;
    topLine_ = line;
    fetchFrame(true);
    emit scrollChanged();
}

void TerminalItem::scrollLines(int lines) {
    setTopLine(topLine_.value_or(bottomTop()) + lines);
}

void TerminalItem::scrollPages(int pages) {
    scrollLines(pages * std::max(1, rows_ - 1));
}

void TerminalItem::scrollToBottom() {
    setTopLine(std::nullopt);
}

void TerminalItem::jumpToCommand(bool next) {
    if (!session_)
        return;
    const auto marks = session_->terminal().marks();
    const std::int64_t top = topLine_.value_or(bottomTop());
    if (next) {
        for (const auto& m : marks)
            if (m.line > top) {
                setTopLine(m.line);
                return;
            }
        scrollToBottom();
        return;
    }
    for (auto it = marks.rbegin(); it != marks.rend(); ++it)
        if (it->line < top) {
            setTopLine(it->line);
            return;
        }
}

// --- Teclado e métodos de entrada ---------------------------------------------------------------

std::uint8_t TerminalItem::modifiersOf(Qt::KeyboardModifiers m) const {
    return static_cast<std::uint8_t>(((m & Qt::ShiftModifier) != 0 ? Shift : 0) |
                                     ((m & Qt::AltModifier) != 0 ? Alt : 0) |
                                     ((m & Qt::ControlModifier) != 0 ? Control : 0));
}

void TerminalItem::typed() {
    if (selection_ && !selecting_)
        clearSelection();
    scrollToBottom();
    cursorOn_ = true;
}

void TerminalItem::sendKey(Key key, std::uint8_t modifiers, int number) {
    typed();
    TerminalInput input;
    input.kind = TerminalInput::Kind::Key;
    input.key = key;
    input.modifiers = modifiers;
    input.number = number;
    session_->userInput(input);
}

void TerminalItem::keyPressEvent(QKeyEvent* event) {
    if (!session_) {
        event->ignore();
        return;
    }
    const auto mods = modifiersOf(event->modifiers());
    event->accept();

    // Rolagem, como nos outros terminais.
    if (mods == Shift && (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown)) {
        scrollPages(event->key() == Qt::Key_PageUp ? -1 : 1);
        return;
    }
    if (mods == Shift && event->key() == Qt::Key_Insert) {
        paste();
        return;
    }
    if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F12) {
        sendKey(Key::Function, mods, event->key() - Qt::Key_F1 + 1);
        return;
    }
    struct Map {
        int qt;
        Key key;
    };
    static constexpr std::array<Map, 16> kKeys = {{{Qt::Key_Return, Key::Enter},
                                                   {Qt::Key_Enter, Key::KeypadEnter},
                                                   {Qt::Key_Tab, Key::Tab},
                                                   {Qt::Key_Backtab, Key::Tab},
                                                   {Qt::Key_Backspace, Key::Backspace},
                                                   {Qt::Key_Escape, Key::Escape},
                                                   {Qt::Key_Up, Key::Up},
                                                   {Qt::Key_Down, Key::Down},
                                                   {Qt::Key_Left, Key::Left},
                                                   {Qt::Key_Right, Key::Right},
                                                   {Qt::Key_Insert, Key::Insert},
                                                   {Qt::Key_Delete, Key::Delete},
                                                   {Qt::Key_Home, Key::Home},
                                                   {Qt::Key_End, Key::End},
                                                   {Qt::Key_PageUp, Key::PageUp},
                                                   {Qt::Key_PageDown, Key::PageDown}}};
    for (const auto& k : kKeys) {
        if (event->key() != k.qt)
            continue;
        // Sessão encerrada: o Enter do teclado numérico também reconecta.
        const Key key = k.key == Key::KeypadEnter && !session_->active() ? Key::Enter : k.key;
        sendKey(key, event->key() == Qt::Key_Backtab ? static_cast<std::uint8_t>(mods | Shift) : mods);
        return;
    }

    const QString text = event->text();
    TerminalInput input;
    if (!text.isEmpty() && (text[0].unicode() < 0x20 || text[0].unicode() == 0x7f)) {
        // Ctrl+letra e símbolos: o código de controle, qualquer que seja o layout.
        input.kind = TerminalInput::Kind::Raw;
        input.text = ((mods & Alt) != 0 ? "\x1b" : "") + text.toStdString();
    } else if ((mods & Control) != 0 && event->key() == Qt::Key_Space) {
        input.kind = TerminalInput::Kind::Raw;
        input.text = std::string(1, '\0');
    } else if ((mods & Control) != 0 && (event->modifiers() & Qt::GroupSwitchModifier) == 0 &&
               event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z) {
        // Layout não latino (cirílico, grego): o texto é a letra de lá, e o
        // Qt dá a tecla latina da mesma posição. Ctrl+C interrompe também ali.
        input.kind = TerminalInput::Kind::Raw;
        input.text =
            ((mods & Alt) != 0 ? "\x1b" : "") + std::string(1, static_cast<char>(event->key() & 0x1F));
    } else if (!text.isEmpty() && text[0].isPrint()) {
        input.text = text.toStdString();
        // O AltGr já está no texto.
        input.modifiers = (event->modifiers() & Qt::GroupSwitchModifier) != 0 ? 0 : mods & (Alt | Control);
    } else {
        event->ignore();
        return;
    }
    typed();
    session_->userInput(input);
}

void TerminalItem::inputMethodEvent(QInputMethodEvent* event) {
    if (!session_)
        return;
    preedit_ = event->preeditString();
    if (!event->commitString().isEmpty()) {
        typed();
        TerminalInput input;
        input.text = event->commitString().toStdString();
        session_->userInput(input);
    }
    update();
    event->accept();
}

QVariant TerminalItem::inputMethodQuery(Qt::InputMethodQuery query) const {
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle: {
        const auto row = static_cast<int>(frame_.cursor.line - frame_.firstLine);
        return QRectF(kPadding + frame_.cursor.column * cellWidth_, rowRect(row).top(), cellWidth_,
                      cellHeight_);
    }
    case Qt::ImFont:
        return font_;
    case Qt::ImHints:
        return static_cast<int>(Qt::ImhNoAutoUppercase | Qt::ImhNoPredictiveText | Qt::ImhSensitiveData);
    default:
        return QQuickPaintedItem::inputMethodQuery(query);
    }
}

void TerminalItem::focusInEvent(QFocusEvent* event) {
    QQuickPaintedItem::focusInEvent(event);
    if (session_)
        session_->setFocused(true);
    updateBlink();
    update();
}

void TerminalItem::focusOutEvent(QFocusEvent* event) {
    QQuickPaintedItem::focusOutEvent(event);
    if (session_)
        session_->setFocused(false);
    preedit_.clear();
    updateBlink();
    update();
}

// --- Mouse, seleção e cópia ----------------------------------------------------------------------

TerminalItem::Position TerminalItem::positionAt(const QPointF& point, bool nearest) const {
    const qreal x = (point.x() - kPadding) / cellWidth_;
    const int column = std::clamp(static_cast<int>(std::floor(nearest ? x + 0.5 : x)), 0,
                                  nearest ? frame_.cols : std::max(0, frame_.cols - 1));
    const int row = std::clamp(static_cast<int>(std::floor((point.y() - kPadding) / cellHeight_)), 0,
                               std::max(0, frame_.rows - 1));
    return {frame_.firstLine + row, column};
}

bool TerminalItem::sendMouse(const QPointF& point, int button, bool pressed,
                             Qt::KeyboardModifiers modifiers) {
    if (!session_ || !session_->active() || (modifiers & Qt::ShiftModifier) != 0 || topLine_ ||
        !session_->terminal().mouseWanted())
        return false;
    const auto pos = positionAt(point, false);
    TerminalInput input;
    input.kind = TerminalInput::Kind::Raw;
    input.text = session_->terminal().encodeMouseButton(static_cast<int>(pos.line - frame_.firstLine),
                                                        pos.column, button, pressed, modifiersOf(modifiers));
    if (!input.text.empty())
        session_->applyInput(input); // o mouse é só deste terminal
    return true;
}

void TerminalItem::mousePressEvent(QMouseEvent* event) {
    forceActiveFocus(Qt::MouseFocusReason);
    if (!session_)
        return;
    const QPointF point = event->position();
    lastMouse_ = point;
    const auto mods = event->modifiers();
    const int button = event->button() == Qt::LeftButton ? 1 : event->button() == Qt::MiddleButton ? 2 : 3;

    updateLink(point, mods);
    if (event->button() == Qt::LeftButton && link_) {
        openLink();
        return;
    }
    if (sendMouse(point, button, true, mods)) {
        mouseButton_ = button;
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        // A seleção do X11 (TER-05).
        const QClipboard* clipboard = QGuiApplication::clipboard();
        if (clipboard != nullptr && clipboard->supportsSelection())
            session_->requestPaste(clipboard->text(QClipboard::Selection));
        return;
    }
    if (event->button() == Qt::RightButton) {
        if (session_->settings()->pasteOnRightClick() && (mods & Qt::ControlModifier) == 0)
            paste();
        else
            emit contextMenuRequested(point.x(), point.y());
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;

    const bool repeated = lastClick_.isValid() &&
                          lastClick_.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval() &&
                          (point - lastClickPoint_).manhattanLength() < 8;
    clicks_ = repeated ? clicks_ % 3 + 1 : 1;
    lastClick_.start();
    lastClickPoint_ = point;

    if ((mods & Qt::ShiftModifier) != 0 && selection_) {
        selecting_ = true;
        extendSelection(point);
        return;
    }
    Selection s;
    s.mode = clicks_ == 2                    ? SelectionMode::Word
             : clicks_ == 3                  ? SelectionMode::Line
             : (mods & Qt::AltModifier) != 0 ? SelectionMode::Column
                                             : SelectionMode::Character;
    s.anchor = positionAt(point, s.mode == SelectionMode::Character || s.mode == SelectionMode::Column);
    s.head = s.anchor;
    selection_ = s;
    selecting_ = true;
    update();
    emit selectionChanged();
}

void TerminalItem::mouseDoubleClickEvent(QMouseEvent* event) {
    mousePressEvent(event);
}

void TerminalItem::mouseMoveEvent(QMouseEvent* event) {
    lastMouse_ = event->position();
    if (mouseButton_ != 0) {
        const auto pos = positionAt(lastMouse_, false);
        TerminalInput input;
        input.kind = TerminalInput::Kind::Raw;
        input.text = session_->terminal().encodeMouseMove(static_cast<int>(pos.line - frame_.firstLine),
                                                          pos.column, modifiersOf(event->modifiers()));
        if (!input.text.empty())
            session_->applyInput(input);
        return;
    }
    if (!selecting_)
        return;
    extendSelection(lastMouse_);
    const bool outside = lastMouse_.y() < 0 || lastMouse_.y() > height();
    if (outside && !autoScroll_.isActive())
        autoScroll_.start();
    else if (!outside)
        autoScroll_.stop();
}

void TerminalItem::mouseReleaseEvent(QMouseEvent* event) {
    if (mouseButton_ != 0) {
        sendMouse(event->position(), std::exchange(mouseButton_, 0), false, event->modifiers());
        return;
    }
    autoScroll_.stop();
    if (std::exchange(selecting_, false))
        finishSelection();
}

void TerminalItem::extendSelection(const QPointF& point) {
    if (!selection_)
        return;
    const auto head = positionAt(point, selection_->mode == SelectionMode::Character ||
                                            selection_->mode == SelectionMode::Column);
    if (head == selection_->head)
        return;
    selection_->head = head;
    update();
    emit selectionChanged();
}

void TerminalItem::finishSelection() {
    if (!hasSelection()) {
        clearSelection();
        return;
    }
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (clipboard == nullptr)
        return;
    if (clipboard->supportsSelection())
        clipboard->setText(selectedText(), QClipboard::Selection);
    if (session_->settings()->copyOnSelect())
        clipboard->setText(selectedText());
}

bool TerminalItem::hasSelection() const {
    if (!session_ || !selection_)
        return false;
    const auto [a, b] = session_->terminal().selectionBounds(*selection_);
    return !(a == b);
}

QString TerminalItem::selectedText() const {
    return session_ && selection_ ? QString::fromStdString(session_->terminal().selectedText(*selection_))
                                  : QString();
}

void TerminalItem::copy() {
    if (hasSelection())
        if (QClipboard* clipboard = QGuiApplication::clipboard())
            clipboard->setText(selectedText());
}

void TerminalItem::paste() {
    if (session_)
        session_->pasteClipboard();
}

void TerminalItem::selectAll() {
    if (!session_)
        return;
    const auto [first, last] = session_->terminal().lineRange();
    selection_ = Selection{{first, 0}, {last, frame_.cols}, SelectionMode::Character};
    update();
    emit selectionChanged();
}

void TerminalItem::clearSelection() {
    if (!selection_)
        return;
    selection_.reset();
    update();
    emit selectionChanged();
}

void TerminalItem::wheelEvent(QWheelEvent* event) {
    event->accept();
    if (!session_)
        return;
    const double notches = event->pixelDelta().isNull() ? event->angleDelta().y() / 120.0
                                                        : event->pixelDelta().y() / (cellHeight_ * 3);
    wheelRest_ += notches;
    const int steps = static_cast<int>(wheelRest_);
    if ((event->modifiers() & Qt::ControlModifier) != 0) {
        if (steps != 0) {
            wheelRest_ -= steps;
            zoom(zoom_ + steps == 0 ? 0 : steps);
        }
        return;
    }
    if (session_->terminal().mouseWanted() && (event->modifiers() & Qt::ShiftModifier) == 0 && !topLine_) {
        wheelRest_ -= steps;
        for (int i = 0; i < std::abs(steps); ++i)
            sendMouse(event->position(), steps > 0 ? 4 : 5, true, event->modifiers());
        return;
    }
    const int lines = static_cast<int>(wheelRest_ * 3);
    if (lines == 0)
        return;
    wheelRest_ -= lines / 3.0;
    if (session_->terminal().alternateScreen()) {
        // Programas em tela cheia sem mouse (less, man): a roda vira setas.
        TerminalInput input;
        input.kind = TerminalInput::Kind::Key;
        input.key = lines > 0 ? Key::Up : Key::Down;
        for (int i = 0; i < std::abs(lines); ++i)
            session_->applyInput(input);
        return;
    }
    scrollLines(-lines);
}

// --- Endereços clicáveis (TER-12) --------------------------------------------------------------------

void TerminalItem::hoverMoveEvent(QHoverEvent* event) {
    hoverPoint_ = event->position();
    updateLink(hoverPoint_, event->modifiers());
}

void TerminalItem::hoverLeaveEvent(QHoverEvent*) {
    updateLink({-1, -1}, Qt::NoModifier);
}

void TerminalItem::updateLink(const QPointF& point, Qt::KeyboardModifiers modifiers) {
    std::optional<TextLink> found;
    std::vector<Position> cells;
    if (session_ && (modifiers & Qt::ControlModifier) != 0 && contains(point)) {
        const auto pos = positionAt(point, false);
        const auto line = session_->terminal().logicalLine(pos.line);
        for (std::size_t i = 0; i < line.positions.size(); ++i) {
            if (!(line.positions[i] == pos))
                continue;
            found = linkAt(line.text, i);
            // Um caminho só é útil onde há o painel de arquivos.
            if (found && found->kind == TextLink::Kind::Path && session_->local())
                found.reset();
            if (found)
                for (std::size_t k = found->start;
                     k < found->start + found->length && k < line.positions.size(); ++k)
                    cells.push_back(line.positions[k]);
            break;
        }
    }
    const bool changed = found.has_value() != link_.has_value() ||
                         (found && found->target != link_->target) || cells != linkCells_;
    if (!changed)
        return;
    link_ = std::move(found);
    linkCells_ = std::move(cells);
    setCursor(link_ ? Qt::PointingHandCursor : Qt::IBeamCursor);
    update();
    emit hoveredLinkChanged();
}

void TerminalItem::openLink() {
    if (!link_)
        return;
    const auto link = *link_;
    if (link.kind == TextLink::Kind::Path) {
        emit pathActivated(QString::fromStdString(link.target));
        return;
    }
    const QUrl url(QString::fromStdString(link.target), QUrl::StrictMode);
    if (url.isValid() && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https")))
        QDesktopServices::openUrl(url);
}

// --- Busca (TER-07) --------------------------------------------------------------------------------------

void TerminalItem::setSearchState(const QString& state) {
    if (searchState_ == state)
        return;
    searchState_ = state;
    emit searchStateChanged();
}

void TerminalItem::search(const QString& text, bool caseSensitive, bool regex, bool backwards, bool fresh) {
    searchTimer_.stop();
    searchText_ = text;
    if (!session_ || text.isEmpty()) {
        clearSelection();
        setSearchState(QStringLiteral("none"));
        update();
        return;
    }
    searchPattern_ = QRegularExpression(regex ? text : QRegularExpression::escape(text),
                                        caseSensitive ? QRegularExpression::NoPatternOption
                                                      : QRegularExpression::CaseInsensitiveOption);
    if (!searchPattern_.isValid()) {
        setSearchState(QStringLiteral("invalid"));
        return;
    }
    auto& t = session_->terminal();
    const auto [first, last] = t.lineRange();
    searchBackwards_ = backwards;
    searchFrom_.reset();
    searchLine_ = backwards ? last : first;
    if (!fresh && selection_) {
        const auto [a, b] = t.selectionBounds(*selection_);
        searchFrom_ = backwards ? a : b;
        searchLine_ = searchFrom_->line;
    }
    searchRemaining_ = last - first + 2; // uma volta inteira
    setSearchState(QStringLiteral("searching"));
    searchStep();
}

// Uma parte do histórico por vez: 1 milhão de linhas não trava a janela.
void TerminalItem::searchStep() {
    if (!session_)
        return;
    auto& t = session_->terminal();
    QElapsedTimer clock;
    clock.start();
    const auto [first, last] = t.lineRange();
    while (searchRemaining_ > 0) {
        if (clock.elapsed() > 15) {
            searchTimer_.start(0);
            return;
        }
        const auto line = t.logicalLine(std::clamp(searchLine_, first, last));
        const std::int64_t lastOfLine = line.positions.empty() ? line.firstLine : line.positions.back().line;
        const QString text = QString::fromUcs4(line.text.data(), static_cast<qsizetype>(line.text.size()));
        // Índices do QString contam pares; as posições contam caracteres.
        std::vector<std::size_t> charOf;
        charOf.reserve(static_cast<std::size_t>(text.size()) + 1);
        for (std::size_t i = 0; i < line.text.size(); ++i) {
            charOf.push_back(i);
            if (line.text[i] > 0xffff)
                charOf.push_back(i);
        }
        charOf.push_back(line.text.size());
        std::optional<std::pair<Position, Position>> best;
        auto it = searchPattern_.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedLength() == 0)
                continue;
            const auto from = charOf[static_cast<std::size_t>(m.capturedStart())];
            const auto to = charOf[static_cast<std::size_t>(m.capturedEnd())];
            if (to == 0 || to > line.positions.size())
                continue;
            const Position a = line.positions[from];
            Position b = line.positions[to - 1];
            ++b.column;
            if (searchFrom_ && (searchBackwards_ ? a >= *searchFrom_ : a < *searchFrom_))
                continue;
            best = {a, b};
            if (!searchBackwards_)
                break;
        }
        if (best) {
            selection_ = Selection{best->first, best->second, SelectionMode::Character};
            emit selectionChanged();
            const std::int64_t top = topLine_.value_or(bottomTop());
            if (best->first.line < top || best->first.line >= top + rows_)
                setTopLine(best->first.line - rows_ / 2);
            setSearchState(QStringLiteral("found"));
            update();
            return;
        }
        searchFrom_.reset();
        searchRemaining_ -= lastOfLine - line.firstLine + 1;
        searchLine_ = searchBackwards_ ? line.firstLine - 1 : lastOfLine + 1;
        if (searchLine_ < first) // deu a volta
            searchLine_ = last;
        else if (searchLine_ > last)
            searchLine_ = first;
    }
    setSearchState(QStringLiteral("missing"));
    update();
}

void TerminalItem::endSearch() {
    searchTimer_.stop();
    searchText_.clear();
    setSearchState(QStringLiteral("none"));
    update();
}

// --- Leitor de tela (NFR-22) ------------------------------------------------------------------------------

void TerminalItem::updateAccessible() {
    if (!session_)
        return;
    const auto [first, last] = session_->terminal().lineRange();
    QStringList lines;
    for (std::int64_t l = std::max(first, frame_.cursor.line - 4); l <= std::min(last, frame_.cursor.line);
         ++l) {
        const QString text = QString::fromStdString(session_->terminal().lineText(l)).trimmed();
        if (!text.isEmpty())
            lines << text;
    }
    const QString text = lines.join(QLatin1Char('\n'));
    if (text == accessible_)
        return;
    accessible_ = text;
    emit accessibleTextChanged();
}
