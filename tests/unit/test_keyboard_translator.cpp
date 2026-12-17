// Teclado e mouse no estilo do MSTSC (PRD TEC-02, TEC-03, TEC-05, TEC-06, MOU-04).
#include "ztest.h"

#include "input/KeyboardLayouts.h"
#include "input/KeyboardMapper.h"
#include "input/KeyboardTranslator.h"
#include "input/PointerEncoding.h"

#include <algorithm>

using namespace zenor::input;

namespace {

// Keycodes evdev usados nos testes.
constexpr std::uint32_t LCTRL = 29, LALT = 56, LSHIFT = 42, A = 30, TAB = 15, HOME = 102, END = 107,
                        PGUP = 104, PGDN = 109, INSERT = 110, DEL = 111, PAUSE = 119, KPMINUS = 74,
                        KPPLUS = 78, SYSRQ = 99, RALT = 100;

RemoteKeyEvent down(std::uint16_t code, bool ext = false) {
    return {RemoteKeyEvent::Kind::Scancode, {code, ext}, true};
}
RemoteKeyEvent up(std::uint16_t code, bool ext = false) {
    return {RemoteKeyEvent::Kind::Scancode, {code, ext}, false};
}

TranslationResult press(KeyboardTranslator& t, std::uint32_t k, bool repeat = false) {
    return t.process({k, true, repeat});
}
TranslationResult release(KeyboardTranslator& t, std::uint32_t k, bool repeat = false) {
    return t.process({k, false, repeat});
}

// Simula o servidor: aplica eventos e devolve o conjunto pressionado.
struct Server {
    std::vector<RdpScancode> downKeys;
    void apply(const std::vector<RemoteKeyEvent>& evs) {
        for (const auto& e : evs) {
            if (e.kind != RemoteKeyEvent::Kind::Scancode)
                continue;
            if (e.down) {
                if (std::find(downKeys.begin(), downKeys.end(), e.code) == downKeys.end())
                    downKeys.push_back(e.code);
            } else {
                std::erase(downKeys, e.code);
            }
        }
    }
};

} // namespace

ZTEST(teclas_normais_e_modificadores) {
    KeyboardTranslator t;
    auto r = press(t, A);
    ZCHECK((r.events == std::vector{down(0x1E)}));
    r = release(t, A);
    ZCHECK((r.events == std::vector{up(0x1E)}));
    ZCHECK_EQ(t.remoteKeysDown(), 0u);
}

ZTEST(ctrl_alt_end_envia_ctrl_alt_del_em_qualquer_ordem_de_soltura) {
    KeyboardTranslator t;
    Server s;
    s.apply(press(t, LCTRL).events);
    s.apply(press(t, LALT).events);
    const auto r = press(t, END);
    ZCHECK((r.events == std::vector{down(0x53, true), up(0x53, true)}));
    s.apply(r.events);
    // Soltar Ctrl antes de End (o defeito antigo deixava Delete preso).
    s.apply(release(t, LCTRL).events);
    const auto endUp = release(t, END);
    ZCHECK(endUp.events.empty());
    s.apply(release(t, LALT).events);
    ZCHECK(s.downKeys.empty());
    // Digitar "a" depois só escreve "a".
    ZCHECK((press(t, A).events == std::vector{down(0x1E)}));
}

ZTEST(alt_page_up_down_insert) {
    KeyboardTranslator t;
    Server s;
    s.apply(press(t, LALT).events);
    auto r = press(t, PGUP);
    ZCHECK((r.events == std::vector{down(0x0F), up(0x0F)})); // Tab com Alt pressionado
    // Repetição avança na lista de programas.
    r = press(t, PGUP, true);
    ZCHECK((r.events == std::vector{down(0x0F), up(0x0F)}));
    ZCHECK(release(t, PGUP).events.empty());
    r = press(t, PGDN);
    ZCHECK((r.events == std::vector{down(0x2A), down(0x0F), up(0x0F), up(0x2A)}));
    release(t, PGDN);
    r = press(t, INSERT);
    ZCHECK((r.events == std::vector{down(0x01), up(0x01)}));
    release(t, INSERT);
    s.apply(release(t, LALT).events);
    ZCHECK(s.downKeys.empty());
}

