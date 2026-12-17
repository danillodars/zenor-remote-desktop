// Regra do modo da janela da sessão (PRD janela e tela inteira, seção 7):
// cada transição T1 a T9 e sequências longas, sem janela.
#include "ztest.h"

#include "display/WindowMode.h"

using namespace zenor::display;
using V = WindowVisibility;
using M = WindowMode;

namespace {

// Como o sistema informa ao mostrar a janela pela primeira vez.
WindowModeTracker shown(V first) {
    WindowModeTracker t;
    (void)t.onVisibility(V::Hidden);
    (void)t.onVisibility(first);
    return t;
}

} // namespace

// T1: tela inteira, minimizar e restaurar.
ZTEST(tela_inteira_minimizada_volta_em_tela_inteira) {
    auto t = shown(V::FullScreen);
    ZCHECK(t.mode() == M::FullScreen);
    ZCHECK(!t.onVisibility(V::Minimized).has_value());
    ZCHECK(t.minimized());
    ZCHECK(t.mode() == M::FullScreen); // JAN-06
    ZCHECK(!t.onVisibility(V::FullScreen).has_value());
    ZCHECK(!t.minimized());
    ZCHECK(t.mode() == M::FullScreen);
}

// Plano B: o sistema devolve uma janela comum; pedir a tela inteira de novo.
ZTEST(sistema_que_esquece_a_tela_inteira_recebe_o_pedido_de_novo) {
    auto t = shown(V::FullScreen);
    (void)t.onVisibility(V::Minimized);
    const auto again = t.onVisibility(V::Windowed);
    ZCHECK(again.has_value());
    ZCHECK(again == M::FullScreen);
    ZCHECK(t.mode() == M::FullScreen); // o estado passageiro não muda o modo
    ZCHECK(!t.onVisibility(V::FullScreen).has_value());
    ZCHECK(t.mode() == M::FullScreen);
}

// T3 e T9: maximizar fica em janela; restaurar volta à janela normal.
ZTEST(maximizar_fica_em_janela) {
    auto t = shown(V::Windowed);
    ZCHECK(!t.onVisibility(V::Maximized).has_value());
    ZCHECK(t.mode() == M::Maximized);
    ZCHECK(t.lastWindowed() == M::Maximized);
    ZCHECK(!t.onVisibility(V::Windowed).has_value());
    ZCHECK(t.mode() == M::Windowed);
    ZCHECK(t.lastWindowed() == M::Windowed);
}

// T4: maximizada, minimizar e restaurar.
ZTEST(maximizada_minimizada_volta_maximizada) {
    auto t = shown(V::Windowed);
    (void)t.onVisibility(V::Maximized);
    (void)t.onVisibility(V::Minimized);
    ZCHECK(t.mode() == M::Maximized);
    ZCHECK(!t.onVisibility(V::Maximized).has_value());
    ZCHECK(t.mode() == M::Maximized);
    // Sistema que restaura como janela normal: pede a maximização de novo.
    (void)t.onVisibility(V::Minimized);
    ZCHECK(t.onVisibility(V::Windowed) == M::Maximized);
}

// T5 a T7: a tela inteira alterna com o último modo em janela.
ZTEST(tela_inteira_volta_ao_ultimo_modo_em_janela) {
    auto t = shown(V::Windowed);
    ZCHECK(t.toggleTarget() == M::FullScreen);
    (void)t.onVisibility(V::Maximized);
    ZCHECK(t.toggleTarget() == M::FullScreen);
    (void)t.onVisibility(V::FullScreen); // T5
    ZCHECK(t.toggleTarget() == M::Maximized); // T6
    (void)t.onVisibility(V::Maximized);
    (void)t.onVisibility(V::Windowed);
    (void)t.onVisibility(V::FullScreen);
    ZCHECK(t.toggleTarget() == M::Windowed); // T7
}

// T8: aberta em tela inteira, sai para a janela normal.
ZTEST(aberta_em_tela_inteira_sai_para_janela_normal) {
    auto t = shown(V::FullScreen);
    ZCHECK(t.toggleTarget() == M::Windowed);
}

// O que nunca muda o modo (JAN-06): esconder e minimizar, em qualquer ordem.
ZTEST(esconder_e_minimizar_nao_mudam_o_modo) {
    auto t = shown(V::Windowed);
    (void)t.onVisibility(V::Maximized);
    (void)t.onVisibility(V::Hidden);
    ZCHECK(t.mode() == M::Maximized);
    (void)t.onVisibility(V::Minimized);
    (void)t.onVisibility(V::Minimized);
    (void)t.onVisibility(V::Hidden);
    ZCHECK(t.mode() == M::Maximized);
    ZCHECK(t.minimized());
    ZCHECK(!t.onVisibility(V::Maximized).has_value());
}

// Sequência longa: tela inteira -> minimizar -> restaurar -> Ctrl+Alt+Break
// -> maximizar -> minimizar -> restaurar -> Ctrl+Alt+Break -> Ctrl+Alt+Break.
ZTEST(sequencia_longa) {
    auto t = shown(V::FullScreen);
    (void)t.onVisibility(V::Minimized);
    (void)t.onVisibility(V::FullScreen);
    ZCHECK(t.mode() == M::FullScreen);
    ZCHECK(t.toggleTarget() == M::Windowed);
    (void)t.onVisibility(V::Windowed);
    (void)t.onVisibility(V::Maximized);
    (void)t.onVisibility(V::Minimized);
    (void)t.onVisibility(V::Maximized);
    ZCHECK(t.mode() == M::Maximized);
    ZCHECK(t.toggleTarget() == M::FullScreen);
    (void)t.onVisibility(V::FullScreen);
    ZCHECK(t.toggleTarget() == M::Maximized);
    (void)t.onVisibility(V::Maximized);
    ZCHECK(t.mode() == M::Maximized);
}

ZTEST(visibilidade_de_cada_modo) {
    ZCHECK(visibilityFor(M::Windowed) == V::Windowed);
    ZCHECK(visibilityFor(M::Maximized) == V::Maximized);
    ZCHECK(visibilityFor(M::FullScreen) == V::FullScreen);
}

ZTEST_MAIN()
