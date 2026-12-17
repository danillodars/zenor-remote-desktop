#include "ssh/SshProfile.h"

#include "core/Paths.h"
#include "core/ProfileStore.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>
#include <system_error>

namespace zenor::ssh {

namespace {

std::optional<std::uint16_t> parsePort(std::string_view text) {
    unsigned value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size() || value == 0 || value > 65535)
        return std::nullopt;
    return static_cast<std::uint16_t>(value);
}

bool validToken(std::string_view text) {
    if (text.empty() || text.front() == '-')
        return false;
    return std::none_of(text.begin(), text.end(), [](unsigned char c) {
        return c <= ' ' || c == 0x7f ||
               std::string_view("/\\'\"`$;|&<>(){}?#,*!").find(static_cast<char>(c)) !=
                   std::string_view::npos;
    });
}

bool validUser(std::string_view text) {
    // "DOMINIO\usuario" e "usuario@dominio" existem em servidores com AD.
    if (text.empty() || text.front() == '-')
        return false;
    return std::none_of(text.begin(), text.end(), [](unsigned char c) {
        return c < ' ' || c == 0x7f || c == '/' || c == ';' || c == '`';
    });
}

std::optional<unsigned char> hexValue(char c) {
    if (c >= '0' && c <= '9')
        return static_cast<unsigned char>(c - '0');
    if (c >= 'a' && c <= 'f')
        return static_cast<unsigned char>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F')
        return static_cast<unsigned char>(c - 'A' + 10);
    return std::nullopt;
}

std::optional<std::string> percentDecoded(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            out += text[i];
            continue;
        }
        if (i + 2 >= text.size())
            return std::nullopt;
        const auto hi = hexValue(text[i + 1]);
        const auto lo = hexValue(text[i + 2]);
        if (!hi || !lo)
            return std::nullopt;
        out += static_cast<char>(*hi * 16 + *lo);
        i += 2;
    }
    return out;
}

} // namespace

std::optional<SshAddress> parseSshAddress(std::string_view text) {
    const std::string t = trimmed(text);
    SshAddress out;
    std::string_view rest = t;
    if (const auto at = rest.rfind('@'); at != std::string_view::npos) {
        out.user = std::string(rest.substr(0, at));
        if (!validUser(out.user))
            return std::nullopt;
        rest.remove_prefix(at + 1);
    }
    std::string_view portText;
    bool hasPort = false;
    if (!rest.empty() && rest.front() == '[') {
        const auto close = rest.find(']');
        if (close == std::string_view::npos)
            return std::nullopt;
        out.host = std::string(rest.substr(1, close - 1));
        rest.remove_prefix(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':')
                return std::nullopt;
            portText = rest.substr(1);
            hasPort = true;
        }
    } else if (std::count(rest.begin(), rest.end(), ':') == 1) {
        const auto colon = rest.find(':');
        out.host = std::string(rest.substr(0, colon));
        portText = rest.substr(colon + 1);
        hasPort = true;
    } else {
        out.host = std::string(rest); // nome, IPv4 ou IPv6 sem porta
    }
    if (!validToken(out.host))
        return std::nullopt;
    if (hasPort) {
        const auto port = parsePort(portText);
        if (!port)
            return std::nullopt;
        out.port = *port;
    }
    return out;
}

bool looksLikeSsh(std::string_view text) {
    const std::string t = lowered(trimmed(text));
    return t.rfind("ssh://", 0) == 0 || t.rfind("ssh ", 0) == 0;
}

