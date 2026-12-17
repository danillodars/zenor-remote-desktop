#include "terminal/Terminal.h"

#include "terminal/SequenceFilter.h"
#include "terminal/TerminalText.h"

#include <vterm.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <utility>

namespace zenor::terminal {

using Clock = std::chrono::steady_clock;

namespace {

constexpr int kMinRows = 2;
constexpr int kMinCols = 4;
constexpr int kMaxSide = 4000;
constexpr std::size_t kMaxOsc = 4096;
constexpr std::size_t kMaxClipboard = 1024 * 1024;
constexpr std::size_t kFeedChunk = 16384; // solta a trava entre blocos

Color fromVterm(const VTermColor& c) {
    if (VTERM_COLOR_IS_DEFAULT_FG(&c) || VTERM_COLOR_IS_DEFAULT_BG(&c))
        return kDefaultColor;
    if (VTERM_COLOR_IS_INDEXED(&c))
        return kPaletteFlag | c.indexed.idx;
    return kRgbFlag | (static_cast<Color>(c.rgb.red) << 16) | (static_cast<Color>(c.rgb.green) << 8) |
           c.rgb.blue;
}

// Uma célula da tela: 16 bytes. As marcas combinadas, raras, ficam à parte
// na linha.
struct ScreenCell {
    static constexpr char32_t kWide = StoredLine::kWide;
    static constexpr char32_t kSecondHalf = 0x20000000;
    char32_t ch = 0; // 0 = em branco
    Style style;
};

struct ScreenRow {
    struct Marks {
        int column = 0;
        std::u32string text;
    };
    std::vector<ScreenCell> cells;
    std::vector<Marks> marks;
    bool continued = false; // continuação da linha de cima
    int used = 0;           // daqui para a frente, tudo em branco e sem cor

    explicit ScreenRow(int cols) : cells(static_cast<std::size_t>(cols)) {}

    [[nodiscard]] ScreenCell& at(int column) { return cells[static_cast<std::size_t>(column)]; }
    [[nodiscard]] const ScreenCell& at(int column) const { return cells[static_cast<std::size_t>(column)]; }

    void dropMarks(int from, int to) {
        if (!marks.empty())
            std::erase_if(marks, [&](const Marks& m) { return m.column >= from && m.column < to; });
    }
    void erase(int from, int to, const Style& style) {
        dropMarks(from, to);
        std::fill(cells.begin() + from, cells.begin() + to, ScreenCell{0, style});
        if (style.background != kDefaultColor)
            used = std::max(used, to);
        else if (to >= used)
            used = std::min(used, from);
    }
    void clear() {
        erase(0, used, {});
        used = 0;
        continued = false;
    }
    // Uma metade de caractere largo sem a outra vira espaço.
    void splitAt(int column) {
        const auto cols = static_cast<int>(cells.size());
        if (column <= 0 || column >= cols || at(column).ch != ScreenCell::kSecondHalf)
            return;
        at(column - 1).ch = 0;
        at(column).ch = 0;
        dropMarks(column - 1, column);
    }
    [[nodiscard]] StoredLine store(bool wrapped) const;
    void storeInto(StoredLine& line, bool wrapped) const;
    void insertMarks(std::u32string& text, int end) const;
    void load(const StoredLine& line);
};

// Letras, números e o que costuma formar caminhos, nomes e endereços.
bool wordChar(char32_t c) {
    if (c < 0x80)
        return (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') ||
               std::u32string_view(U"_-./~@%+:=").find(c) != std::u32string_view::npos;
    return c != 0xA0 && c != 0x3000 && !(c >= 0x2000 && c <= 0x206F) && !(c >= 0x2500 && c <= 0x259F);
}

} // namespace

// --- Linha guardada ------------------------------------------------------------------

void StoredLine::append(const Cell& cell) {
    if (cell.width == 0)
        return; // a metade esquerda já conta as duas
    text += cell.chars[0] | (cell.width == 2 ? kWide : 0);
    for (std::size_t i = 1; i < cell.chars.size() && cell.chars[i] != 0; ++i)
        text += cell.chars[i] | kCombining;
    if (runs.empty() || !(runs.back().style == cell.style))
        runs.push_back({0, cell.style});
    runs.back().cells += cell.width;
}

void StoredLine::trim() {
    while (!text.empty() && text.back() == 0 && !runs.empty() &&
           runs.back().style.background == kDefaultColor && (runs.back().style.flags & Style::Reverse) == 0) {
        text.pop_back();
        if (--runs.back().cells == 0)
            runs.pop_back();
    }
    text.shrink_to_fit();
    runs.shrink_to_fit();
}

int StoredLine::cells() const {
    std::uint32_t n = 0;
    for (const auto& r : runs)
        n += r.cells;
    return static_cast<int>(n);
}

void StoredLine::expand(Cell* out, int count) const {
    int column = 0;
    std::size_t run = 0;
    std::uint32_t used = 0;
    Cell* last = nullptr;
    std::size_t combining = 0;
    for (const char32_t c : text) {
        if ((c & kCombining) != 0) {
            if (last != nullptr && combining < last->chars.size())
                last->chars[combining++] = c & ~kCombining;
            continue;
        }
        const int width = (c & kWide) != 0 ? 2 : 1;
        if (column + width > count)
            break;
        while (run < runs.size() && used >= runs[run].cells) {
            used = 0;
            ++run;
        }
        last = out + column;
        *last = Cell{};
        last->chars[0] = c & ~kWide;
        last->width = static_cast<std::uint8_t>(width);
        if (run < runs.size())
            last->style = runs[run].style;
        combining = 1;
        if (width == 2) {
            out[column + 1] = Cell{};
            out[column + 1].width = 0;
            out[column + 1].style = last->style;
        }
        used += static_cast<std::uint32_t>(width);
        column += width;
    }
    for (; column < count; ++column)
        out[column] = Cell{};
}

namespace {

StoredLine ScreenRow::store(bool wrapped) const {
    StoredLine line;
    storeInto(line, wrapped);
    return line;
}

// 'line' pode trazer a memória de outra linha: numa saída longa, alocar uma
// nova a cada linha custava mais do que interpretá-la.
void ScreenRow::storeInto(StoredLine& line, bool wrapped) const {
    line.wrapped = wrapped;
    line.runs.clear();
    int end = used;
    while (end > 0 && at(end - 1).ch == 0 && at(end - 1).style.background == kDefaultColor)
        --end;
    const auto size = static_cast<std::size_t>(end);
    if (line.text.capacity() > 2 * size + 64)
        line.text = {};
    line.text.resize(size);
    std::size_t written = 0;
    for (int column = 0; column < end;) {
        const Style style = at(column).style;
        const int first = column;
        for (; column < end && at(column).style == style; ++column) {
            const char32_t ch = at(column).ch;
            line.text[written] = ch;
            written += ch != ScreenCell::kSecondHalf ? 1 : 0;
        }
        line.runs.push_back({static_cast<std::uint32_t>(column - first), style});
    }
    line.text.resize(written);
    if (!marks.empty())
        insertMarks(line.text, end);
}

// Os caracteres combinados vão logo depois do que completam.
void ScreenRow::insertMarks(std::u32string& text, int end) const {
    const std::u32string plain = std::exchange(text, {});
    std::size_t next = 0;
    for (int column = 0; column < end; ++column) {
        if (at(column).ch == ScreenCell::kSecondHalf)
            continue;
        text += plain[next++];
        const auto mark =
            std::find_if(marks.begin(), marks.end(), [&](const Marks& m) { return m.column == column; });
        if (mark != marks.end())
            for (const char32_t m : mark->text)
                text += m | StoredLine::kCombining;
    }
}

void ScreenRow::load(const StoredLine& line) {
    clear();
    const auto cols = static_cast<int>(cells.size());
    std::vector<Cell> row(cells.size());
    line.expand(row.data(), cols);
    used = std::min(cols, line.cells());
    for (int column = 0; column < used; ++column) {
        const Cell& c = row[static_cast<std::size_t>(column)];
        at(column) = {c.width == 0 ? ScreenCell::kSecondHalf
                                   : c.chars[0] | (c.width == 2 ? ScreenCell::kWide : 0),
                      c.style};
        if (c.chars[1] != 0) {
            Marks m{column, {}};
            for (std::size_t i = 1; i < c.chars.size() && c.chars[i] != 0; ++i)
                m.text += c.chars[i];
            marks.push_back(std::move(m));
        }
    }
}

} // namespace

// --- Implementação ------------------------------------------------------------------------

// Da libvterm vem só o interpretador (a camada de estado). A tela fica aqui:
// a dela (0.3.3) copia tudo a cada linha que rola e aborta o programa ao
// refazer a quebra de uma linha que não cabe.
struct Terminal::Impl {
    using Rows = std::vector<std::unique_ptr<ScreenRow>>;

