// Emulador de terminal: tela, histórico, redimensionamento, seleção e o que o
// servidor não pode fazer (PRD SSH, 7.2 e NFR-16).
#include "ssh/Toolbox.h"
#include "terminal/SequenceFilter.h"
#include "terminal/Terminal.h"
#include "terminal/TerminalText.h"
#include "ztest.h"

#include <cstdlib>
#include <random>

using namespace zenor::terminal;

static std::string screenRow(const Terminal& t, int row) {
    return t.lineText(t.frame().firstLine + row);
}

ZTEST(texto_cores_e_cursor) {
    Terminal t(5, 20);
    (void)t.feed("ol\xC3\xA1 \x1b[1;31mvermelho\x1b[0m\r\n\x1b[38;2;1;2;3mrgb");
    ZCHECK_EQ(screenRow(t, 0), std::string("ol\xC3\xA1 vermelho"));
    const Frame f = t.frame();
    ZCHECK_EQ(f.cells[4].style.foreground, kPaletteFlag | 1U);
    ZCHECK(f.cells[4].style.flags == Style::Bold);
    ZCHECK_EQ(f.cells[0].style.foreground, kDefaultColor);
    ZCHECK_EQ(f.cells[20].style.foreground, kRgbFlag | 0x010203U);
    ZCHECK_EQ(f.cursor.line, std::int64_t{1});
    ZCHECK_EQ(f.cursor.column, 3);
}

ZTEST(largos_e_combinados) {
    Terminal t(3, 20);
    (void)t.feed("\xE6\xBC\xA2x\xF0\x9F\x98\x80y e\xCC\x81z");
    const Frame f = t.frame();
    ZCHECK_EQ(int(f.cells[0].width), 2);
    ZCHECK_EQ(int(f.cells[1].width), 0);
    ZCHECK(f.cells[2].chars[0] == U'x');
    ZCHECK_EQ(int(f.cells[3].width), 2);
    ZCHECK(f.cells[7].chars[0] == U'e' && f.cells[7].chars[1] == 0x301);
    ZCHECK_EQ(screenRow(t, 0), std::string("\xE6\xBC\xA2x\xF0\x9F\x98\x80y e\xCC\x81z"));
}

ZTEST(historico_com_limite) {
    Terminal t(4, 10, 50);
    for (int i = 0; i < 100; ++i)
        (void)t.feed("linha" + std::to_string(i) + "\r\n");
    const auto [first, last] = t.lineRange();
    ZCHECK_EQ(last - first + 1, std::int64_t{54});
    ZCHECK_EQ(t.lineText(first), std::string("linha47"));
    const Frame f = t.frame(10);
    ZCHECK_EQ(t.lineText(f.firstLine), std::string("linha87"));
    ZCHECK(f.cells[0].chars[0] == U'l');
    (void)t.feed("\x1b[3J");
    ZCHECK_EQ(t.lineRange().first, t.frame().firstLine);
}

ZTEST(tela_alternativa_nao_vai_para_o_historico) {
    Terminal t(4, 20);
    (void)t.feed("antes\r\n\x1b[?1049h\x1b[Hvim\r\n\n\n\n\n\n");
    ZCHECK(t.alternateScreen());
    ZCHECK_EQ(t.frame().totalLines, std::int64_t{4});
    (void)t.feed("\x1b[?1049l");
    ZCHECK(!t.alternateScreen());
    ZCHECK_EQ(screenRow(t, 0), std::string("antes"));
}

ZTEST(redimensionar_refaz_a_quebra) {
    Terminal t(4, 20);
    const std::string longLine = "abcdefghijklmnopqrstuvwxyz0123456789";
    (void)t.feed("um\r\n" + longLine + "\r\n$ ");
    t.resize(4, 40);
    ZCHECK_EQ(screenRow(t, 0), std::string("um"));
    ZCHECK_EQ(screenRow(t, 1), longLine);
    ZCHECK_EQ(screenRow(t, 2), std::string("$"));
    ZCHECK_EQ(t.frame().cursor.column, 2);
    ZCHECK_EQ(t.frame().cursor.line - t.frame().firstLine, std::int64_t{2});
    (void)t.feed("ls");
    ZCHECK_EQ(screenRow(t, 2), std::string("$ ls"));
    t.resize(4, 10);
    // Seis linhas em quatro: as primeiras foram para o histórico.
    ZCHECK_EQ(screenRow(t, 3), std::string("$ ls"));
    ZCHECK_EQ(screenRow(t, 2), std::string("uvwxyz0123456789").substr(10));
    t.resize(10, 40);
    ZCHECK_EQ(screenRow(t, 0), std::string("um"));
    ZCHECK_EQ(screenRow(t, 1), longLine);
    ZCHECK_EQ(screenRow(t, 2), std::string("$ ls"));
}

