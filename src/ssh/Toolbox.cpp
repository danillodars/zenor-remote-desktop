#include "ssh/Toolbox.h"

#include "ssh/ConfFile.h"
#include "ssh/SshProfile.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <sstream>

namespace zenor::ssh {

PasteText sanitizePaste(std::string_view in) {
    PasteText out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const auto c = static_cast<unsigned char>(in[i]);
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < in.size() && in[i + 1] == '\n')
                ++i;
            out.text += '\r';
        } else if (c == '\t' || (c >= 0x20 && c != 0x7F)) {
            // C1 (U+0080 a U+009F) também é controle: 0x9B equivale a ESC [.
            if (c == 0xC2 && i + 1 < in.size() && static_cast<unsigned char>(in[i + 1]) < 0xA0) {
                ++i;
                out.changed = true;
                continue;
            }
            out.text += static_cast<char>(c);
        } else {
            out.changed = true;
        }
    }
    // Uma quebra no fim também executa: conta como linha.
    out.lines = 1 + static_cast<int>(std::count(out.text.begin(), out.text.end(), '\r'));
    return out;
}

// --- Comandos salvos -----------------------------------------------------------------

namespace {

struct Token {
    bool field = false;
    std::string text; // literal, ou vazio
    SnippetField info;
    char quote = 0; // aspas abertas em volta do campo
};

std::optional<SnippetField> parseField(std::string_view body) {
    SnippetField f;
    if (!body.empty() && body.front() == '!') {
        f.secret = true;
        body.remove_prefix(1);
    }
    const auto sep = body.find_first_of("=:");
    f.name = std::string(body.substr(0, sep));
    if (f.name.empty() || f.name.front() == ' ' || f.name.back() == ' ')
        return std::nullopt;
    for (const char c : f.name) {
        const auto u = static_cast<unsigned char>(c);
        const bool word =
            u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
        if (!word && c != '_' && c != '-' && c != ' ')
            return std::nullopt;
    }
    if (sep != std::string_view::npos) {
        const std::string rest(body.substr(sep + 1));
        if (body[sep] == '=') {
            f.defaultValue = rest;
        } else {
            std::istringstream in(rest);
            for (std::string option; std::getline(in, option, '|');)
                f.options.push_back(option);
            if (!f.options.empty())
                f.defaultValue = f.options.front();
        }
    }
    if (f.secret)
        f.defaultValue.clear(); // uma senha nunca fica no texto salvo
    return f;
}

std::vector<Token> tokenize(std::string_view command) {
    std::vector<Token> out;
    std::string literal;
    char quote = 0;
    const auto flush = [&] {
        if (!literal.empty())
            out.push_back({false, literal, {}, 0});
        literal.clear();
    };
    for (std::size_t i = 0; i < command.size(); ++i) {
        const char c = command[i];
        if (c == '\\' && quote != '\'' && i + 1 < command.size()) {
            literal += c;
            literal += command[++i];
            continue;
        }
        if ((c == '{' || c == '}') && i + 1 < command.size() && command[i + 1] == c) {
            literal += c;
            ++i;
            continue;
        }
        if (c == '{' && (i == 0 || command[i - 1] != '$')) {
            const auto close = command.find('}', i);
            if (close != std::string_view::npos) {
                if (auto f = parseField(command.substr(i + 1, close - i - 1))) {
                    flush();
                    out.push_back({true, {}, std::move(*f), quote});
                    i = close;
                    continue;
                }
            }
        }
        if ((c == '\'' || c == '"') && (quote == 0 || quote == c))
            quote = quote == 0 ? c : '\0';
        literal += c;
    }
    flush();
    return out;
}

std::string quotedValue(const std::string& raw, char quote) {
    std::string value;
    for (const char c : raw)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F)
            value += c;
    if (quote == '\'') {
        const std::string full = shellQuote(value);
        return full.substr(1, full.size() - 2);
    }
    if (quote == '"') {
        std::string out;
        for (const char c : value) {
            if (c == '!') { // histórico do bash: só sai das aspas
                out += "\"'!'\"";
                continue;
            }
            if (c == '\\' || c == '$' || c == '"' || c == '`')
                out += '\\';
            out += c;
        }
        return out;
    }
    const bool plain = !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               std::string_view("_-./:@%+,").find(static_cast<char>(c)) != std::string_view::npos;
    });
    return plain ? value : shellQuote(value);
}

} // namespace

