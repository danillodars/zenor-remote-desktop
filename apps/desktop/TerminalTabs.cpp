#include "TerminalTabs.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

using zenor::ssh::MacroStep;
using zenor::terminal::Key;

namespace {

struct NamedKey {
    Key key;
    std::string_view name;
};
// Os nomes de kMacroKeys.
constexpr std::array<NamedKey, 14> kKeys = {{{Key::Enter, "Enter"},
                                             {Key::Tab, "Tab"},
                                             {Key::Backspace, "Backspace"},
                                             {Key::Escape, "Esc"},
                                             {Key::Up, "Up"},
                                             {Key::Down, "Down"},
                                             {Key::Left, "Left"},
                                             {Key::Right, "Right"},
                                             {Key::Insert, "Insert"},
                                             {Key::Delete, "Delete"},
                                             {Key::Home, "Home"},
                                             {Key::End, "End"},
                                             {Key::PageUp, "PageUp"},
                                             {Key::PageDown, "PageDown"}}};

TerminalInput inputFrom(const MacroStep& step) {
    TerminalInput input;
    if (step.key.empty()) {
        input.text = step.text;
        return input;
    }
    input.modifiers = step.modifiers;
    for (const auto& k : kKeys) {
        if (k.name == step.key) {
            input.kind = TerminalInput::Kind::Key;
            input.key = k.key;
            return input;
        }
    }
    const bool control = (step.modifiers & zenor::terminal::Control) != 0;
    if (step.key == "Space" || step.key.size() == 1) {
        const char c = step.key == "Space" ? ' ' : step.key[0];
        if (!control) {
            input.text = std::string(1, c);
            return input;
        }
        input.kind = TerminalInput::Kind::Raw;
        input.text = ((step.modifiers & zenor::terminal::Alt) != 0 ? "\x1b" : "") +
                     std::string(1, c == '?' ? '\x7f' : static_cast<char>(c & 0x1f));
        return input;
    }
    input.kind = TerminalInput::Kind::Key;
    input.key = Key::Function;
    input.number = std::atoi(step.key.c_str() + 1);
    return input;
}

} // namespace

TerminalTabs::TerminalTabs(QObject* parent) : QAbstractListModel(parent) {}

TerminalTabs::~TerminalTabs() {
    for (auto* s : sessions_) {
        s->setRouter({});
        s->setPasteScope({});
    }
}

int TerminalTabs::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> TerminalTabs::roleNames() const {
    return {{SessionRole, "session"}, {ShownRole, "shown"}};
}

QVariant TerminalTabs::data(const QModelIndex& index, int role) const {
    auto* s = at(index.row());
    if (s == nullptr)
        return {};
    if (role == SessionRole)
        return QVariant::fromValue(s);
    if (role == ShownRole)
        return std::find(panes_.begin(), panes_.end(), s) != panes_.end();
    return {};
}

TerminalSession* TerminalTabs::at(int index) const {
    return index < 0 || index >= count() ? nullptr : sessions_[static_cast<std::size_t>(index)];
}

int TerminalTabs::indexOf(const TerminalSession* session) const {
    const auto it = std::find(sessions_.begin(), sessions_.end(), session);
    return session == nullptr || it == sessions_.end() ? -1 : static_cast<int>(it - sessions_.begin());
}

QVariantList TerminalTabs::sessions() const {
    QVariantList out;
    for (auto* s : sessions_)
        out << QVariant::fromValue(s);
    return out;
}

TerminalSession* TerminalTabs::current() const {
    return panes_[static_cast<std::size_t>(focused_)];
}

QVariantList TerminalTabs::panes() const {
    QVariantList out;
    for (auto* s : panes_)
        out << QVariant::fromValue(s);
    return out;
}

int TerminalTabs::activeCount() const {
    return static_cast<int>(
        std::count_if(sessions_.begin(), sessions_.end(), [](auto* s) { return s->active(); }));
}

SshLink* TerminalTabs::promptLink() const {
    if (auto* s = current(); s != nullptr && s->link()->hasPrompt())
        return s->link();
    for (auto* s : sessions_)
        if (s->link()->hasPrompt())
            return s->link();
    return nullptr;
}

void TerminalTabs::notifyPanes() {
    emit panesChanged();
    emit promptLinkChanged();
    if (count() > 0)
        emit dataChanged(index(0), index(count() - 1), {ShownRole});
}