    mutable std::mutex mutex;
    VTerm* vt = nullptr;
    VTermState* state = nullptr;
    int rows;
    int cols;
    int scrollback;

    Rows primary;
    Rows secondary;
    Style pen;

    std::deque<StoredLine> history;
    std::int64_t dropped = 0; // linhas que já saíram do histórico
    std::deque<CommandMark> marks;
    std::optional<std::int64_t> promptLine;
    std::optional<Clock::time_point> commandStart;

    bool alternate = false;
    bool cursorVisible = true;
    bool cursorBlink = true;
    CursorShape cursorShape = CursorShape::Block;
    bool reverse = false;
    int mouse = 0;
    bool allowClipboard = false;
    std::uint64_t generation = 1;

    std::string titleBuffer;
    std::string oscBuffer;
    std::string clipboardBuffer;
    std::array<char, 4096> selectionBuffer{};
    std::string output;
    TerminalEvents* events = nullptr;
    SequenceFilter filter;

    static Rows blankRows(int r, int c) {
        Rows out;
        for (int i = 0; i < r; ++i)
            out.push_back(std::make_unique<ScreenRow>(c));
        return out;
    }

    Impl(int r, int c, int s)
        : rows(r), cols(c), scrollback(s), primary(blankRows(r, c)), secondary(blankRows(r, c)) {
        static VTermAllocatorFunctions allocator = {[](size_t n, void*) { return std::calloc(1, n); },
                                                    [](void* p, void*) { std::free(p); }};
        vt = vterm_new_with_allocator(rows, cols, &allocator, nullptr);
        vterm_set_utf8(vt, 1);
        vterm_output_set_callback(
            vt, [](const char* s2, size_t n, void* user) { self(user)->output.append(s2, n); }, this);
        state = vterm_obtain_state(vt);
        static const VTermStateCallbacks callbacks = [] {
            VTermStateCallbacks cb{};
            cb.putglyph = &Impl::onGlyph;
            cb.scrollrect = &Impl::onScroll;
            cb.erase = &Impl::onErase;
            cb.setpenattr = &Impl::onPen;
            cb.settermprop = &Impl::onProperty;
            cb.bell = &Impl::onBell;
            cb.resize = &Impl::onResize;
            cb.sb_clear = &Impl::onClearHistory;
            return cb;
        }();
        vterm_state_set_callbacks(state, &callbacks, this);
        static const VTermStateFallbacks fallbacks = [] {
            VTermStateFallbacks f{};
            f.osc = &Impl::onOsc;
            return f;
        }();
        vterm_state_set_unrecognised_fallbacks(state, &fallbacks, this);
        // Pedido de leitura da área de transferência: sem tratador, sem
        // resposta (NFR-16).
        static const VTermSelectionCallbacks selection = {&Impl::onSelection, nullptr};
        vterm_state_set_selection_callbacks(state, &selection, this, selectionBuffer.data(),
                                            selectionBuffer.size());
        vterm_state_reset(state, 1);
    }
    ~Impl() { vterm_free(vt); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    void input(std::string_view s) { vterm_input_write(vt, s.data(), s.size()); }

    [[nodiscard]] Rows& screen() { return alternate ? secondary : primary; }
    [[nodiscard]] const ScreenRow& row(int r) const {
        return *(alternate ? secondary : primary)[static_cast<std::size_t>(r)];
    }
    [[nodiscard]] ScreenRow& row(int r) { return *screen()[static_cast<std::size_t>(r)]; }

    [[nodiscard]] VTermPos cursor() const {
        VTermPos p{};
        vterm_state_get_cursorpos(state, &p);
        p.row = std::clamp(p.row, 0, rows - 1);
        p.col = std::clamp(p.col, 0, cols - 1);
        return p;
    }
    [[nodiscard]] std::int64_t historyLines() const { return static_cast<std::int64_t>(history.size()); }
    [[nodiscard]] std::int64_t screenTop() const { return dropped + historyLines(); }

    [[nodiscard]] StoredLine screenLine(int r) const {
        return row(r).store(r + 1 < rows && row(r + 1).continued);
    }
    [[nodiscard]] std::optional<StoredLine> line(std::int64_t absolute) const {
        if (absolute < dropped || absolute >= screenTop() + rows)
            return std::nullopt;
        if (absolute < screenTop())
            return history[static_cast<std::size_t>(absolute - dropped)];
        return screenLine(static_cast<int>(absolute - screenTop()));
    }

    void limitHistory() {
        while (historyLines() > scrollback) {
            history.pop_front();
            ++dropped;
        }
        while (!marks.empty() && marks.front().line < dropped)
            marks.pop_front();
    }

    void rebuild(int newRows, int newCols);

    std::string takeOutput() { return std::exchange(output, {}); }

    static Impl* self(void* user) { return static_cast<Impl*>(user); }
    static int onGlyph(VTermGlyphInfo* info, VTermPos pos, void* user);
    static int onScroll(VTermRect rect, int downward, int rightward, void* user);
    static int onErase(VTermRect rect, int selective, void* user);
    static int onPen(VTermAttr attribute, VTermValue* value, void* user);
    static int onProperty(VTermProp prop, VTermValue* value, void* user);
    static int onBell(void* user) {
        if (auto* e = self(user)->events; e != nullptr)
            e->bell = true;
        return 1;
    }
    // Sem este tratador, a libvterm 0.3.3 continua com os dados do tamanho
    // antigo e lê fora deles.
    static int onResize(int newRows, int, VTermStateFields* fields, void*) {
        for (auto*& info : fields->lineinfos) {
            if (info == nullptr)
                continue;
            std::free(info);
            info = static_cast<VTermLineInfo*>(
                std::calloc(static_cast<std::size_t>(newRows), sizeof(VTermLineInfo)));
        }
        return 1;
    }
    static int onClearHistory(void* user) {
        auto* i = self(user);
        i->dropped += i->historyLines();
        i->history.clear();
        i->limitHistory();
        return 1;
    }
    static int onOsc(int command, VTermStringFragment fragment, void* user);
    static int onSelection(VTermSelectionMask mask, VTermStringFragment fragment, void* user);
    void shellMark(std::string_view text);
    void directory(std::string_view url) const;
};

int Terminal::Impl::onGlyph(VTermGlyphInfo* info, VTermPos pos, void* user) {
    auto* i = self(user);
    const int width = info->width >= 2 ? 2 : 1;
    if (pos.row < 0 || pos.row >= i->rows || pos.col < 0 || pos.col + width > i->cols)
        return 1;
    ScreenRow& row = i->row(pos.row);
    if (pos.col == 0)
        row.continued = vterm_state_get_lineinfo(i->state, pos.row)->continuation != 0;
    ScreenCell* cell = &row.at(pos.col);
    // Quase todo caractere é este caso: estreito, sozinho e sem largos por
    // perto. É o caminho que decide a velocidade da saída.
    if (width == 1 && (info->chars[0] == 0 || info->chars[1] == 0) && row.marks.empty() &&
        cell->ch != ScreenCell::kSecondHalf &&
        (pos.col + 1 == i->cols || cell[1].ch != ScreenCell::kSecondHalf)) {
        cell->ch = info->chars[0];
        cell->style = i->pen;
        row.used = std::max(row.used, pos.col + 1);
        return 1;
    }
    row.splitAt(pos.col);
    row.splitAt(pos.col + width);
    if (!row.marks.empty())
        row.dropMarks(pos.col, pos.col + width);
    row.at(pos.col) = {info->chars[0] | (width == 2 ? ScreenCell::kWide : 0), i->pen};
    if (width == 2)
        row.at(pos.col + 1) = {ScreenCell::kSecondHalf, i->pen};
    row.used = std::max(row.used, pos.col + width);
    if (info->chars[0] != 0 && info->chars[1] != 0) {
        ScreenRow::Marks m{pos.col, {}};
        for (std::size_t k = 1; info->chars[k] != 0 && m.text.size() < 5; ++k)
            m.text += static_cast<char32_t>(info->chars[k]);
        row.marks.push_back(std::move(m));
    }
    return 1;
}

int Terminal::Impl::onScroll(VTermRect rect, int downward, int rightward, void* user) {
    auto* i = self(user);
    rect.start_row = std::clamp(rect.start_row, 0, i->rows);
    rect.end_row = std::clamp(rect.end_row, rect.start_row, i->rows);
    rect.start_col = std::clamp(rect.start_col, 0, i->cols);
    rect.end_col = std::clamp(rect.end_col, rect.start_col, i->cols);
    const int height = rect.end_row - rect.start_row;
    const int width = rect.end_col - rect.start_col;
    const Style blank{i->pen.foreground, i->pen.background, 0};
    if (downward != 0 && width == i->cols) {
        // Linhas inteiras: só troca os ponteiros.
        auto& screen = i->screen();
        const auto first = screen.begin() + rect.start_row;
        const auto last = screen.begin() + rect.end_row;
        const int count = std::min(std::abs(downward), height);
        if (downward > 0 && rect.start_row == 0 && !i->alternate) {
            for (int r = 0; r < count; ++r) {
                StoredLine line;
                if (i->scrollback > 0 && i->historyLines() >= i->scrollback) {
                    line = std::move(i->history.front());
                    i->history.pop_front();
                    ++i->dropped;
                }
                i->row(r).storeInto(line, r + 1 < i->rows && i->row(r + 1).continued);
                i->history.push_back(std::move(line));
            }
            i->limitHistory();
        }
        if (downward > 0)
            std::rotate(first, first + count, last);
        else
            std::rotate(first, last - count, last);
        const auto from = downward > 0 ? last - count : first;
        for (auto it = from; it != from + count; ++it) {
            (*it)->clear();
            if (blank.background != kDefaultColor)
                (*it)->erase(0, i->cols, blank);
        }
        return 1;
    }
    if (downward != 0) { // com margens laterais, que o filtro não deixa ligar
        return onErase(rect, 0, user);
    }
    const int count = std::min(std::abs(rightward), width);
    for (int r = rect.start_row; r < rect.end_row && count > 0; ++r) {
        ScreenRow& row = i->row(r);
        row.splitAt(rect.start_col);
        row.splitAt(rect.end_col);
        const auto begin = row.cells.begin() + rect.start_col;
        const auto end = row.cells.begin() + rect.end_col;
        auto moved = std::move(row.marks);
        row.marks.clear();
        for (auto& m : moved) {
            if (m.column >= rect.start_col && m.column < rect.end_col) {
                m.column -= rightward;
                if (m.column < rect.start_col || m.column >= rect.end_col)
                    continue;
            }
            row.marks.push_back(std::move(m));
        }
        row.used = std::max(row.used, rect.end_col);
        if (rightward > 0) {
            std::move(begin + count, end, begin);
            row.erase(rect.end_col - count, rect.end_col, blank);
        } else {
            std::move_backward(begin, end - count, end);
            row.erase(rect.start_col, rect.start_col + count, blank);
        }
        // Um largo cortado pela borda perde a outra metade.
        for (const int c : {rect.start_col, rect.end_col - 1}) {
            const bool second = row.at(c).ch == ScreenCell::kSecondHalf;
            const bool alone = second ? c == 0 || (row.at(c - 1).ch & ScreenCell::kWide) == 0
                                      : (row.at(c).ch & ScreenCell::kWide) != 0 &&
                                            (c + 1 >= i->cols || row.at(c + 1).ch != ScreenCell::kSecondHalf);
            if (alone)
                row.at(c).ch = 0;
        }
    }
    return 1;
}

int Terminal::Impl::onErase(VTermRect rect, int, void* user) {
    auto* i = self(user);
    const Style blank{i->pen.foreground, i->pen.background, 0};
    const int from = std::clamp(rect.start_col, 0, i->cols);
    const int to = std::clamp(rect.end_col, from, i->cols);
    for (int r = std::max(0, rect.start_row); r < std::min(rect.end_row, i->rows); ++r) {
        ScreenRow& row = i->row(r);
        row.splitAt(from);
        row.splitAt(to);
        row.erase(from, to, blank);
        if (from == 0 && to == i->cols)
            row.continued = false;
    }
    return 1;
}

int Terminal::Impl::onPen(VTermAttr attribute, VTermValue* value, void* user) {
    auto* i = self(user);
    const auto flag = [i](unsigned bits, bool on) {
        const unsigned f = i->pen.flags;
        i->pen.flags = static_cast<std::uint16_t>(on ? f | bits : f & ~bits);
    };
    switch (attribute) {
    case VTERM_ATTR_BOLD:
        flag(Style::Bold, value->boolean != 0);
        break;
    case VTERM_ATTR_UNDERLINE:
        flag(Style::Underline | Style::DoubleUnderline | Style::CurlyUnderline, false);
        if (value->number == VTERM_UNDERLINE_SINGLE)
            flag(Style::Underline, true);
        else if (value->number == VTERM_UNDERLINE_DOUBLE)
            flag(Style::DoubleUnderline, true);
        else if (value->number == VTERM_UNDERLINE_CURLY)
            flag(Style::CurlyUnderline, true);
        break;
    case VTERM_ATTR_ITALIC:
        flag(Style::Italic, value->boolean != 0);
        break;
    case VTERM_ATTR_BLINK:
        flag(Style::Blink, value->boolean != 0);
        break;
    case VTERM_ATTR_REVERSE:
        flag(Style::Reverse, value->boolean != 0);
        break;
    case VTERM_ATTR_CONCEAL:
        flag(Style::Conceal, value->boolean != 0);
        break;
    case VTERM_ATTR_STRIKE:
        flag(Style::Strike, value->boolean != 0);
        break;
    case VTERM_ATTR_FOREGROUND:
        i->pen.foreground = fromVterm(value->color);
        break;
    case VTERM_ATTR_BACKGROUND:
        i->pen.background = fromVterm(value->color);
        break;
    default:
        break;
    }
    return 1;
}

int Terminal::Impl::onProperty(VTermProp prop, VTermValue* value, void* user) {
    auto* i = self(user);
    switch (prop) {
    case VTERM_PROP_CURSORVISIBLE:
        i->cursorVisible = value->boolean != 0;
        break;
    case VTERM_PROP_CURSORBLINK:
        i->cursorBlink = value->boolean != 0;
        break;
    case VTERM_PROP_CURSORSHAPE:
        i->cursorShape = value->number == VTERM_PROP_CURSORSHAPE_UNDERLINE  ? CursorShape::Underline
                         : value->number == VTERM_PROP_CURSORSHAPE_BAR_LEFT ? CursorShape::Bar
                                                                            : CursorShape::Block;
        break;
    case VTERM_PROP_ALTSCREEN:
        i->alternate = value->boolean != 0; // a libvterm apaga a tela ao entrar
        break;
    case VTERM_PROP_REVERSE:
        i->reverse = value->boolean != 0;
        break;
    case VTERM_PROP_MOUSE:
        i->mouse = value->number;
        break;
    case VTERM_PROP_TITLE:
        if (value->string.initial)
            i->titleBuffer.clear();
        if (i->titleBuffer.size() < kMaxOsc)
            i->titleBuffer.append(value->string.str, value->string.len);
        if (value->string.final && i->events != nullptr)
            i->events->title = displayText(i->titleBuffer);
        break;
    default:
        break;
    }
    return 1;
}

void Terminal::Impl::shellMark(std::string_view text) {
    if (alternate || text.empty())
        return;
    if (events != nullptr)
        events->shellIntegration = true;
    const std::int64_t here = screenTop() + cursor().row;
    switch (text.front()) {
    case 'A':
        promptLine = here;
        break;
    case 'C':
        commandStart = Clock::now();
        marks.push_back({promptLine.value_or(std::max(dropped, here - 1)), false, false, 0});
        break;
    case 'D': {
        TerminalEvents::Finished f;
        if (text.size() > 2) {
            const auto [end, ec] = std::from_chars(text.data() + 2, text.data() + text.size(), f.status);
            f.known = ec == std::errc{};
        }
        // Enter sem comando também manda D: só conta o que começou.
        if (commandStart && !marks.empty()) {
            f.duration = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - *commandStart);
            marks.back().finished = true;
            marks.back().known = f.known;
            marks.back().status = f.status;
            if (events != nullptr && events->finished.size() < 64)
                events->finished.push_back(f);
        }
        commandStart.reset();
        promptLine = here;
        break;
    }
    default:
        break;
    }
}

void Terminal::Impl::directory(std::string_view url) const {
    if (events == nullptr || url.rfind("file://", 0) != 0)
        return;
    url.remove_prefix(7);
    const auto slash = url.find('/');
    if (slash == std::string_view::npos)
        return;
    const std::string_view path = url.substr(slash);
    std::string out;
    for (std::size_t i = 0; i < path.size(); ++i) {
        unsigned v = 0;
        if (path[i] == '%' && i + 2 < path.size() &&
            std::from_chars(path.data() + i + 1, path.data() + i + 3, v, 16).ptr == path.data() + i + 3) {
            out += static_cast<char>(v);
            i += 2;
        } else {
            out += path[i];
        }
    }
    if (out.find('\0') != std::string::npos)
        return;
    events->directory = out;
    events->directoryHost = displayText(url.substr(0, slash));
}

int Terminal::Impl::onOsc(int command, VTermStringFragment fragment, void* user) {
    auto* i = self(user);
    if (command != 7 && command != 133)
        return 0;
    if (fragment.initial)
        i->oscBuffer.clear();
    if (i->oscBuffer.size() < kMaxOsc)
        i->oscBuffer.append(fragment.str, fragment.len);
    if (fragment.final) {
        if (command == 7)
            i->directory(i->oscBuffer);
        else
            i->shellMark(i->oscBuffer);
    }
    return 1;
}

int Terminal::Impl::onSelection(VTermSelectionMask, VTermStringFragment fragment, void* user) {
    auto* i = self(user);
    if (!i->allowClipboard)
        return 1;
    if (fragment.initial)
        i->clipboardBuffer.clear();
    if (fragment.str != nullptr && i->clipboardBuffer.size() < kMaxClipboard)
        i->clipboardBuffer.append(fragment.str, fragment.len);
    if (fragment.final && i->events != nullptr && !i->clipboardBuffer.empty())
        i->events->clipboard = std::exchange(i->clipboardBuffer, {});
    return 1;
}

void Terminal::Impl::rebuild(int newRows, int newCols) {
    const bool alt = alternate;
    const bool visible = cursorVisible;
    const bool blink = cursorBlink;
    const CursorShape shape = cursorShape;
    const VTermPos altCursor = cursor();
    const auto set = [this](VTermProp prop, int value) {
        VTermValue v{};
        v.number = value;
        vterm_state_set_termprop(state, prop, &v);
    };
    if (alt) {
        // O programa em tela cheia redesenha sozinho; a tela de baixo é que
        // precisa ser refeita, com o cursor guardado dela.
        set(VTERM_PROP_ALTSCREEN, 0);
        input("\x1b"
              "8");
    }

    const VTermPos position = cursor();
    int last = rows - 1;
    while (last > position.row && row(last).used == 0)
        --last;
    const std::int64_t cursorBefore = historyLines() + position.row;
    for (int r = 0; r <= last; ++r)
        history.push_back(screenLine(r));

    std::int64_t cursorLine = cursorBefore;
    int cursorColumn = position.col;
    if (newCols != cols) {
        std::deque<StoredLine> wrapped;
        std::vector<std::int64_t> moved(history.size()); // linha antiga -> nova
        std::size_t index = 0;
        while (index < history.size()) {
            // Uma linha de verdade: todas as partes que a largura quebrou.
            StoredLine current;
            int column = 0;
            const auto flush = [&](bool more) {
                current.trim();
                current.wrapped = more;
                wrapped.push_back(std::exchange(current, {}));
                column = 0;
            };
            bool more = true;
            std::vector<Cell> cells;
            while (more && index < history.size()) {
                const StoredLine& part = history[index];
                more = part.wrapped && index + 1 < history.size();
                const int count = part.cells();
                const bool hasCursor = static_cast<std::int64_t>(index) == cursorBefore;
                const int cursorCell = hasCursor ? position.col : -1;
                cells.assign(static_cast<std::size_t>(count), Cell{});
                part.expand(cells.data(), count);
                moved[index] = static_cast<std::int64_t>(wrapped.size());
                for (int c = 0; c < count; ++c) {
                    const Cell& cell = cells[static_cast<std::size_t>(c)];
                    if (cell.width == 0) {
                        if (c == cursorCell) {
                            cursorLine = static_cast<std::int64_t>(wrapped.size());
                            cursorColumn = column - 1;
                        }
                        continue;
                    }
                    if (column + cell.width > newCols)
                        flush(true);
                    if (c == 0)
                        moved[index] = static_cast<std::int64_t>(wrapped.size());
                    if (c == cursorCell) {
                        cursorLine = static_cast<std::int64_t>(wrapped.size());
                        cursorColumn = column;
                    }
                    current.append(cell);
                    column += cell.width;
                }
                if (cursorCell >= count) {
                    cursorLine = static_cast<std::int64_t>(wrapped.size());
                    cursorColumn = std::min(newCols - 1, column + cursorCell - count);
                }
                ++index;
            }
            flush(false);
        }
        for (auto& m : marks) {
            const auto old = m.line - dropped;
            if (old >= 0 && old < static_cast<std::int64_t>(moved.size()))
                m.line = dropped + moved[static_cast<std::size_t>(old)];
        }
        if (promptLine) {
            const auto old = *promptLine - dropped;
            if (old >= 0 && old < static_cast<std::int64_t>(moved.size()))
                promptLine = dropped + moved[static_cast<std::size_t>(old)];
        }
        history = std::move(wrapped);
    }

    // As últimas linhas voltam à tela; o cursor sempre fica visível.
    std::int64_t top = std::max<std::int64_t>(0, historyLines() - newRows);
    top = std::min(top, cursorLine);
    rows = newRows;
    cols = newCols;
    primary = blankRows(rows, cols);
    secondary = blankRows(rows, cols);
    for (int r = 0; r < rows && top + r < historyLines(); ++r) {
        auto& target = *primary[static_cast<std::size_t>(r)];
        target.load(history[static_cast<std::size_t>(top + r)]);
        target.continued = top + r > 0 && history[static_cast<std::size_t>(top + r - 1)].wrapped;
    }
    history.resize(static_cast<std::size_t>(std::min(top, historyLines())));

    vterm_set_size(vt, rows, cols);
    for (int r = 0; r < rows; ++r) // o dado é da libvterm, que não oferece como gravá-lo
        const_cast<VTermLineInfo*>(vterm_state_get_lineinfo(state, r))->continuation =
            primary[static_cast<std::size_t>(r)]->continued ? 1 : 0;
    const auto go = [&](int r, int col) {
        input("\x1b[" + std::to_string(std::clamp(r, 0, rows - 1) + 1) + ";" +
              std::to_string(std::clamp(col, 0, cols - 1) + 1) + "H");
    };
    // Como no xterm, as margens de rolagem voltam ao normal. A posição
    // guardada também precisa caber na tela nova: a libvterm não confere, e o
    // servidor poderia usá-la para escrever fora da memória.
    input("\x1b[r");
    go(static_cast<int>(cursorLine - top), cursorColumn);
    input("\x1b"
          "7");
    if (alt) {
        set(VTERM_PROP_ALTSCREEN, 1);
        go(altCursor.row, altCursor.col);
    }
    set(VTERM_PROP_CURSORVISIBLE, visible ? 1 : 0);
    set(VTERM_PROP_CURSORBLINK, blink ? 1 : 0);
    set(VTERM_PROP_CURSORSHAPE, shape == CursorShape::Bar         ? VTERM_PROP_CURSORSHAPE_BAR_LEFT
                                : shape == CursorShape::Underline ? VTERM_PROP_CURSORSHAPE_UNDERLINE
                                                                  : VTERM_PROP_CURSORSHAPE_BLOCK);
    limitHistory();
    output.clear();
}

// --- Interface ------------------------------------------------------------------------------

Terminal::Terminal(int rows, int cols, int scrollback)
    : impl_(std::make_unique<Impl>(std::clamp(rows, kMinRows, kMaxSide), std::clamp(cols, kMinCols, kMaxSide),
                                   std::clamp(scrollback, 0, kMaxScrollback))) {}

Terminal::~Terminal() = default;

TerminalEvents Terminal::feed(std::string_view bytes) {
    TerminalEvents events;
    while (!bytes.empty()) {
        const std::lock_guard lock(impl_->mutex);
        impl_->events = &events;
        const auto part = bytes.substr(0, kFeedChunk);
        impl_->input(impl_->filter.feed(part));
        bytes.remove_prefix(part.size());
        events.reply += impl_->takeOutput();
        impl_->events = nullptr;
        ++impl_->generation;
    }
    return events;
}

void Terminal::resize(int rows, int cols) {
    rows = std::clamp(rows, kMinRows, kMaxSide);
    cols = std::clamp(cols, kMinCols, kMaxSide);
    const std::lock_guard lock(impl_->mutex);
    if (rows == impl_->rows && cols == impl_->cols)
        return;
    impl_->rebuild(rows, cols);
    ++impl_->generation;
}

void Terminal::setScrollback(int lines) {
    const std::lock_guard lock(impl_->mutex);
    impl_->scrollback = std::clamp(lines, 0, kMaxScrollback);
    impl_->limitHistory();
    ++impl_->generation;
}

void Terminal::setAllowClipboardWrite(bool allow) {
    const std::lock_guard lock(impl_->mutex);
    impl_->allowClipboard = allow;
}

void Terminal::clearScrollback() {
    const std::lock_guard lock(impl_->mutex);
    Impl::onClearHistory(impl_.get());
    ++impl_->generation;
}

void Terminal::reset() {
    const std::lock_guard lock(impl_->mutex);
    impl_->alternate = false;
    vterm_state_reset(impl_->state, 1);
    impl_->output.clear();
    impl_->commandStart.reset();
    ++impl_->generation;
}

std::string Terminal::encodeText(std::string_view utf8, std::uint8_t modifiers) {
    std::string out;
    if ((modifiers & Alt) != 0)
        out += '\x1b';
    if ((modifiers & Control) != 0 && utf8.size() == 1) {
        const char c = utf8.front();
        if (c >= 'a' && c <= 'z')
            return out + static_cast<char>(c & 0x1F);
        if (c >= '@' && c <= '_')
            return out + static_cast<char>(c & 0x1F);
        if (c == ' ')
            return out + '\0';
        if (c == '/')
            return out + '\x1f';
        if (c == '?')
            return out + '\x7f';
        if (c >= '2' && c <= '8') // a correspondência do xterm
            return out + std::string_view("\0\x1b\x1c\x1d\x1e\x1f\x7f", 7)[static_cast<std::size_t>(c - '2')];
    }
    return out + std::string(utf8);
}

std::string Terminal::encodeKey(Key key, std::uint8_t modifiers, int number) {
    // Estas a libvterm codificaria como "CSI u" com Shift ou Ctrl, o que os
    // shells não entendem.
    const std::string prefix = (modifiers & Alt) != 0 ? "\x1b" : "";
    switch (key) {
    case Key::Enter:
        return prefix + "\r";
    case Key::Backspace:
        return prefix + ((modifiers & Control) != 0 ? "\x08" : "\x7f");
    case Key::Escape:
        return prefix + "\x1b";
    case Key::Tab:
        return (modifiers & Shift) != 0 ? "\x1b[Z" : prefix + "\t";
    default:
        break;
    }
    const std::lock_guard lock(impl_->mutex);
    int code = VTERM_KEY_NONE;
    switch (key) {
    case Key::Up:
        code = VTERM_KEY_UP;
        break;
    case Key::Down:
        code = VTERM_KEY_DOWN;
        break;
    case Key::Left:
        code = VTERM_KEY_LEFT;
        break;
    case Key::Right:
        code = VTERM_KEY_RIGHT;
        break;
    case Key::Insert:
        code = VTERM_KEY_INS;
        break;
    case Key::Delete:
        code = VTERM_KEY_DEL;
        break;
    case Key::Home:
        code = VTERM_KEY_HOME;
        break;
    case Key::End:
        code = VTERM_KEY_END;
        break;
    case Key::PageUp:
        code = VTERM_KEY_PAGEUP;
        break;
    case Key::PageDown:
        code = VTERM_KEY_PAGEDOWN;
        break;
    case Key::Function:
        if (number < 1 || number > 12)
            return {};
        code = VTERM_KEY_FUNCTION_0 + number;
        break;
    case Key::KeypadEnter:
        code = VTERM_KEY_KP_ENTER;
        break;
    default:
        return {};
    }
    vterm_keyboard_key(impl_->vt, static_cast<VTermKey>(code), static_cast<VTermModifier>(modifiers & 7));
    std::string out = impl_->takeOutput();
    return out == "\n" ? "\r" : out; // Enter do teclado numérico fora do modo de aplicativo
}

std::string Terminal::encodePaste(std::string_view sanitized) {
    const std::lock_guard lock(impl_->mutex);
    vterm_keyboard_start_paste(impl_->vt);
    std::string out = impl_->takeOutput();
    out += sanitized;
    vterm_keyboard_end_paste(impl_->vt);
    out += impl_->takeOutput();
    return out;
}

std::string Terminal::encodeMouseButton(int row, int column, int button, bool pressed,
                                        std::uint8_t modifiers) {
    const std::lock_guard lock(impl_->mutex);
    if (impl_->mouse == VTERM_PROP_MOUSE_NONE)
        return {};
    const auto mod = static_cast<VTermModifier>(modifiers & 7);
    vterm_mouse_move(impl_->vt, std::clamp(row, 0, impl_->rows - 1), std::clamp(column, 0, impl_->cols - 1),
                     mod);
    vterm_mouse_button(impl_->vt, button, pressed, mod);
    return impl_->takeOutput();
}

std::string Terminal::encodeMouseMove(int row, int column, std::uint8_t modifiers) {
    const std::lock_guard lock(impl_->mutex);
    if (impl_->mouse == VTERM_PROP_MOUSE_NONE)
        return {};
    vterm_mouse_move(impl_->vt, std::clamp(row, 0, impl_->rows - 1), std::clamp(column, 0, impl_->cols - 1),
                     static_cast<VTermModifier>(modifiers & 7));
    return impl_->takeOutput();
}

std::string Terminal::encodeFocus(bool focused) {
    const std::lock_guard lock(impl_->mutex);
    if (focused)
        vterm_state_focus_in(impl_->state);
    else
        vterm_state_focus_out(impl_->state);
    return impl_->takeOutput();
}

bool Terminal::mouseWanted() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->mouse != VTERM_PROP_MOUSE_NONE;
}

bool Terminal::alternateScreen() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->alternate;
}