std::optional<SshAddress> parseExplicitSsh(std::string_view text) {
    const std::string t = trimmed(text);
    const std::string low = lowered(t);
    if (low.rfind("ssh://", 0) == 0) {
        std::string rest = t.substr(6);
        if (!rest.empty() && rest.back() == '/')
            rest.pop_back();
        const auto at = rest.rfind('@');
        if (at != std::string::npos) {
            const auto user = percentDecoded(std::string_view(rest).substr(0, at));
            // ":" seria uma senha no link; ";" abre parâmetros.
            if (!user || user->find(':') != std::string::npos || user->find(';') != std::string::npos)
                return std::nullopt;
            rest = *user + rest.substr(at);
        }
        return parseSshAddress(rest);
    }
    if (low.rfind("ssh ", 0) != 0)
        return std::nullopt;
    std::vector<std::string> words;
    std::string word;
    for (const char c : t.substr(4) + " ") {
        if (c == ' ' || c == '\t') {
            if (!word.empty())
                words.push_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    std::optional<SshAddress> out;
    std::uint16_t port = 0;
    std::string user;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto& w = words[i];
        if (w.rfind("-p", 0) == 0 || w.rfind("-l", 0) == 0) {
            std::string value = w.substr(2);
            if (value.empty() && i + 1 < words.size())
                value = words[++i];
            if (w[1] == 'p') {
                const auto parsed = parsePort(value);
                if (!parsed)
                    return std::nullopt;
                port = *parsed;
            } else {
                user = value;
            }
        } else if (w.front() == '-' || out) {
            return std::nullopt; // outras opções e comandos não são aceitos aqui
        } else if (!(out = parseSshAddress(w))) {
            return std::nullopt;
        }
    }
    if (!out)
        return std::nullopt;
    if (port != 0)
        out->port = port;
    if (!user.empty()) {
        if (!validUser(user))
            return std::nullopt;
        out->user = user;
    }
    return out;
}

std::string formatSshAddress(const std::string& user, const std::string& host, std::uint16_t port) {
    std::string out = user.empty() ? std::string() : user + "@";
    const bool v6 = host.find(':') != std::string::npos;
    const bool withPort = port != 0 && port != 22;
    out += v6 && withPort ? "[" + host + "]" : host;
    if (withPort)
        out += ":" + std::to_string(port);
    return out;
}

std::string SshProfile::targetKey() const {
    return "ssh://" + username + "@" + lowered(host) + ":" + std::to_string(port);
}

std::vector<std::string> SshProfile::validate() const {
    std::vector<std::string> out;
    if (!validToken(host))
        out.emplace_back("endereço inválido");
    if (port == 0)
        out.emplace_back("porta inválida");
    if (!username.empty() && !validUser(username))
        out.emplace_back("usuário inválido");
    if (proxyKind != ProxyKind::None && (!validToken(proxyHost) || proxyPort == 0))
        out.emplace_back("proxy sem endereço");
    for (const auto& e : environment) {
        const auto eq = e.find('=');
        if (eq == std::string::npos || eq == 0) {
            out.emplace_back("variável de ambiente sem \"=\": " + e);
            break;
        }
    }
    return out;
}

ConfRecord profileToRecord(const SshProfile& p, ConfRecord r) {
    r.setInt("version", 1);
    const auto text = [&](const char* key, const std::string& value) {
        if (value.empty())
            r.remove(key);
        else
            r.set(key, value);
    };
    // Só o que difere do padrão é gravado.
    const SshProfile d;
    const auto flag = [&](const char* key, bool value, bool standard) {
        if (value == standard)
            r.remove(key);
        else
            r.setBool(key, value);
    };
    const auto number = [&](const char* key, int value, int standard) {
        if (value == standard)
            r.remove(key);
        else
            r.setInt(key, value);
    };
    r.set("name", p.name);
    text("group", p.group);
    r.set("host", p.host);
    number("port", p.port, d.port);
    text("username", p.username);
    text("color", p.color);
    flag("production", p.production, d.production);
    text("identity_file", p.identityFile);
    flag("use_agent", p.useAgent, d.useAgent);
    flag("agent_forwarding", p.agentForwarding, d.agentForwarding);
    flag("prompt_password", p.promptForPassword, d.promptForPassword);
    r.setAll("jump", p.jumps);
    number("proxy_kind", static_cast<int>(p.proxyKind), 0);
    text("proxy_host", p.proxyHost);
    number("proxy_port", p.proxyPort, d.proxyPort);
    number("keepalive", p.keepAliveSeconds, d.keepAliveSeconds);
    flag("auto_reconnect", p.autoReconnect, d.autoReconnect);
    flag("compression", p.compression, d.compression);
    flag("legacy_algorithms", p.legacyAlgorithms, d.legacyAlgorithms);
    text("command", p.command);
    flag("keep_open", p.keepOpenAfterCommand, d.keepOpenAfterCommand);
    flag("persistent", p.persistentSession, d.persistentSession);
    flag("send_locale", p.sendLocale, d.sendLocale);
    r.setAll("env", p.environment);
    text("color_scheme", p.colorScheme);
    text("font_family", p.fontFamily);
    number("font_size", p.fontSize, d.fontSize);
    number("scrollback", p.scrollback, d.scrollback);
    text("charset", p.charset);
    flag("backspace_ctrl_h", p.backspaceCtrlH, d.backspaceCtrlH);
    number("paste_delay", p.pasteDelayMs, d.pasteDelayMs);
    flag("log_output", p.logOutput, d.logOutput);
    flag("monitor", p.monitor, d.monitor);
    flag("files_panel", p.filesPanel, d.filesPanel);
    flag("files_only", p.filesOnly, d.filesOnly);
    flag("x11", p.x11, d.x11);
    flag("x11_trusted", p.x11Trusted, d.x11Trusted);
    return r;
}

SshProfile profileFromRecord(const ConfRecord& r) {
    SshProfile p;
    const auto port = [&](const char* key, std::uint16_t standard) {
        const int v = r.getInt(key, standard);
        return v > 0 && v <= 65535 ? static_cast<std::uint16_t>(v) : standard;
    };
    p.name = r.get("name");
    p.group = r.get("group");
    p.host = r.get("host");
    p.port = port("port", p.port);
    p.username = r.get("username");
    p.color = r.get("color");
    p.production = r.getBool("production", p.production);
    p.identityFile = r.get("identity_file");
    p.useAgent = r.getBool("use_agent", p.useAgent);
    p.agentForwarding = r.getBool("agent_forwarding", p.agentForwarding);
    p.promptForPassword = r.getBool("prompt_password", p.promptForPassword);
    p.jumps = r.getAll("jump");
    const int proxy = r.getInt("proxy_kind", 0);
    p.proxyKind = proxy == 1 ? ProxyKind::Socks5 : proxy == 2 ? ProxyKind::Http : ProxyKind::None;
    p.proxyHost = r.get("proxy_host");
    p.proxyPort = port("proxy_port", p.proxyPort);
    p.keepAliveSeconds = std::clamp(r.getInt("keepalive", p.keepAliveSeconds), 0, 3600);
    p.autoReconnect = r.getBool("auto_reconnect", p.autoReconnect);
    p.compression = r.getBool("compression", p.compression);
    p.legacyAlgorithms = r.getBool("legacy_algorithms", p.legacyAlgorithms);
    p.command = r.get("command");
    p.keepOpenAfterCommand = r.getBool("keep_open", p.keepOpenAfterCommand);
    p.persistentSession = r.getBool("persistent", p.persistentSession);
    p.sendLocale = r.getBool("send_locale", p.sendLocale);
    p.environment = r.getAll("env");
    p.colorScheme = r.get("color_scheme");
    p.fontFamily = r.get("font_family");
    p.fontSize = std::clamp(r.getInt("font_size", 0), 0, 72);
    p.scrollback = std::clamp(r.getInt("scrollback", 0), 0, 1000000);
    p.charset = r.get("charset");
    p.backspaceCtrlH = r.getBool("backspace_ctrl_h", p.backspaceCtrlH);
    p.pasteDelayMs = std::clamp(r.getInt("paste_delay", 0), 0, 10000);
    p.logOutput = r.getBool("log_output", p.logOutput);
    p.monitor = r.getBool("monitor", p.monitor);
    p.filesPanel = r.getBool("files_panel", p.filesPanel);
    p.filesOnly = r.getBool("files_only", p.filesOnly);
    p.x11 = r.getBool("x11", p.x11);
    p.x11Trusted = r.getBool("x11_trusted", p.x11Trusted);
    return p;
}

// --- Conexões salvas -------------------------------------------------------

SshProfileStore::SshProfileStore(std::filesystem::path directory)
    : dir_(directory.empty() ? core::configDirectory() / "ssh" : std::move(directory)) {}

std::vector<SshProfileStore::Saved> SshProfileStore::listAll() const {
    std::vector<Saved> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
        if (entry.path().extension() != ".conf" || !entry.is_regular_file(ec))
            continue;
        const auto bytes = core::readWholeFile(entry.path());
        if (!bytes)
            continue;
        Saved s;
        s.record = parseConfRecord(*bytes);
        s.profile = profileFromRecord(s.record);
        s.file = entry.path();
        if (s.profile.host.empty())
            continue;
        if (s.profile.name.empty())
            s.profile.name = entry.path().stem().string();
        out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const Saved& a, const Saved& b) {
        const auto ka = std::pair(lowered(a.profile.group), lowered(a.profile.name));
        return ka < std::pair(lowered(b.profile.group), lowered(b.profile.name));
    });
    return out;
}

