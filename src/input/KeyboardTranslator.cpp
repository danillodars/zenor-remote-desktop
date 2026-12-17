#include "input/KeyboardTranslator.h"

#include <algorithm>

namespace zenor::input {

namespace {

// Keycodes evdev (linux/input-event-codes.h).
constexpr std::uint32_t kKeyLeftCtrl = 29;
constexpr std::uint32_t kKeyLeftShift = 42;
constexpr std::uint32_t kKeyRightShift = 54;
constexpr std::uint32_t kKeyLeftAlt = 56;
constexpr std::uint32_t kKeyKpMinus = 74;
constexpr std::uint32_t kKeyKpPlus = 78;
constexpr std::uint32_t kKeyRightCtrl = 97;
constexpr std::uint32_t kKeySysRq = 99;
constexpr std::uint32_t kKeyRightAlt = 100;
constexpr std::uint32_t kKeyHome = 102;
constexpr std::uint32_t kKeyPageUp = 104;
constexpr std::uint32_t kKeyEnd = 107;
constexpr std::uint32_t kKeyPageDown = 109;
constexpr std::uint32_t kKeyInsert = 110;
constexpr std::uint32_t kKeyDelete = 111;
constexpr std::uint32_t kKeyPause = 119;
constexpr std::uint32_t kKeyLeftMeta = 125;
constexpr std::uint32_t kKeyRightMeta = 126;

// Scancodes RDP (conjunto 1).
constexpr RdpScancode kEsc{0x01, false};
constexpr RdpScancode kTab{0x0F, false};
constexpr RdpScancode kLeftCtrl{0x1D, false};
constexpr RdpScancode kRightCtrl{0x1D, true};
constexpr RdpScancode kLeftShift{0x2A, false};
constexpr RdpScancode kLeftAlt{0x38, false};
constexpr RdpScancode kRightAlt{0x38, true};
constexpr RdpScancode kSpace{0x39, false};
constexpr RdpScancode kDelete{0x53, true};
constexpr RdpScancode kPrintScreen{0x37, true};
constexpr RdpScancode kBreak{0x46, true}; // Ctrl+Pause gera "Break" (E0 46)

RemoteKeyEvent scan(RdpScancode code, bool down) {
    return {RemoteKeyEvent::Kind::Scancode, code, down};
}

} // namespace

bool KeyboardTranslator::ctrlHeld() const {
    return physical(kKeyLeftCtrl) || physical(kKeyRightCtrl);
}
bool KeyboardTranslator::altHeld() const {
    return physical(kKeyLeftAlt) || physical(kKeyRightAlt);
}
bool KeyboardTranslator::shiftHeld() const {
    return physical(kKeyLeftShift) || physical(kKeyRightShift);
}
bool KeyboardTranslator::winHeld() const {
    return physical(kKeyLeftMeta) || physical(kKeyRightMeta);
}

bool KeyboardTranslator::remoteKeyDown(RdpScancode code) const {
    return std::find(remoteDown_.begin(), remoteDown_.end(), code) != remoteDown_.end();
}

void KeyboardTranslator::pressRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out) {
    out.push_back(scan(code, true));
    if (!remoteKeyDown(code))
        remoteDown_.push_back(code);
}

void KeyboardTranslator::releaseRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out) {
    out.push_back(scan(code, false));
    std::erase(remoteDown_, code);
}

void KeyboardTranslator::tapRemote(RdpScancode code, std::vector<RemoteKeyEvent>& out) {
    pressRemote(code, out);
    releaseRemote(code, out);
}

void KeyboardTranslator::releaseRemoteCtrl(std::vector<RemoteKeyEvent>& out) {
    for (const auto code : {kLeftCtrl, kRightCtrl})
        if (remoteKeyDown(code))
            releaseRemote(code, out);
}

void KeyboardTranslator::releaseRemoteAlt(std::vector<RemoteKeyEvent>& out) {
    for (const auto code : {kLeftAlt, kRightAlt})
        if (remoteKeyDown(code))
            releaseRemote(code, out);
}