std::vector<SnippetField> snippetFields(std::string_view command) {
    std::vector<SnippetField> out;
    for (auto& t : tokenize(command))
        if (t.field &&
            std::none_of(out.begin(), out.end(), [&](const auto& f) { return f.name == t.info.name; }))
            out.push_back(std::move(t.info));
    return out;
}

std::string expandSnippet(std::string_view command, const std::map<std::string, std::string>& values) {
    std::string out;
    for (const auto& t : tokenize(command)) {
        if (!t.field) {
            out += t.text;
            continue;
        }
        const auto it = values.find(t.info.name);
        out += quotedValue(it != values.end() ? it->second : t.info.defaultValue, t.quote);
    }
    return out;
}

// --- Monitor -----------------------------------------------------------------------------

std::string monitorCommand(int intervalSeconds) {
    // Só leitura, com comandos fixos. Termina sozinho quando o canal fecha.
    return "/bin/sh -c " +
           shellQuote("export LC_ALL=C; while :; do head -n1 /proc/stat || exit 1; "
                      "grep -E '^(MemTotal|MemAvailable):' /proc/meminfo; "
                      "echo disk $(df -kP / | tail -n1); sed 's/^ */net /' /proc/net/dev | grep :; "
                      "echo users $(who 2>/dev/null | wc -l); echo uptime $(cat /proc/uptime); echo " +
                      std::string(kMonitorEnd) + "; sleep " + std::to_string(std::max(1, intervalSeconds)) +
                      "; done");
}

std::optional<MonitorSample> parseMonitorBlock(std::string_view block) {
    MonitorSample s;
    bool cpu = false;
    for (const auto& line : splitLines(block)) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "cpu") {
            std::uint64_t v = 0;
            for (int i = 0; i < 8 && in >> v; ++i) {
                s.cpuTotal += v;
                if (i != 3 && i != 4) // ocioso e espera de disco
                    s.cpuBusy += v;
            }
            cpu = s.cpuTotal > 0;
        } else if (key == "MemTotal:") {
            in >> s.memoryTotalKb;
        } else if (key == "MemAvailable:") {
            std::uint64_t available = 0;
            in >> available;
            s.memoryUsedKb = s.memoryTotalKb > available ? s.memoryTotalKb - available : 0;
        } else if (key == "disk") {
            std::string device;
            in >> device >> s.diskTotalKb >> s.diskUsedKb;
        } else if (key == "net") {
            std::string rest;
            std::getline(in, rest);
            const auto colon = rest.find(':');
            if (colon == std::string::npos || trimmed(rest.substr(0, colon)) == "lo")
                continue;
            std::istringstream numbers(rest.substr(colon + 1));
            std::array<std::uint64_t, 9> v{};
            for (auto& n : v)
                numbers >> n;
            s.netReceived += v[0];
            s.netSent += v[8];
        } else if (key == "users") {
            in >> s.users;
        } else if (key == "uptime") {
            double seconds = 0;
            in >> seconds;
            s.uptimeSeconds = static_cast<std::uint64_t>(seconds);
        }
    }
    return cpu ? std::optional(s) : std::nullopt;
}

// --- Portas --------------------------------------------------------------------------------

std::string listeningPortsCommand() {
    return "/bin/sh -c " +
           shellQuote("export LC_ALL=C; ss -tlnpH 2>/dev/null || cat /proc/net/tcp /proc/net/tcp6");
}

std::vector<ListeningPort> parseListeningPorts(std::string_view output) {
    std::vector<ListeningPort> out;
    const auto add = [&](ListeningPort p) {
        if (p.port == 0)
            return;
        for (auto& known : out) {
            if (known.port != p.port)
                continue;
            if (known.program.empty())
                known.program = p.program;
            // A mesma porta em IPv4 e IPv6: fica o IPv4.
            if (known.address.find(':') != std::string::npos && p.address.find(':') == std::string::npos)
                known.address = p.address;
            return;
        }
        out.push_back(std::move(p));
    };
    for (const auto& line : splitLines(output)) {
        std::istringstream in(line);
        std::string first;
        in >> first;
        ListeningPort p;
        if (first == "LISTEN") {
            std::string queued;
            std::string backlog;
            std::string local;
            if (!(in >> queued >> backlog >> local))
                continue;
            const auto colon = local.rfind(':');
            if (colon == std::string::npos)
                continue;
            p.address = local.substr(0, colon);
            std::erase_if(p.address, [](char c) { return c == '[' || c == ']'; });
            p.address = p.address.substr(0, p.address.find('%'));
            if (p.address == "*")
                p.address = "0.0.0.0";
            std::from_chars(local.data() + colon + 1, local.data() + local.size(), p.port);
            if (const auto user = line.find("users:((\""); user != std::string::npos) {
                const auto start = user + 9;
                p.program = line.substr(start, line.find('"', start) - start);
            }
        } else if (!first.empty() && first.back() == ':') { // /proc/net/tcp
            std::string local;
            std::string remote;
            std::string state;
            if (!(in >> local >> remote >> state) || state != "0A")
                continue;
            const auto colon = local.find(':');
            if (colon == std::string::npos)
                continue;
            p.port = static_cast<std::uint16_t>(std::strtoul(local.c_str() + colon + 1, nullptr, 16));
            if (colon == 8) {
                const auto ip = std::strtoul(local.substr(0, 8).c_str(), nullptr, 16);
                p.address = std::to_string(ip & 255) + "." + std::to_string((ip >> 8) & 255) + "." +
                            std::to_string((ip >> 16) & 255) + "." + std::to_string((ip >> 24) & 255);
            } else {
                p.address = local.substr(0, colon).find_first_not_of('0') == std::string::npos ? "::" : "::1";
            }
        } else {
            continue;
        }
        add(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.port < b.port; });
    return out;
}

