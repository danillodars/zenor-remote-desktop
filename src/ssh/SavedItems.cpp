#include "ssh/SavedItems.h"

#include "core/Paths.h"
#include "ssh/ConfFile.h"

#include <algorithm>
#include <array>
#include <functional>
#include <utility>

namespace zenor::ssh {

namespace {

constexpr std::array<std::string_view, 15> kMacroKeys = {"Enter", "Tab",  "Backspace", "Esc",      "Up",
                                                         "Down",  "Left", "Right",     "Insert",   "Delete",
                                                         "Home",  "End",  "PageUp",    "PageDown", "Space"};

constexpr std::uint8_t kShift = 1;
constexpr std::uint8_t kAlt = 2;
constexpr std::uint8_t kControl = 4;

std::filesystem::path pathOr(const std::filesystem::path& file, const char* name) {
    return file.empty() ? core::configDirectory() / name : file;
}

std::vector<ConfSection> sectionsOf(const std::filesystem::path& file) {
    const auto bytes = core::readWholeFile(file);
    return bytes ? parseConfSections(*bytes) : std::vector<ConfSection>{};
}

template <typename T>
std::vector<T> load(const std::filesystem::path& file, const std::function<T(const ConfRecord&)>& read) {
    std::vector<T> out;
    for (const auto& s : sectionsOf(file)) {
        if (s.title.empty())
            continue;
        T item = read(s.record);
        item.name = s.title;
        out.push_back(std::move(item));
    }
    return out;
}

template <typename T>
bool store(const std::filesystem::path& file, const std::vector<T>& items,
           const std::function<void(ConfRecord&, const T&)>& write) {
    auto old = sectionsOf(file);
    std::vector<ConfSection> out;
    for (const auto& item : items) {
        if (item.name.empty())
            continue;
        const auto it =
            std::find_if(old.begin(), old.end(), [&](const ConfSection& s) { return s.title == item.name; });
        ConfSection section{item.name, it != old.end() ? it->record : ConfRecord{}};
        write(section.record, item);
        out.push_back(std::move(section));
    }
    return core::writeFileAtomically(file, confSectionsToText(out));
}

bool isFunctionKey(std::string_view name) {
    if (name.size() < 2 || name.size() > 3 || name[0] != 'F')
        return false;
    int n = 0;
    for (const char c : name.substr(1)) {
        if (c < '0' || c > '9')
            return false;
        n = n * 10 + (c - '0');
    }
    return n >= 1 && n <= 12;
}

// "Ctrl+Shift+Up" para uma tecla; falso se não é uma que conhecemos.
bool parseKey(std::string_view token, MacroStep& step) {
    step = {};
    for (;;) {
        const auto plus = token.find('+');
        if (plus == std::string_view::npos || plus + 1 >= token.size())
            break;
        const auto modifier = token.substr(0, plus);
        if (modifier == "Ctrl")
            step.modifiers |= kControl;
        else if (modifier == "Alt")
            step.modifiers |= kAlt;
        else if (modifier == "Shift")
            step.modifiers |= kShift;
        else
            return false;
        token.remove_prefix(plus + 1);
    }
    const bool known = std::find(kMacroKeys.begin(), kMacroKeys.end(), token) != kMacroKeys.end();
    // Uma letra ou símbolo só vale com Ctrl ou Alt: "<a>" é texto.
    const bool single =
        token.size() == 1 && token[0] > ' ' && token[0] < 0x7f && (step.modifiers & (kControl | kAlt)) != 0;
    if (!known && !single && !isFunctionKey(token))
        return false;
    step.key = std::string(token);
    return true;
}

} // namespace

// --- Túneis --------------------------------------------------------------------

bool SavedTunnel::exposed() const {
    return bindAddress != "127.0.0.1" && bindAddress != "::1" && bindAddress != "localhost";
}

std::string SavedTunnel::problem() const {
    if (trimmed(name).empty() || name.find(']') != std::string::npos)
        return "name";
    if (connection.empty())
        return "connection";
    if (bindAddress.empty() || bindAddress.find_first_of(" \t\r\n") != std::string::npos)
        return "bind";
    if (kind != 2 && (targetHost.empty() || targetHost[0] == '-' ||
                      targetHost.find_first_of(" \t\r\n/") != std::string::npos || targetPort == 0))
        return "target";
    // A porta 0 ("uma livre") só serve quando é este computador que escuta.
    if (listenPort == 0 && kind == 1)
        return "listen-port";
    return {};
}

std::vector<SavedTunnel> loadTunnels(const std::filesystem::path& file) {
    return load<SavedTunnel>(pathOr(file, "tunnels.conf"), [](const ConfRecord& r) {
        SavedTunnel t;
        const auto port = [&r](const char* key) {
            const int v = r.getInt(key, 0);
            return static_cast<std::uint16_t>(v > 0 && v <= 65535 ? v : 0);
        };
        t.connection = r.get("connection");
        const std::string kind = r.get("type", "local");
        t.kind = kind == "dynamic" ? 2 : kind == "remote" ? 1 : 0;
        t.bindAddress = r.get("bind", "127.0.0.1");
        t.listenPort = port("listen-port");
        t.targetHost = r.get("target-host");
        t.targetPort = port("target-port");
        const std::string start = r.get("start", "manual");
        t.start = start == "app"       ? TunnelStart::WithApp
                  : start == "session" ? TunnelStart::WithSession
                                       : TunnelStart::Manual;
        t.autoReconnect = r.getBool("auto-reconnect", true);
        return t;
    });
}

bool saveTunnels(const std::vector<SavedTunnel>& tunnels, const std::filesystem::path& file) {
    return store<SavedTunnel>(pathOr(file, "tunnels.conf"), tunnels, [](ConfRecord& r, const SavedTunnel& t) {
        r.set("connection", t.connection);
        r.set("type", t.kind == 2 ? "dynamic" : t.kind == 1 ? "remote" : "local");
        r.set("bind", t.bindAddress);
        r.setInt("listen-port", t.listenPort);
        r.set("target-host", t.targetHost);
        r.setInt("target-port", t.targetPort);
        r.set("start", t.start == TunnelStart::WithApp       ? "app"
                       : t.start == TunnelStart::WithSession ? "session"
                                                             : "manual");
        r.setBool("auto-reconnect", t.autoReconnect);
    });
}

// --- Macros -----------------------------------------------------------------------

void appendMacroText(std::vector<MacroStep>& steps, std::string_view text) {
    if (text.empty())
        return;
    if (!steps.empty() && steps.back().key.empty())
        steps.back().text += text;
    else
        steps.push_back({std::string(text), {}, 0});
}

std::string macroToText(const std::vector<MacroStep>& steps) {
    std::string out;
    for (const auto& s : steps) {
        if (s.key.empty()) {
            for (const char c : s.text) {
                out += c;
                if (c == '<')
                    out += '<';
            }
            continue;
        }
        out += '<';
        if ((s.modifiers & kControl) != 0)
            out += "Ctrl+";
        if ((s.modifiers & kAlt) != 0)
            out += "Alt+";
        if ((s.modifiers & kShift) != 0)
            out += "Shift+";
        out += s.key;
        out += '>';
    }
    return out;
}

std::vector<MacroStep> macroFromText(std::string_view text) {
    std::vector<MacroStep> steps;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '<') {
            if (i + 1 < text.size() && text[i + 1] == '<') {
                appendMacroText(steps, "<");
                ++i;
                continue;
            }
            const auto end = text.find('>', i);
            MacroStep step;
            if (end != std::string_view::npos && parseKey(text.substr(i + 1, end - i - 1), step)) {
                steps.push_back(std::move(step));
                i = end;
                continue;
            }
        }
        if (text[i] == '\n') { // digitada no editor: é um Enter
            steps.push_back({{}, "Enter", 0});
            continue;
        }
        if (static_cast<unsigned char>(text[i]) < 0x20 || text[i] == 0x7f)
            continue;
        appendMacroText(steps, text.substr(i, 1));
    }
    return steps;
}