bool KeyboardTranslator::translateShortcut(std::uint32_t evdev, bool repeat, TranslationResult& out) {
    const bool ctrl = ctrlHeld();
    const bool alt = altHeld();
    auto& ev = out.events;

    // Pause não tem soltura no PC: a sequência do RDP já inclui as duas.
    if (evdev == kKeyPause) {
        if (repeat)
            return true;
        if (ctrl && alt)
            out.action = LocalAction::ToggleFullscreen;
        else if (ctrl)
            tapRemote(kBreak, ev);
        else
            ev.push_back({RemoteKeyEvent::Kind::Pause, {}, true});
        return true;
    }
    if (winHeld())
        return false;

    if (ctrl && alt) {
        switch (evdev) {
        case kKeyEnd: // Ctrl+Alt+End -> Ctrl+Alt+Del (Ctrl e Alt já estão no remoto)
            if (!repeat)
                tapRemote(kDelete, ev);
            return true;
        case kKeySysRq: // Ctrl+Alt+PrtScn: alternativa ao Break
            if (!repeat)
                out.action = LocalAction::ToggleFullscreen;
            return true;
        case kKeyHome:
            if (!repeat)
                out.action = LocalAction::ShowConnectionBar;
            return true;
        case kKeyKpMinus: // -> Alt+Print Screen (janela ativa)
            if (!repeat) {
                releaseRemoteCtrl(ev);
                tapRemote(kPrintScreen, ev);
            }
            return true;
        case kKeyKpPlus: // -> Print Screen (área de trabalho remota)
            if (!repeat) {
                // Alt sai com Ctrl ainda pressionado: o Windows não ativa a
                // barra de menus por um Alt "sozinho".
                releaseRemoteAlt(ev);
                releaseRemoteCtrl(ev);
                tapRemote(kPrintScreen, ev);
            }
            return true;
        default:
            return false;
        }
    }

    if (alt && !ctrl) {
        const auto ensureAlt = [&] {
            if (!remoteKeyDown(kLeftAlt) && !remoteKeyDown(kRightAlt))
                pressRemote(physical(kKeyRightAlt) && !physical(kKeyLeftAlt) ? kRightAlt : kLeftAlt, ev);
        };
        switch (evdev) {
        case kKeyPageUp: // -> Alt+Tab (repetir avança na lista)
            ensureAlt();
            tapRemote(kTab, ev);
            return true;
        case kKeyPageDown: { // -> Alt+Shift+Tab
            ensureAlt();
            const bool pressShift = !shiftHeld() && !remoteKeyDown(kLeftShift);
            if (pressShift)
                pressRemote(kLeftShift, ev);
            tapRemote(kTab, ev);
            if (pressShift)
                releaseRemote(kLeftShift, ev);
            return true;
        }
        case kKeyInsert: // -> Alt+Esc
            ensureAlt();
            tapRemote(kEsc, ev);
            return true;
        case kKeyHome: // -> Ctrl+Esc (menu Iniciar)
            if (!repeat) {
                const bool pressCtrl = !remoteKeyDown(kLeftCtrl);
                if (pressCtrl)
                    pressRemote(kLeftCtrl, ev);
                releaseRemoteAlt(ev); // com Ctrl pressionado: sem ativar menus
                tapRemote(kEsc, ev);
                if (pressCtrl)
                    releaseRemote(kLeftCtrl, ev);
            }
            return true;
        case kKeyDelete: // -> Alt+Espaço (menu de sistema)
            if (!repeat) {
                ensureAlt();
                tapRemote(kSpace, ev);
            }
            return true;
        default:
            return false;
        }
    }
    return false;
}

TranslationResult KeyboardTranslator::process(const PhysicalKey& key) {
    TranslationResult out;
    if (key.down) {
        const bool repeat = key.autoRepeat || physical(key.evdev);
        physicalDown_.insert(key.evdev);

        if (consumed_.count(key.evdev) != 0) {
            translateShortcut(key.evdev, true, out); // repetição de atalho
            return out;
        }
        if (!repeat && translateShortcut(key.evdev, false, out)) {
            consumed_.insert(key.evdev);
            return out;
        }
        if (key.evdev == kKeyPause)
            return out;

        const auto code = KeyboardMapper::fromEvdev(key.evdev);
        if (!code) {
            out.mapped = false;
            return out;
        }
        // Repetição automática: nova pressão sem soltura (typematic).
        pressRemote(*code, out.events);
        return out;
    }

    if (key.autoRepeat)
        return out; // soltura sintética da repetição automática (X11)
    physicalDown_.erase(key.evdev);
    if (consumed_.erase(key.evdev) != 0)
        return out;
    const auto code = KeyboardMapper::fromEvdev(key.evdev);
    if (code && remoteKeyDown(*code))
        releaseRemote(*code, out.events);
    return out;
}

std::vector<RemoteKeyEvent> KeyboardTranslator::releaseAll() {
    std::vector<RemoteKeyEvent> out;
    // Como o mstsc: um Tab "solto" antes de soltar o Alt evita que o
    // Windows ative a barra de menus por um Alt pressionado e solto sozinho.
    if (remoteKeyDown(kLeftAlt) || remoteKeyDown(kRightAlt))
        out.push_back(scan(kTab, false));
    for (auto it = remoteDown_.rbegin(); it != remoteDown_.rend(); ++it)
        out.push_back(scan(*it, false));
    remoteDown_.clear();
    physicalDown_.clear();
    consumed_.clear();
    return out;
}

} // namespace zenor::input