std::uint64_t Terminal::generation() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->generation;
}

int Terminal::rows() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->rows;
}

int Terminal::cols() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->cols;
}

Frame Terminal::frame(std::int64_t linesBack) const {
    const std::lock_guard lock(impl_->mutex);
    const auto& i = *impl_;
    Frame f;
    f.rows = i.rows;
    f.cols = i.cols;
    f.totalLines = i.historyLines() + i.rows;
    f.oldestLine = i.dropped;
    f.firstLine = i.screenTop() - std::clamp<std::int64_t>(linesBack, 0, i.historyLines());
    f.generation = i.generation;
    f.cells.resize(static_cast<std::size_t>(i.rows) * static_cast<std::size_t>(i.cols));
    for (int row = 0; row < i.rows; ++row) {
        Cell* out = f.cells.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(i.cols);
        const std::int64_t line = f.firstLine + row;
        if (line < i.screenTop())
            i.history[static_cast<std::size_t>(line - i.dropped)].expand(out, i.cols);
        else
            i.row(static_cast<int>(line - i.screenTop())).store(false).expand(out, i.cols);
    }
    const VTermPos p = i.cursor();
    f.cursor = {i.screenTop() + p.row, p.col};
    f.cursorVisible = i.cursorVisible;
    f.cursorBlink = i.cursorBlink;
    f.cursorShape = i.cursorShape;
    f.reverseScreen = i.reverse;
    return f;
}