ZTEST(alt_home_abre_menu_iniciar_sem_alt_preso) {
    KeyboardTranslator t;
    Server s;
    s.apply(press(t, LALT).events);
    const auto r = press(t, HOME);
    // Ctrl entra antes de o Alt sair (sem ativar menus), depois Ctrl+Esc.
    ZCHECK((r.events == std::vector{down(0x1D), up(0x38), down(0x01), up(0x01), up(0x1D)}));
    s.apply(r.events);
    ZCHECK(s.downKeys.empty());
    // Soltar o Alt físico depois não envia nada (já foi solto no remoto).
    ZCHECK(release(t, HOME).events.empty());
    ZCHECK(release(t, LALT).events.empty());
}

ZTEST(alt_delete_menu_de_sistema) {
    KeyboardTranslator t;
    press(t, LALT);
    const auto r = press(t, DEL);
    ZCHECK((r.events == std::vector{down(0x39), up(0x39)}));
}

ZTEST(ctrl_alt_break_home_e_print_screen) {
    KeyboardTranslator t;
    press(t, LCTRL);
    press(t, LALT);
    auto r = press(t, PAUSE);
    ZCHECK(r.action == LocalAction::ToggleFullscreen);
    ZCHECK(r.events.empty());
    release(t, PAUSE);
    r = press(t, SYSRQ);
    ZCHECK(r.action == LocalAction::ToggleFullscreen);
    release(t, SYSRQ);
    r = press(t, HOME);
    ZCHECK(r.action == LocalAction::ShowConnectionBar);
    release(t, HOME);

    Server s;
    KeyboardTranslator t2;
    s.apply(press(t2, LCTRL).events);
    s.apply(press(t2, LALT).events);
    r = press(t2, KPMINUS); // Alt+PrtScn: Ctrl sai, Alt fica
    ZCHECK((r.events == std::vector{up(0x1D), down(0x37, true), up(0x37, true)}));
    s.apply(r.events);
    release(t2, KPMINUS);
    r = press(t2, KPPLUS); // PrtScn sozinho
    ZCHECK((r.events == std::vector{up(0x38), down(0x37, true), up(0x37, true)}));
    s.apply(r.events);
    s.apply(release(t2, KPPLUS).events);
    s.apply(release(t2, LCTRL).events);
    s.apply(release(t2, LALT).events);
    ZCHECK(s.downKeys.empty());
}

ZTEST(pause_break_e_tecla_pause_nao_e_num_lock) {
    ZCHECK(!KeyboardMapper::fromEvdev(PAUSE).has_value());
    KeyboardTranslator t;
    auto r = press(t, PAUSE);
    ZCHECK_EQ(r.events.size(), 1u);
    ZCHECK(r.events[0].kind == RemoteKeyEvent::Kind::Pause);
    ZCHECK(release(t, PAUSE).events.empty());
    press(t, LCTRL);
    r = press(t, PAUSE); // Ctrl+Pause = Break (E0 46)
    ZCHECK((r.events == std::vector{down(0x46, true), up(0x46, true)}));
}

ZTEST(repeticao_automatica_sem_solturas_intermediarias) {
    KeyboardTranslator t;
    ZCHECK((press(t, A).events == std::vector{down(0x1E)}));
    // X11: soltura sintética + nova pressão, ambas marcadas como repetição.
    ZCHECK(release(t, A, true).events.empty());
    ZCHECK((press(t, A, true).events == std::vector{down(0x1E)}));
    ZCHECK(release(t, A, true).events.empty());
    ZCHECK((press(t, A, true).events == std::vector{down(0x1E)}));
    ZCHECK((release(t, A).events == std::vector{up(0x1E)}));
}

ZTEST(liberar_tudo_ao_perder_o_foco) {
    KeyboardTranslator t;
    press(t, LALT);
    press(t, LSHIFT);
    press(t, A);
    const auto out = t.releaseAll();
    // Tab solto primeiro (evita ativar a barra de menus), depois em ordem inversa.
    ZCHECK((out == std::vector{up(0x0F), up(0x1E), up(0x2A), up(0x38)}));
    ZCHECK_EQ(t.remoteKeysDown(), 0u);
    // As solturas físicas que chegarem depois são ignoradas.
    ZCHECK(release(t, A).events.empty());
    ZCHECK(release(t, LALT).events.empty());
}