std::vector<SavedMacro> loadMacros(const std::filesystem::path& file) {
    return load<SavedMacro>(pathOr(file, "macros.conf"), [](const ConfRecord& r) {
        SavedMacro m;
        m.text = unescapeLines(r.get("keys"));
        m.shortcut = r.get("shortcut");
        return m;
    });
}

bool saveMacros(const std::vector<SavedMacro>& macros, const std::filesystem::path& file) {
    return store<SavedMacro>(pathOr(file, "macros.conf"), macros, [](ConfRecord& r, const SavedMacro& m) {
        r.set("keys", escapeLines(m.text));
        r.set("shortcut", m.shortcut);
    });
}

// --- Comandos ------------------------------------------------------------------------

std::vector<SavedCommand> loadCommands(const std::filesystem::path& file) {
    return load<SavedCommand>(pathOr(file, "commands.conf"), [](const ConfRecord& r) {
        SavedCommand c;
        c.description = r.get("description");
        c.group = r.get("group");
        c.command = unescapeLines(r.get("command"));
        return c;
    });
}

bool saveCommands(const std::vector<SavedCommand>& commands, const std::filesystem::path& file) {
    return store<SavedCommand>(pathOr(file, "commands.conf"), commands,
                               [](ConfRecord& r, const SavedCommand& c) {
                                   r.set("description", c.description);
                                   r.set("group", c.group);
                                   r.set("command", escapeLines(c.command));
                               });
}

bool groupCovers(const std::vector<std::string>& groups, const std::string& group) {
    return std::any_of(groups.begin(), groups.end(), [&](const std::string& g) {
        return !g.empty() && (group == g || (group.size() > g.size() && group.compare(0, g.size(), g) == 0 &&
                                             group[g.size()] == '/'));
    });
}

std::string escapeLines(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '\n')
            out += "\\n";
        else if (c == '\\')
            out += "\\\\";
        else if (c != '\r')
            out += c;
    }
    // O leitor tira espaços das pontas do valor: "\s" guarda os do texto.
    if (!out.empty() && out.back() == ' ')
        out.replace(out.size() - 1, 1, "\\s");
    if (!out.empty() && out.front() == ' ')
        out.replace(0, 1, "\\s");
    return out;
}

std::string unescapeLines(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 >= text.size()) {
            out += text[i];
            continue;
        }
        ++i;
        out += text[i] == 'n' ? '\n' : text[i] == 's' ? ' ' : text[i];
    }
    return out;
}

} // namespace zenor::ssh