std::optional<SshProfileStore::Saved> SshProfileStore::find(const std::string& name) const {
    for (auto& s : listAll())
        if (s.profile.name == name)
            return s;
    return std::nullopt;
}

bool SshProfileStore::save(const SshProfile& profile, const std::string& previousName) {
    if (profile.name.empty() || profile.host.empty())
        return false;
    std::optional<Saved> previous;
    if (!previousName.empty())
        previous = find(previousName);
    const auto same = find(profile.name);
    const ConfRecord base = previous ? previous->record : same ? same->record : ConfRecord{};
    std::filesystem::path path;
    if (same) {
        path = same->file;
    } else {
        // Nomes diferentes podem dar o mesmo nome de arquivo ("a/b" e "a_b").
        const std::string stem =
            std::filesystem::path(core::ProfileStore::fileNameFor(profile.name)).stem().string();
        path = dir_ / (stem + ".conf");
        for (int i = 2; std::filesystem::exists(path); ++i)
            path = dir_ / (stem + " (" + std::to_string(i) + ").conf");
    }
    if (!core::writeFileAtomically(path, profileToRecord(profile, base).toText()))
        return false;
    if (previous && previous->file != path) {
        std::error_code ec;
        std::filesystem::remove(previous->file, ec);
    }
    return true;
}

