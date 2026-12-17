#pragma once

#include "input/KeyboardMapper.h"

#include <cstdint>
#include <set>
#include <vector>

namespace zenor::input {

// Tecla física vinda do toolkit (keycode evdev do Linux).
struct PhysicalKey {
    std::uint32_t evdev = 0;
    bool down = false;
    bool autoRepeat = false;
};

// Ações tratadas no computador local.
enum class LocalAction : std::uint8_t {
    None,
    ToggleFullscreen,  // Ctrl+Alt+Break (ou Ctrl+Alt+Pause / Ctrl+Alt+PrtScn)
    ShowConnectionBar, // Ctrl+Alt+Home: mostra a barra e devolve o teclado ao local
};

struct RemoteKeyEvent {
    enum class Kind : std::uint8_t { Scancode, Pause };
    Kind kind = Kind::Scancode;
    RdpScancode code;
    bool down = false;

    bool operator==(const RemoteKeyEvent&) const = default;
};

struct TranslationResult {
    std::vector<RemoteKeyEvent> events;
    LocalAction action = LocalAction::None;
    // false = a tecla não tem scancode RDP (a UI pode tentar texto Unicode).
    bool mapped = true;
};

// Teclado da sessão no estilo do MSTSC (PRD TEC-02, TEC-03, TEC-05, TEC-06):
//
//  * Atalhos próprios, válidos em qualquer modo de captura:
//      Ctrl+Alt+End        -> Ctrl+Alt+Del no remoto
//      Ctrl+Alt+Break      -> alterna tela inteira (local)
//      Ctrl+Alt+Home       -> barra de conexão (local)
//      Alt+Page Up/Down    -> Alt+Tab / Alt+Shift+Tab
//      Alt+Insert          -> Alt+Esc
//      Alt+Home            -> Ctrl+Esc (menu Iniciar)
//      Alt+Delete          -> Alt+Espaço (menu de sistema da janela)
//      Ctrl+Alt+− / +      -> Alt+Print Screen / Print Screen (teclado numérico)
//  * Nada fica preso: a soltura de uma tecla só vai ao remoto se a pressão
//    foi; teclas usadas como atalho têm a soltura descartada, em qualquer
//    ordem em que os dedos saiam.
//  * Repetição automática: pressões repetidas, sem solturas intermediárias.
//  * Pause usa a sequência própria do RDP; Ctrl+Pause vira Break.
class KeyboardTranslator {
  public:
    TranslationResult process(const PhysicalKey& key);

    // Perda de foco, captura liberada ou desconexão: solta no remoto tudo o
    // que está pressionado lá (na ordem inversa) e esquece o estado físico.
    std::vector<RemoteKeyEvent> releaseAll();

    [[nodiscard]] bool remoteKeyDown(RdpScancode code) const;
    [[nodiscard]] std::size_t remoteKeysDown() const { return remoteDown_.size(); }

  private:
    [[nodiscard]] bool physical(std::uint32_t evdev) const { return physicalDown_.count(evdev) != 0; }
    [[nodiscard]] bool ctrlHeld() const;
    [[nodiscard]] bool altHeld() const;
    [[nodiscard]] bool shiftHeld() const;
    [[nodiscard]] bool winHeld() const;

    // Atalho para a tecla 'evdev' pressionada agora? Preenche o resultado.
    bool translateShortcut(std::uint32_t evdev, bool repeat, TranslationResult& out);

    void pressRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out);
    void releaseRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out);
    void tapRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out);
    // Solta no remoto os dois Ctrl / os dois Alt (o que estiver pressionado).
    void releaseRemoteCtrl(std::vector<RemoteKeyEvent>& out);
    void releaseRemoteAlt(std::vector<RemoteKeyEvent>& out);

    std::set<std::uint32_t> physicalDown_;
    std::set<std::uint32_t> consumed_;    // teclas cuja pressão virou atalho
    std::vector<RdpScancode> remoteDown_; // em ordem de pressão
};

} // namespace zenor::input