ZTEST(redimensionar_com_programa_em_tela_cheia) {
    Terminal t(6, 20);
    (void)t.feed("prompt$ vim\r\n\x1b[31m\x1b[?1049h\x1b[2J\x1b[Htela");
    t.resize(3, 12);
    ZCHECK(t.alternateScreen());
    (void)t.feed("\x1b[?1049l$ ");
    ZCHECK_EQ(screenRow(t, 0), std::string("prompt$ vim"));
    ZCHECK_EQ(screenRow(t, 1), std::string("$"));
    // A cor em uso antes do vim continua valendo.
    ZCHECK_EQ(t.frame().cells[12].style.foreground, kPaletteFlag | 1U);
}

ZTEST(redimensionar_preserva_cores_e_caneta) {
    Terminal t(3, 10);
    (void)t.feed("\x1b[44mazul\x1b[32m");
    t.resize(5, 30);
    ZCHECK_EQ(t.frame().cells[0].style.background, kPaletteFlag | 4U);
    ZCHECK_EQ(t.frame().cells[6].style.background, kDefaultColor);
    (void)t.feed("X");
    ZCHECK_EQ(t.frame().cells[4].style.foreground, kPaletteFlag | 2U);
    ZCHECK_EQ(t.frame().cells[4].style.background, kPaletteFlag | 4U);
}

// A libvterm 0.3.3 aborta ao refazer a quebra de uma linha que ocupa a tela.
ZTEST(linha_enorme_em_tela_pequena) {
    Terminal t(5, 40);
    (void)t.feed(std::string(1000, 'x'));
    t.resize(2, 4);
    t.resize(50, 200);
    ZCHECK_EQ(t.allText(), std::string(1000, 'x') + "\n");
}

ZTEST(selecao) {
    Terminal t(5, 20);
    (void)t.feed("ver /etc/hosts agora\r\nabcdefghijklmnopqrstuvwxyz\r\nfim");
    const auto top = t.frame().firstLine;
    ZCHECK_EQ(t.selectedText({{top, 6}, {top, 6}, SelectionMode::Word}), std::string("/etc/hosts"));
    ZCHECK_EQ(t.selectedText({{top + 1, 3}, {top + 1, 3}, SelectionMode::Line}),
              std::string("abcdefghijklmnopqrstuvwxyz"));
    ZCHECK_EQ(t.selectedText({{top + 2, 2}, {top, 16}, SelectionMode::Character}),
              std::string("gora\nabcdefghijklmnopqrstuvw"));
    ZCHECK_EQ(t.selectedText({{top, 2}, {top + 1, 0}, SelectionMode::Column}), std::string("ver\nabc"));
    ZCHECK_EQ(t.allText(), std::string("ver /etc/hosts agora\nabcdefghijklmnopqrstuvwxyz\nfim\n"));
}

ZTEST(teclas) {
    Terminal t(5, 20);
    ZCHECK_EQ(t.encodeText("c", Control), std::string("\x03"));
    ZCHECK_EQ(t.encodeText("i", Control), std::string("\t"));
    ZCHECK_EQ(t.encodeText(" ", Control), std::string(1, '\0'));
    ZCHECK_EQ(t.encodeText("\xC3\xA7", NoModifier), std::string("\xC3\xA7"));
    ZCHECK_EQ(t.encodeText("b", Alt), std::string("\x1b"
                                                  "b"));
    ZCHECK_EQ(t.encodeKey(Key::Up, NoModifier), std::string("\x1b[A"));
    ZCHECK_EQ(t.encodeKey(Key::Left, Control), std::string("\x1b[1;5D"));
    ZCHECK_EQ(t.encodeKey(Key::Enter, Shift), std::string("\r"));
    ZCHECK_EQ(t.encodeKey(Key::Backspace, NoModifier), std::string("\x7f"));
    ZCHECK_EQ(t.encodeKey(Key::Function, NoModifier, 5), std::string("\x1b[15~"));
    ZCHECK_EQ(t.encodeKey(Key::KeypadEnter, NoModifier), std::string("\r"));
    (void)t.feed("\x1b[?1h");
    ZCHECK_EQ(t.encodeKey(Key::Up, NoModifier), std::string("\x1bOA"));
    ZCHECK_EQ(t.encodePaste("a"), std::string("a"));
    (void)t.feed("\x1b[?2004h");
    ZCHECK_EQ(t.encodePaste("a"), std::string("\x1b[200~a\x1b[201~"));
    ZCHECK(t.encodeMouseButton(1, 1, 1, true, 0).empty());
    (void)t.feed("\x1b[?1000h\x1b[?1006h");
    ZCHECK(t.mouseWanted());
    ZCHECK_EQ(t.encodeMouseButton(1, 2, 1, true, 0), std::string("\x1b[<0;3;2M"));
}