ZTEST(alt_tab_fisico_segue_para_o_remoto) {
    // Com a captura ativa, Alt+Tab de verdade chega como Alt+Tab.
    KeyboardTranslator t;
    ZCHECK((press(t, LALT).events == std::vector{down(0x38)}));
    ZCHECK((press(t, TAB).events == std::vector{down(0x0F)}));
    ZCHECK((release(t, TAB).events == std::vector{up(0x0F)}));
    ZCHECK((release(t, LALT).events == std::vector{up(0x38)}));
}

ZTEST(altgr_e_teclas_corrigidas) {
    KeyboardTranslator t;
    ZCHECK((press(t, RALT).events == std::vector{down(0x38, true)}));
    // JIS: Henkan 0x79, Muhenkan 0x7B, Katakana/Hiragana 0x70.
    ZCHECK((KeyboardMapper::fromEvdev(92) == RdpScancode{0x79, false}));
    ZCHECK((KeyboardMapper::fromEvdev(94) == RdpScancode{0x7B, false}));
    ZCHECK((KeyboardMapper::fromEvdev(93) == RdpScancode{0x70, false}));
    ZCHECK((KeyboardMapper::fromEvdev(183) == RdpScancode{0x64, false})); // F13
}

ZTEST(roda_do_mouse_complemento_de_dois) {
    for (const int delta : {120, -120, 15, -15, 1, -1, 119, -119}) {
        const auto flags = encodeWheel(delta, WheelAxis::Vertical);
        ZCHECK_EQ(flags.size(), 1u);
        ZCHECK((flags[0] & kPtrFlagsWheel) != 0);
        ZCHECK_EQ(decodeWheelRotation(flags[0]), delta);
    }
    // Negativo traz o bit de sinal.
    ZCHECK((encodeWheel(-120, WheelAxis::Vertical)[0] & kPtrFlagsWheelNegative) != 0);
    // Giro grande vira vários cliques de 120; soma preservada.
    const auto big = encodeWheel(-300, WheelAxis::Horizontal);
    ZCHECK_EQ(big.size(), 3u);
    int sum = 0;
    for (const auto f : big) {
        ZCHECK((f & kPtrFlagsHWheel) != 0);
        sum += decodeWheelRotation(f);
    }
    ZCHECK_EQ(sum, -300);
    ZCHECK(encodeWheel(0, WheelAxis::Vertical).empty());
}

ZTEST(layouts_de_teclado) {
    ZCHECK_EQ(windowsLayoutFor({"br", "abnt2"}), 0x00000416u);
    ZCHECK_EQ(windowsLayoutFor({"us", ""}), 0x00000409u);
    ZCHECK_EQ(windowsLayoutFor({"us", "intl"}), 0x00020409u);
    ZCHECK_EQ(windowsLayoutFor({"pt", ""}), 0x00000816u);
    ZCHECK_EQ(windowsLayoutFor({"xx", ""}), 0u);

    static const char kRules[] = "evdev\0pc105\0br,us\0abnt2,intl\0grp:alt_shift_toggle";
    const std::string raw(kRules, sizeof(kRules) - 1);
    auto l = parseXkbRulesNames(raw, 0);
    ZCHECK(l && l->layout == "br" && l->variant == "abnt2");
    l = parseXkbRulesNames(raw, 1);
    ZCHECK(l && l->layout == "us" && l->variant == "intl");

    l = parseGnomeInputSources("[('xkb', 'us+intl'), ('xkb', 'br')]");
    ZCHECK(l && l->layout == "us" && l->variant == "intl");
    ZCHECK(!parseGnomeInputSources("@a(ss) []"));

    l = parseEtcDefaultKeyboard("XKBMODEL=\"pc105\"\nXKBLAYOUT=\"br\"\nXKBVARIANT=\"abnt2\"\n");
    ZCHECK(l && l->layout == "br" && l->variant == "abnt2");
    l = parseKxkbrc("[Layout]\nLayoutList=pt,us\nVariantList=,\nUse=true\n");
    ZCHECK(l && l->layout == "pt");

    ZCHECK_EQ(windowsLayoutForLocale("pt_BR.UTF-8"), 0x00000416u);
}

ZTEST_MAIN()