void TerminalTabs::attach(TerminalSession* session) {
    session->setRouter([this](TerminalSession* from, const TerminalInput& input) { route(from, input); });
    session->setPasteScope([this, session]() -> QVariantMap {
        if (!multiExec_ || !session->participating())
            return {};
        QStringList names;
        bool production = false;
        for (auto* s : receivers()) {
            names << s->name();
            production = production || s->production();
        }
        return {{"servers", names.size()}, {"names", names}, {"production", production}};
    });
    connect(session, &TerminalSession::statusChanged, this, [this] {
        emit activeCountChanged();
        if (multiExec_)
            emit multiExecChanged();
    });
    connect(session->link(), &SshLink::promptChanged, this, &TerminalTabs::promptLinkChanged);
    connect(session, &TerminalSession::participatingChanged, this, &TerminalTabs::multiExecChanged);
    connect(session, &QObject::destroyed, this, [this, session] { drop(session); });
}

void TerminalTabs::add(TerminalSession* session) {
    if (session == nullptr || indexOf(session) >= 0)
        return;
    // Quem chega no meio da digitação em vários terminais não participa sem
    // a pessoa escolher (ABA-06).
    session->setParticipating(!multiExec_);
    attach(session);
    const int row = count();
    beginInsertRows({}, row, row);
    sessions_.push_back(session);
    endInsertRows();
    emit countChanged();
    emit activeCountChanged();
    activate(row);
}

void TerminalTabs::take(TerminalSession* session) {
    if (indexOf(session) < 0)
        return;
    disconnect(session, nullptr, this, nullptr);
    disconnect(session->link(), nullptr, this, nullptr);
    session->setRouter({});
    session->setPasteScope({});
    drop(session);
}

// Só compara o ponteiro: a sessão pode já ter sido destruída.
void TerminalTabs::drop(TerminalSession* session) {
    const int row = indexOf(session);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    sessions_.erase(sessions_.begin() + row);
    endRemoveRows();
    for (auto& p : panes_) {
        if (p != session)
            continue;
        p = nullptr;
        // A aba vizinha que ainda não está à vista ocupa o lugar.
        for (int distance = 0; distance < count() && p == nullptr; ++distance)
            for (const int i : {row + distance, row - 1 - distance})
                if (auto* s = at(i); p == nullptr && s != nullptr &&
                                     std::find(panes_.begin(), panes_.end(), s) == panes_.end())
                    p = s;
    }
    if (current() == nullptr)
        for (std::size_t i = 0; i < panes_.size(); ++i)
            if (panes_[i] != nullptr) {
                focused_ = static_cast<int>(i);
                break;
            }
    if (multiExec_ && participants() < 2)
        setMultiExec(false);
    emit countChanged();
    emit activeCountChanged();
    emit multiExecChanged();
    notifyPanes();
}

void TerminalTabs::activate(int index) {
    auto* s = at(index);
    if (s == nullptr)
        return;
    const auto shown = std::find(panes_.begin(), panes_.end(), s);
    if (shown != panes_.end())
        focused_ = static_cast<int>(shown - panes_.begin());
    else {
        const auto empty = std::find(panes_.begin(), panes_.end(), nullptr);
        if (empty != panes_.end())
            focused_ = static_cast<int>(empty - panes_.begin());
        panes_[static_cast<std::size_t>(focused_)] = s;
    }
    notifyPanes();
}

void TerminalTabs::activateNext(int step) {
    if (count() > 1)
        activate(((currentIndex() + step) % count() + count()) % count());
}

void TerminalTabs::move(int from, int to) {
    if (from == to || at(from) == nullptr || at(to) == nullptr)
        return;
    beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
    auto* s = sessions_[static_cast<std::size_t>(from)];
    sessions_.erase(sessions_.begin() + from);
    sessions_.insert(sessions_.begin() + to, s);
    endMoveRows();
    notifyPanes();
}

void TerminalTabs::setLayout(int layout) {
    if (layout < Single || layout > Grid || layout == layout_)
        return;
    auto* kept = current();
    layout_ = layout;
    std::erase(panes_, nullptr);
    if (layout == Single)
        panes_ = {kept};
    panes_.resize(static_cast<std::size_t>(paneCount()), nullptr);
    if (kept != nullptr && std::find(panes_.begin(), panes_.end(), kept) == panes_.end())
        panes_.back() = kept;
    fillPanes();
    const auto it = std::find(panes_.begin(), panes_.end(), kept);
    focused_ = it == panes_.end() ? 0 : static_cast<int>(it - panes_.begin());
    notifyPanes();
}