ZTEST(servidor_nao_le_nada_daqui) {
    Terminal t(5, 20);
    t.setAllowClipboardWrite(true);
    // Leitura da área de transferência, título e ícone da janela.
    auto e = t.feed("\x1b]52;c;?\x07\x1b[21t\x1b[20t\x1b]0;ti\x01tulo\x07");
    ZCHECK(e.reply.empty());
    ZCHECK(!e.clipboard);
    e = t.feed("\x1b]2;t\xE2\x80\xAEx\x07");
    ZCHECK(e.title && *e.title == "tx");
    // Escrita: só com a opção ligada.
    e = t.feed("\x1b]52;c;b2zDoQ==\x07");
    ZCHECK(e.clipboard && *e.clipboard == "ol\xC3\xA1");
    t.setAllowClipboardWrite(false);
    e = t.feed("\x1b]52;c;b2zDoQ==\x07");
    ZCHECK(!e.clipboard);
    // Uma pergunta comum é respondida.
    ZCHECK(!t.feed("\x1b[c").reply.empty());
}

ZTEST(pasta_e_comandos) {
    Terminal t(10, 40);
    auto e = t.feed("\x1b]7;file://srv/var/log%20x\x1b\\");
    ZCHECK(e.directory && *e.directory == "/var/log x");
    ZCHECK(e.directoryHost && *e.directoryHost == "srv");
    e = t.feed("\x1b]133;D;0\x07$ false\r\n\x1b]133;C\x07");
    ZCHECK(e.shellIntegration);
    ZCHECK(e.finished.empty()); // nenhum comando tinha começado
    e = t.feed("erro\r\n\x1b]133;D;1\x07$ ");
    ZCHECK_EQ(e.finished.size(), std::size_t{1});
    ZCHECK(e.finished[0].known && e.finished[0].status == 1);
    const auto marks = t.marks();
    ZCHECK_EQ(marks.size(), std::size_t{1});
    ZCHECK_EQ(marks[0].line, std::int64_t{0});
    ZCHECK(marks[0].finished && marks[0].status == 1);
    t.resize(10, 60);
    ZCHECK_EQ(t.marks()[0].line, std::int64_t{0});
}

ZTEST(links) {
    const auto web = linkAt(U"veja (https://exemplo.com/a_(b)). Fim", 10);
    ZCHECK(web && web->target == "https://exemplo.com/a_(b)");
    ZCHECK(!linkAt(U"veja (https://exemplo.com)", 1));
    const auto path = linkAt(U"erro em /var/log/syslog:12: nada", 12);
    ZCHECK(path && path->kind == TextLink::Kind::Path && path->target == "/var/log/syslog");
    ZCHECK(!linkAt(U"javascript:alert(1)", 3));
    ZCHECK(!linkAt(U"file:///etc/passwd", 3));
}

ZTEST(texto_puro_e_senha) {
    PlainTextFilter f;
    std::string plain = f.feed("a\x1b[3");
    plain += f.feed("1mb\x1b]0;titulo\x07"
                    "c\r\n");
    ZCHECK_EQ(plain, std::string("abc\n"));
    ZCHECK(looksLikePasswordPrompt("[sudo] senha para ana: "));
    ZCHECK(looksLikePasswordPrompt("ana@srv's password:"));
    ZCHECK(!looksLikePasswordPrompt("ana@srv:~$ "));
    const auto c = CharsetConverter::create("ISO-8859-1");
    ZCHECK(c != nullptr);
    ZCHECK_EQ(c->toUtf8("ol\xE1"), std::string("ol\xC3\xA1"));
    ZCHECK_EQ(c->fromUtf8("ol\xC3\xA1\xE6\xBC\xA2!"), std::string("ol\xE1?!"));
    ZCHECK(CharsetConverter::create("nao-existe") == nullptr);
    ZCHECK(toUtf32("\xC3\x28") == U"�(");
}