namespace {

// Texto das células [from, to) de uma linha; em branco vira espaço.
std::u32string cellsText(const StoredLine& line, int from, int to) {
    std::u32string out;
    int column = 0;
    bool included = false;
    for (const char32_t c : line.text) {
        if ((c & StoredLine::kCombining) != 0) {
            if (included)
                out += c & ~StoredLine::kCombining;
            continue;
        }
        const int width = (c & StoredLine::kWide) != 0 ? 2 : 1;
        included = column + width > from && column < to;
        if (included) {
            const char32_t ch = c & ~StoredLine::kWide;
            out += ch == 0 ? U' ' : ch;
        }
        column += width;
    }
    return out;
}

void trimRight(std::u32string& text) {
    while (!text.empty() && text.back() == U' ')
        text.pop_back();
}

} // namespace

std::string Terminal::lineText(std::int64_t line) const {
    const std::lock_guard lock(impl_->mutex);
    const auto l = impl_->line(line);
    if (!l)
        return {};
    auto text = cellsText(*l, 0, INT32_MAX);
    trimRight(text);
    return toUtf8(text);
}

std::string Terminal::cursorLineText() const {
    const std::lock_guard lock(impl_->mutex);
    return toUtf8(cellsText(impl_->screenLine(impl_->cursor().row), 0, INT32_MAX));
}

