#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct VTerm;

namespace zenor::terminal {

// Cor de uma célula: a do esquema (padrão), uma das 256 da paleta ou 24 bits.
// Quem desenha resolve, e trocar o esquema vale também para o histórico.
using Color = std::uint32_t;
inline constexpr Color kDefaultColor = 0;
inline constexpr Color kPaletteFlag = 0x01000000;
inline constexpr Color kRgbFlag = 0x02000000;

struct Style {
    enum Flag : std::uint16_t {
        Bold = 1,
        Italic = 2,
        Underline = 4,
        DoubleUnderline = 8,
        CurlyUnderline = 16,
        Blink = 32,
        Reverse = 64,
        Conceal = 128,
        Strike = 256,
    };
    Color foreground = kDefaultColor;
    Color background = kDefaultColor;
    std::uint16_t flags = 0;
    bool operator==(const Style&) const = default;
};

struct Cell {
    std::array<char32_t, 6> chars{}; // vazio = célula em branco
    std::uint8_t width = 1;          // 2 = largo; 0 = segunda metade de um largo
    Style style;
};

// Uma linha guardada em pouco espaço (NFR-19): só os caracteres, e o estilo
// por trechos.
struct StoredLine {
    static constexpr char32_t kWide = 0x40000000;
    static constexpr char32_t kCombining = 0x80000000;
    struct Run {
        std::uint32_t cells = 0;
        Style style;
    };
    std::u32string text; // 0 = célula em branco
    std::vector<Run> runs;
    bool wrapped = false; // continua na linha seguinte

    void append(const Cell& cell);
    void trim(); // tira o vazio do fim
    [[nodiscard]] int cells() const;
    // Preenche 'count' células a partir do começo da linha.
    void expand(Cell* out, int count) const;
};

struct Position {
    std::int64_t line = 0; // número absoluto: não muda quando o texto rola
    int column = 0;
    auto operator<=>(const Position&) const = default;
};

enum class SelectionMode : std::uint8_t { Character, Word, Line, Column };
struct Selection {
    Position anchor;
    Position head;
    SelectionMode mode = SelectionMode::Character;
    bool operator==(const Selection&) const = default;
};

enum class CursorShape : std::uint8_t { Block, Underline, Bar };

// O que desenhar, copiado de uma vez: a interface nunca segura a trava da
// conexão enquanto pinta.
struct Frame {
    int rows = 0;
    int cols = 0;
    std::int64_t firstLine = 0; // absoluta, da primeira linha mostrada
    std::vector<Cell> cells;    // rows × cols
    Position cursor;
    bool cursorVisible = true;
    bool cursorBlink = true;
    CursorShape cursorShape = CursorShape::Block;
    bool reverseScreen = false;
    std::int64_t totalLines = 0; // histórico mais tela
    std::int64_t oldestLine = 0;
    std::uint64_t generation = 0;
};

// O que aconteceu durante um feed().
struct TerminalEvents {
    std::string reply; // a enviar ao servidor
    std::optional<std::string> title;
    std::optional<std::string> directory; // OSC 7
    std::optional<std::string> directoryHost;
    std::optional<std::string> clipboard; // OSC 52, só quando permitido
    bool bell = false;
    bool shellIntegration = false; // o shell mandou OSC 133
    struct Finished {
        bool known = false; // o shell informou o código
        int status = 0;
        std::chrono::milliseconds duration{0};
    };
    std::vector<Finished> finished;
};

struct CommandMark {
    std::int64_t line = 0; // a do prompt
    bool finished = false;
    bool known = false;
    int status = 0;
};

enum class Key : std::uint8_t {
    Enter,
    Tab,
    Backspace,
    Escape,
    Up,
    Down,
    Left,
    Right,
    Insert,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    Function, // com 'number' 1 a 12
    KeypadEnter,
};
enum Modifier : std::uint8_t { NoModifier = 0, Shift = 1, Alt = 2, Control = 4 };

// Emulador de terminal (PRD SSH, 7.2) sobre a libvterm. Seguro entre a
// thread da conexão, que alimenta, e a da interface, que desenha e digita.
class Terminal {
  public:
    static constexpr int kMaxScrollback = 1000000;

    Terminal(int rows, int cols, int scrollback = 10000);
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    [[nodiscard]] TerminalEvents feed(std::string_view bytes);
    void resize(int rows, int cols);
    void setScrollback(int lines);
    void setAllowClipboardWrite(bool allow);
    void clearScrollback();
    void reset(); // volta o terminal ao estado inicial, sem apagar o histórico

    // Bytes a enviar ao servidor.
    [[nodiscard]] std::string encodeText(std::string_view utf8, std::uint8_t modifiers);
    [[nodiscard]] std::string encodeKey(Key key, std::uint8_t modifiers, int number = 0);
    [[nodiscard]] std::string encodePaste(std::string_view sanitized);
    // button: 1 a 3, 4 e 5 = roda. Vazio quando o programa não pediu o mouse.
    [[nodiscard]] std::string encodeMouseButton(int row, int column, int button, bool pressed,
                                                std::uint8_t modifiers);
    [[nodiscard]] std::string encodeMouseMove(int row, int column, std::uint8_t modifiers);
    [[nodiscard]] std::string encodeFocus(bool focused);

    [[nodiscard]] bool mouseWanted() const;
    [[nodiscard]] bool alternateScreen() const;
    [[nodiscard]] std::uint64_t generation() const;
    [[nodiscard]] int rows() const;
    [[nodiscard]] int cols() const;

    // linesBack: quantas linhas acima do fim (0 = a tela atual).
    [[nodiscard]] Frame frame(std::int64_t linesBack = 0) const;

    // Texto da linha absoluta, sem espaços no fim.
    [[nodiscard]] std::string lineText(std::int64_t line) const;
    [[nodiscard]] std::string cursorLineText() const;
    struct LogicalLine {
        std::int64_t firstLine = 0;
        std::u32string text;
        std::vector<Position> positions; // de cada caractere
    };
    // As linhas quebradas pela largura, juntas, que contêm 'line'.
    [[nodiscard]] LogicalLine logicalLine(std::int64_t line) const;
    [[nodiscard]] std::pair<std::int64_t, std::int64_t> lineRange() const; // [primeira, última]

    // Ajusta à palavra ou à linha, conforme o modo.
    [[nodiscard]] std::pair<Position, Position> selectionBounds(const Selection& selection) const;
    [[nodiscard]] std::string selectedText(const Selection& selection) const;
    [[nodiscard]] std::string allText() const;

    [[nodiscard]] std::vector<CommandMark> marks() const;

    struct Impl; // as funções da libvterm precisam enxergar

  private:
    std::unique_ptr<Impl> impl_;
};

} // namespace zenor::terminal