std::string tunnelTargetFor(const ListeningPort& p) {
    if (p.address.empty() || p.address == "0.0.0.0")
        return "127.0.0.1";
    return p.address == "::" ? "localhost" : p.address;
}

std::string webSchemeFor(std::uint16_t port) {
    return port == 443 || port == 8443 || port == 9443 || port == 6443 || port == 8006 || port == 10000
               ? "https"
               : "http";
}

// --- Shell -----------------------------------------------------------------------------------

std::string shellIntegrationCommand(const std::string& shell) {
    // Dentro do tmux (SSH-19), as sequências precisam do envelope de passagem.
    // O espaço na frente evita o histórico, onde o shell está configurado assim.
    if (shell == "bash")
        return " __zn_o(){ if [ -n \"$TMUX\" ]; then printf '\\033Ptmux;\\033\\033]%s\\007\\033\\\\' \"$1\"; "
               "else printf '\\033]%s\\007' \"$1\"; fi; }; "
               "__zn_p(){ local s=$?; __zn_o \"133;D;$s\"; __zn_o \"7;file://$HOSTNAME$PWD\"; return $s; }; "
               "PROMPT_COMMAND=\"__zn_p${PROMPT_COMMAND:+;$PROMPT_COMMAND}\"; "
               "PS0='$(__zn_o \"133;C\")'\"$PS0\"; clear";
    if (shell == "zsh")
        return " __zn_o(){ if [ -n \"$TMUX\" ]; then printf '\\033Ptmux;\\033\\033]%s\\007\\033\\\\' \"$1\"; "
               "else printf '\\033]%s\\007' \"$1\"; fi; }; "
               "__zn_p(){ local s=$?; __zn_o \"133;D;$s\"; __zn_o \"7;file://$HOST$PWD\"; return $s; }; "
               "__zn_x(){ __zn_o \"133;C\"; }; "
               "precmd_functions=(__zn_p $precmd_functions); preexec_functions+=(__zn_x); clear";
    if (shell == "fish")
        return " function __zn_o; if test -n \"$TMUX\"; printf '\\033Ptmux;\\033\\033]%s\\007\\033\\\\' "
               "$argv[1]; "
               "else; printf '\\033]%s\\007' $argv[1]; end; end; "
               "function __zn_x --on-event fish_preexec; __zn_o '133;C'; end; "
               "function __zn_e --on-event fish_postexec; __zn_o \"133;D;$status\"; end; "
               "function __zn_p --on-event fish_prompt; __zn_o \"7;file://\"(hostname)\"$PWD\"; end; clear";
    return {};
}

std::string installKeyCommand(const std::string& publicKeyLine) {
    const std::string key = shellQuote(trimmed(publicKeyLine));
    return "/bin/sh -c " +
           shellQuote("umask 077; f=\"$HOME/.ssh/authorized_keys\"; mkdir -p \"$HOME/.ssh\" && touch \"$f\" "
                      "|| exit 1; "
                      "grep -qxF -- " +
                      key +
                      " \"$f\" && exit 0; "
                      "if [ -s \"$f\" ] && [ -n \"$(tail -c1 \"$f\")\" ]; then echo >> \"$f\"; fi; "
                      "printf '%s\\n' " +
                      key + " >> \"$f\"");
}

} // namespace zenor::ssh