Terminal::LogicalLine Terminal::logicalLine(std::int64_t line) const {
    const std::lock_guard lock(impl_->mutex);
    LogicalLine out;
    const auto& i = *impl_;
    if (line < i.dropped || line >= i.screenTop() + i.rows)
        return out;
    constexpr std::int64_t kMaxParts = 2000; // um arquivo sem quebras não trava a interface
    std::int64_t first = line;
    while (first > i.dropped && line - first < kMaxParts) {
        const auto before = i.line(first - 1);
        if (!before || !before->wrapped)
            break;
        --first;
    }
    out.firstLine = first;
    for (std::int64_t at = first; at - first < 2 * kMaxParts; ++at) {
        const auto part = i.line(at);
        if (!part)
            break;
        int column = 0;
        for (const char32_t c : part->text) {
            if ((c & StoredLine::kCombining) != 0) {
                out.text += c & ~StoredLine::kCombining;
                out.positions.push_back({at, std::max(0, column - 1)});
                continue;
            }
            const char32_t ch = c & ~StoredLine::kWide;
            out.text += ch == 0 ? U' ' : ch;
            out.positions.push_back({at, column});
            column += (c & StoredLine::kWide) != 0 ? 2 : 1;
        }
        if (!part->wrapped)
            break;
    }
    return out;
}