bool SshProfileStore::remove(const std::string& name) {
    const auto found = find(name);
    std::error_code ec;
    return found && std::filesystem::remove(found->file, ec);
}

std::string SshProfileStore::uniqueName(const std::string& wanted) const {
    std::set<std::string> names;
    for (const auto& s : listAll())
        names.insert(s.profile.name);
    std::string name = wanted;
    for (int i = 2; names.count(name) != 0; ++i)
        name = wanted + " (" + std::to_string(i) + ")";
    return name;
}

std::string SshProfileStore::exportAll() const {
    std::vector<ConfSection> sections;
    for (const auto& s : listAll())
        sections.push_back({"connection", s.record});
    return confSectionsToText(sections);
}

std::vector<SshProfile> SshProfileStore::parseExport(std::string_view text) {
    std::vector<SshProfile> out;
    for (const auto& s : parseConfSections(text)) {
        if (s.title != "connection")
            continue;
        auto p = profileFromRecord(s.record);
        if (p.validate().empty())
            out.push_back(std::move(p));
    }
    return out;
}

// --- Comandos no servidor ----------------------------------------------------

std::string shellQuote(std::string_view text) {
    std::string out = "'";
    for (const char c : text) {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    return out + "'";
}

bool validPersistentId(std::string_view id) {
    return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c < 0x80 && std::isalnum(c) != 0) || c == '-' || c == '_';
    });
}

namespace {
// "-f /dev/null": a configuração da pessoa não interfere nem é alterada.
constexpr const char* kTmux = "tmux -L zenor -f /dev/null";
} // namespace

std::string persistentShellCommand(const std::string& id) {
    if (!validPersistentId(id))
        return {};
    // smcup/rmcup desligados: o texto vai para a tela normal do Zenor e a
    // rolagem e a busca daqui continuam valendo. "-q" ignora opções que um
    // tmux antigo não conhece. O /bin/sh evita depender do shell da pessoa.
    return "/bin/sh -c " +
           shellQuote("if command -v tmux >/dev/null 2>&1; then exec " + std::string(kTmux) +
                      " -u set -g status off \\; set -g escape-time 10 \\; "
                      "set -g default-terminal screen-256color \\; set -g set-titles on \\; "
                      "set -g history-limit 50000 \\; set -gq allow-passthrough on \\; "
                      "set -ga terminal-overrides ',*:smcup@:rmcup@:Tc' \\; new-session -A -D -s " +
                      id + "; else exec \"${SHELL:-/bin/sh}\" -l; fi");
}

std::string persistentKillCommand(const std::string& id) {
    return validPersistentId(id) ? std::string(kTmux) + " kill-session -t =" + id : std::string("true");
}

std::string persistentListCommand() {
    return std::string("command -v tmux >/dev/null 2>&1 && echo tmux; ") + kTmux +
           " list-sessions -F '#{session_name} #{session_attached} #{session_created} "
           "#{pane_current_command}' "
           "2>/dev/null; true";
}

} // namespace zenor::ssh