ZTEST(filtro_de_sequencias) {
    SequenceFilter f;
    const std::string many = "\x1b[1;2;3;4;38;2;10;20;30;48;5;9;7;9;3;1;38;5;200m";
    ZCHECK_EQ(f.feed(many), std::string("\x1b[1;2;3;4;38;2;10;20;30;48;5;9;7;9;3m\x1b[1;38;5;200m"));
    ZCHECK_EQ(f.feed("\x1b[m"), std::string("\x1b[m"));
    ZCHECK_EQ(f.feed("\x1b[;5H"), std::string("\x1b[;5H"));
    ZCHECK_EQ(f.feed("\x1b[4:3m\x1b[38:2::1:2:3m"), std::string("\x1b[4:3m\x1b[38:2::1:2:3m"));
    ZCHECK_EQ(f.feed("\xC3\xA9\x1b[3b"), std::string("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"));
    ZCHECK_EQ(f.feed("a\x1b[99999999999A"), std::string("a\x1b[9999A"));
    ZCHECK_EQ(f.feed("\x1b[?1049;69;25h"), std::string("\x1b[?1049h\x1b[?25h"));
    ZCHECK_EQ(f.feed("\x1b#6\x1b(0\x1b G"), std::string("\x1b(0"));
    ZCHECK_EQ(f.feed("\xC2\x9B"
                     "a\xC2"),
              std::string("a")); // C1 em UTF-8
    ZCHECK_EQ(f.feed("\x9B\xE6\xBC"), std::string());
    ZCHECK_EQ(f.feed("\xA2\xE6\x1b[m"), std::string("\xE6\xBC\xA2\xEF\xBF\xBD\x1b[m"));
    std::string cut = f.feed("x\x1b]0;ti");
    ZCHECK_EQ(cut, std::string("x"));
    ZCHECK_EQ(f.feed("tulo\x07y"), std::string("\x1b]0;titulo\x1b\\y"));
    ZCHECK_EQ(f.feed("\x1b]4;1;?\x07\x1bPq#0\x1b\\\x1b_x\x1b\\z"), std::string("z"));
}

// Bytes e tamanhos quaisquer não derrubam o programa (NFR-16). A semente é
// fixa para uma falha se repetir; o CI roda também com sanitizers, com mais
// rodadas (ZENOR_FUZZ_ROUNDS, ZENOR_FUZZ_SEED).
ZTEST(entrada_aleatoria) {
    const auto number = [](const char* name, int fallback) {
        const char* v = std::getenv(name);
        return v != nullptr ? std::atoi(v) : fallback;
    };
    std::mt19937 rng(static_cast<unsigned>(number("ZENOR_FUZZ_SEED", 20260)));
    const int rounds = number("ZENOR_FUZZ_ROUNDS", 60);
    const std::vector<std::string> pieces = {"\x1b[",
                                             "\x1b]",
                                             "\x1bP",
                                             "\x1b\\",
                                             "\x07",
                                             ";",
                                             "?",
                                             "1049h",
                                             "1049l",
                                             "6n",
                                             "c",
                                             "r",
                                             "2J",
                                             "3J",
                                             "H",
                                             "A",
                                             "999999999",
                                             "0",
                                             "7",
                                             "L",
                                             "M",
                                             "@",
                                             "P",
                                             "X",
                                             "S",
                                             "T",
                                             "38;5;200m",
                                             "38:2::1:2:3m",
                                             "\x1b"
                                             "7",
                                             "\x1b"
                                             "8",
                                             "\x1b#8",
                                             "\x1b#6",
                                             "\x1b#3",
                                             "\x1b"
                                             "c",
                                             "\x1b(0",
                                             "\r\n",
                                             "\n\n\n",
                                             "\t",
                                             "\b",
                                             "\xE6\xBC\xA2",
                                             "\xCC\x81",
                                             "\xF0\x9F\x98\x80",
                                             "\xC3",
                                             "52;c;",
                                             "133;C",
                                             "133;D;0",
                                             "7;file://h/%",
                                             "texto comprido que quebra a linha varias vezes ",
                                             "\x1b[?69h",
                                             "5;10s",
                                             "\x1b[4h",
                                             "\x1b[?6h",
                                             "\x0e",
                                             "\x0f",
                                             "\x9b"};
    for (int round = 0; round < rounds; ++round) {
        Terminal t(1 + int(rng() % 40), 1 + int(rng() % 90), int(rng() % 60));
        t.setAllowClipboardWrite(true);
        for (int i = 0; i < 400; ++i) {
            std::string in;
            for (int k = int(rng() % 12); k >= 0; --k) {
                if (rng() % 5 == 0)
                    in += static_cast<char>(rng() % 256);
                else
                    in += pieces[rng() % pieces.size()];
            }
            (void)t.feed(in);
            if (rng() % 6 == 0)
                t.resize(1 + int(rng() % 40), 1 + int(rng() % 90));
            if (rng() % 8 == 0) {
                const auto f = t.frame(std::int64_t(rng() % 70));
                const std::int64_t l = f.firstLine + std::int64_t(rng() % 40) - 5;
                const auto mode = static_cast<SelectionMode>(rng() % 4);
                (void)t.selectedText(
                    {{l, int(rng() % 100)}, {l + std::int64_t(rng() % 9), int(rng() % 100)}, mode});
                (void)t.logicalLine(l);
                (void)t.encodeMouseButton(int(rng() % 50), int(rng() % 100), 1 + int(rng() % 5),
                                          rng() % 2 == 0, 0);
            }
        }
    }
    ZCHECK(true);
}

ZTEST_MAIN()