std::pair<std::int64_t, std::int64_t> Terminal::lineRange() const {
    const std::lock_guard lock(impl_->mutex);
    return {impl_->dropped, impl_->screenTop() + impl_->rows - 1};
}

std::pair<Position, Position> Terminal::selectionBounds(const Selection& s) const {
    Position from = std::min(s.anchor, s.head);
    Position to = std::max(s.anchor, s.head);
    if (s.mode == SelectionMode::Column) {
        from = {std::min(s.anchor.line, s.head.line), std::min(s.anchor.column, s.head.column)};
        to = {std::max(s.anchor.line, s.head.line), std::max(s.anchor.column, s.head.column)};
        return {from, to};
    }
    if (s.mode == SelectionMode::Character)
        return {from, to};
    const auto first = logicalLine(from.line);
    const auto last = to.line == from.line ? first : logicalLine(to.line);
    if (s.mode == SelectionMode::Line) {
        from = {first.firstLine, 0};
        const std::int64_t end = last.positions.empty() ? to.line : last.positions.back().line;
        to = {std::max(to.line, end), INT32_MAX};
        return {from, to};
    }
    const auto indexOf = [](const LogicalLine& l, const Position& p) -> std::size_t {
        const auto it = std::upper_bound(l.positions.begin(), l.positions.end(), p);
        return it == l.positions.begin() ? 0 : static_cast<std::size_t>(it - l.positions.begin()) - 1;
    };
    const auto inside = [](const LogicalLine& l, const Position& p) {
        return !l.positions.empty() &&
               !(p.line == l.positions.back().line && p.column > l.positions.back().column + 1);
    };
    if (inside(first, from)) {
        std::size_t at = indexOf(first, from);
        while (wordChar(first.text[at]) && at > 0 && wordChar(first.text[at - 1]))
            --at;
        from = first.positions[at];
    }
    if (inside(last, to)) {
        std::size_t at = indexOf(last, to);
        while (wordChar(last.text[at]) && at + 1 < last.text.size() && wordChar(last.text[at + 1]))
            ++at;
        to = last.positions[at];
    }
    return {from, to};
}