void TerminalTabs::fillPanes() {
    for (auto& p : panes_) {
        if (p != nullptr)
            continue;
        for (auto* s : sessions_)
            if (std::find(panes_.begin(), panes_.end(), s) == panes_.end()) {
                p = s;
                break;
            }
    }
}

void TerminalTabs::setFocusedPane(int pane) {
    if (pane < 0 || pane >= static_cast<int>(panes_.size()) || pane == focused_)
        return;
    focused_ = pane;
    notifyPanes();
}

// --- Vários terminais (ABA-06) ------------------------------------------------------------

std::vector<TerminalSession*> TerminalTabs::receivers() const {
    std::vector<TerminalSession*> out;
    for (auto* s : sessions_)
        if (s->participating() && s->active() && !s->filesOnly())
            out.push_back(s);
    return out;
}

void TerminalTabs::setMultiExec(bool on) {
    if (multiExec_ == on)
        return;
    multiExec_ = on;
    if (!on) // da próxima vez começa com todos, para a pessoa escolher de novo
        for (auto* s : sessions_)
            s->setParticipating(true);
    emit multiExecChanged();
}

QStringList TerminalTabs::productionNames() const {
    QStringList out;
    // Também as que caíram: elas voltam a receber quando reconectam.
    for (auto* s : sessions_)
        if (s->participating() && s->production() && !s->filesOnly())
            out << s->name();
    return out;
}

void TerminalTabs::route(TerminalSession* from, const TerminalInput& input) {
    if (recording_)
        record(*from, input);
    deliver(from, input);
}

void TerminalTabs::deliver(TerminalSession* from, const TerminalInput& input) {
    if (!multiExec_ || !from->participating() || !from->active()) {
        from->applyInput(input);
        return;
    }
    for (auto* s : receivers())
        s->applyInput(input);
}

// --- Macros (ABA-07) --------------------------------------------------------------------------

void TerminalTabs::startRecording() {
    steps_.clear();
    recording_ = true;
    paused_ = false;
    emit recordingChanged();
}

QString TerminalTabs::stopRecording() {
    recording_ = false;
    emit recordingChanged();
    return QString::fromStdString(zenor::ssh::macroToText(std::exchange(steps_, {})));
}

void TerminalTabs::record(const TerminalSession& session, const TerminalInput& input) {
    // O servidor pede uma senha: nada do que se digita agora é gravado.
    const bool password = session.atPasswordPrompt();
    if (password != paused_) {
        paused_ = password;
        emit recordingChanged();
    }
    if (password)
        return;
    const auto key = [&](std::string name, std::uint8_t modifiers) {
        steps_.push_back({{}, std::move(name), modifiers});
    };
    switch (input.kind) {
    case TerminalInput::Kind::Text:
        if ((input.modifiers & zenor::terminal::Alt) != 0 && input.text.size() == 1)
            key(input.text == " " ? "Space" : input.text, zenor::terminal::Alt);
        else
            zenor::ssh::appendMacroText(steps_, input.text);
        break;
    case TerminalInput::Kind::Key:
        if (input.key == Key::Function) {
            key("F" + std::to_string(input.number), input.modifiers);
            break;
        }
        for (const auto& k : kKeys)
            if (k.key == input.key || (k.key == Key::Enter && input.key == Key::KeypadEnter)) {
                key(std::string(k.name), input.modifiers);
                break;
            }
        break;
    case TerminalInput::Kind::Raw: {
        std::string_view bytes = input.text;
        std::uint8_t modifiers = zenor::terminal::Control;
        if (bytes.size() == 2 && bytes[0] == '\x1b') {
            modifiers |= zenor::terminal::Alt;
            bytes.remove_prefix(1);
        }
        if (bytes.size() != 1)
            break;
        const char c = bytes[0];
        key(c == '\0' ? "Space" : c == '\x7f' ? "?" : std::string(1, static_cast<char>(c | 0x40)), modifiers);
        break;
    }
    case TerminalInput::Kind::Paste:
        // Colado: as quebras viram Enter.
        for (std::size_t start = 0; start < input.text.size();) {
            const auto end = input.text.find('\r', start);
            zenor::ssh::appendMacroText(
                steps_, input.text.substr(start, end == std::string::npos ? end : end - start));
            if (end == std::string::npos)
                break;
            key("Enter", 0);
            start = end + 1;
        }
        break;
    }
}

void TerminalTabs::playMacro(const QString& text) {
    auto* s = current();
    if (s == nullptr)
        return;
    for (const auto& step : zenor::ssh::macroFromText(text.toStdString()))
        deliver(s, inputFrom(step));
}