std::string Terminal::selectedText(const Selection& s) const {
    const auto [from, to] = selectionBounds(s);
    const std::lock_guard lock(impl_->mutex);
    const auto& i = *impl_;
    std::u32string out;
    const std::int64_t last = std::min(to.line, i.screenTop() + i.rows - 1);
    for (std::int64_t l = std::max(from.line, i.dropped); l <= last; ++l) {
        const auto line = i.line(l);
        if (!line)
            break;
        const bool column = s.mode == SelectionMode::Column;
        const int start = column || l == from.line ? from.column : 0;
        const int end =
            column || l == to.line ? (to.column == INT32_MAX ? INT32_MAX : to.column + 1) : INT32_MAX;
        auto text = cellsText(*line, start, end);
        const bool joins = !column && line->wrapped && l < last;
        if (!joins)
            trimRight(text);
        out += text;
        if (!joins && l < last)
            out += U'\n';
    }
    return toUtf8(out);
}

std::string Terminal::allText() const {
    const auto [first, last] = lineRange();
    std::string text = selectedText({{first, 0}, {last, INT32_MAX - 1}, SelectionMode::Character});
    while (!text.empty() && text.back() == '\n')
        text.pop_back();
    return text.empty() ? text : text + "\n";
}

std::vector<CommandMark> Terminal::marks() const {
    const std::lock_guard lock(impl_->mutex);
    return {impl_->marks.begin(), impl_->marks.end()};
}

} // namespace zenor::terminal
