#include "ssh/SshConfig.h"

#include "core/Paths.h"
#include "ssh/ConfFile.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <glob.h>

#include <fnmatch.h>

namespace zenor::ssh {

namespace {

// Mudam para onde, como ou com que identidade se conecta, e o Zenor não as
// aplica: a pessoa é avisada.
constexpr std::array kNotApplied = {
    "bindaddress",
    "bindinterface",
    "certificatefile",
    "ciphers",
    "hostkeyalgorithms",
    "hostkeyalias",
    "identityagent",
    "kexalgorithms",
    "macs",
    "pkcs11provider",
    "preferredauthentications",
    "pubkeyacceptedalgorithms",
    "pubkeyacceptedkeytypes",
    "globalknownhostsfile",
    "userknownhostsfile",
    "remotecommand",
    "localforward",
    "remoteforward",
    "dynamicforward",
    "securitykeyprovider",
    "gssapiauthentication",
};

std::vector<std::string> words(const std::string& text) {
    std::vector<std::string> out;
    std::string word;
    bool quoted = false;
    bool any = false;
    for (const char c : text) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (any)
                out.push_back(word);
            word.clear();
            any = false;
        } else {
            word += c;
            any = true;
        }
    }
    if (any)
        out.push_back(word);
    return out;
}

std::string expandHome(const std::string& path) {
    if (path == "~" || path.rfind("~/", 0) == 0)
        return core::homeDirectory().string() + path.substr(1);
    return path;
}

std::string expandTokens(const std::string& text, const std::string& alias, const SshConfigHost& h) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%' || i + 1 == text.size()) {
            out += text[i];
            continue;
        }
        switch (text[++i]) {
        case '%':
            out += '%';
            break;
        case 'h':
            out += h.hostName.empty() ? alias : h.hostName;
            break;
        case 'n':
            out += alias;
            break;
        case 'p':
            out += std::to_string(h.port == 0 ? 22 : h.port);
            break;
        case 'r':
            out += h.user;
            break;
        case 'd':
            out += core::homeDirectory().string();
            break;
        default:
            out += '%';
            out += text[i];
        }
    }
    return out;
}

std::optional<bool> yesNo(const std::string& value) {
    const auto v = lowered(value);
    if (v == "yes" || v == "true")
        return true;
    if (v == "no" || v == "false")
        return false;
    return std::nullopt;
}

} // namespace

SshConfig SshConfig::load(std::filesystem::path file) {
    if (file.empty())
        file = core::homeDirectory() / ".ssh" / "config";
    SshConfig c;
    c.blocks_.push_back({{"*"}, false, false, {}});
    if (const auto bytes = core::readWholeFile(file))
        c.parseInto(*bytes, file.parent_path(), 0);
    return c;
}

SshConfig SshConfig::parse(std::string_view text) {
    SshConfig c;
    c.blocks_.push_back({{"*"}, false, false, {}});
    c.parseInto(text, {}, 0);
    return c;
}

void SshConfig::parseInto(std::string_view text, const std::filesystem::path& base, int depth) {
    for (const auto& raw : splitLines(text)) {
        const std::string line = trimmed(raw);
        if (line.empty() || line.front() == '#')
            continue;
        const auto sep = line.find_first_of(" \t=");
        if (sep == std::string::npos)
            continue;
        const std::string key = lowered(line.substr(0, sep));
        std::string value = trimmed(line.substr(sep));
        if (!value.empty() && value.front() == '=')
            value = trimmed(value.substr(1));
        if (key == "host") {
            blocks_.push_back({words(value), false, false, {}});
        } else if (key == "match") {
            blocks_.push_back({{}, true, lowered(value) == "all", {}});
        } else if (key == "include") {
            if (depth >= 8)
                continue;
            for (const auto& pattern : words(value)) {
                std::string path = expandHome(pattern);
                if (!path.empty() && path.front() != '/')
                    path = (base / path).string();
                glob_t found{};
                if (::glob(path.c_str(), 0, nullptr, &found) == 0) {
                    // O que vem incluído dentro de um bloco Host vale só nele.
                    const Block current{
                        blocks_.back().patterns, blocks_.back().match, blocks_.back().matchAll, {}};
                    for (std::size_t i = 0; i < found.gl_pathc; ++i) {
                        if (const auto bytes = core::readWholeFile(found.gl_pathv[i]))
                            parseInto(*bytes, base, depth + 1);
                        blocks_.push_back(current);
                    }
                }
                ::globfree(&found);
            }
        } else {
            blocks_.back().directives.push_back({key, value});
        }
    }
}

SshConfigHost SshConfig::lookup(const std::string& alias) const {
    SshConfigHost h;
    bool compressionSet = false;
    for (const auto& block : blocks_) {
        if (block.match && !block.matchAll) {
            if (!block.directives.empty() &&
                std::find(h.ignored.begin(), h.ignored.end(), "Match") == h.ignored.end())
                h.ignored.emplace_back("Match");
            continue;
        }
        if (!block.match) {
            bool positive = false;
            bool negative = false;
            bool specific = false;
            for (const auto& p : block.patterns) {
                const bool neg = !p.empty() && p.front() == '!';
                if (::fnmatch(neg ? p.c_str() + 1 : p.c_str(), alias.c_str(), 0) != 0)
                    continue;
                (neg ? negative : positive) = true;
                specific = specific || (!neg && p != "*");
            }
            if (!positive || negative)
                continue;
            h.matched = h.matched || specific;
        }
        // Como no OpenSSH, vale o primeiro valor encontrado.
        for (const auto& [key, value] : block.directives) {
            const auto list = words(value);
            const std::string first = list.empty() ? std::string() : list.front();
            if (key == "hostname") {
                if (h.hostName.empty())
                    h.hostName = first;
            } else if (key == "port") {
                int port = 0;
                std::from_chars(first.data(), first.data() + first.size(), port);
                if (h.port == 0 && port > 0 && port <= 65535)
                    h.port = static_cast<std::uint16_t>(port);
            } else if (key == "user") {
                if (h.user.empty())
                    h.user = first;
            } else if (key == "identityfile") {
                h.identityFiles.push_back(first);
            } else if (key == "proxyjump") {
                if (h.proxyJump.empty() && h.proxyCommand.empty())
                    h.proxyJump = value;
            } else if (key == "proxycommand") {
                if (h.proxyCommand.empty() && h.proxyJump.empty())
                    h.proxyCommand = value;
            } else if (key == "compression") {
                if (!compressionSet)
                    h.compression = yesNo(first);
                compressionSet = true;
            } else if (key == "forwardagent") {
                if (!h.forwardAgent)
                    h.forwardAgent = yesNo(first);
            } else if (key == "forwardx11") {
                if (!h.forwardX11)
                    h.forwardX11 = yesNo(first);
            } else if (key == "serveraliveinterval") {
                int seconds = 0;
                std::from_chars(first.data(), first.data() + first.size(), seconds);
                if (!h.serverAliveInterval)
                    h.serverAliveInterval = seconds;
            } else if (std::find(kNotApplied.begin(), kNotApplied.end(), key) != kNotApplied.end()) {
                if (std::find(h.ignored.begin(), h.ignored.end(), key) == h.ignored.end())
                    h.ignored.push_back(key);
            }
        }
    }
    h.hostName = expandTokens(h.hostName, alias, {});
    if (lowered(h.proxyJump) == "none")
        h.proxyJump.clear();
    if (lowered(h.proxyCommand) == "none")
        h.proxyCommand.clear();
    h.proxyCommand = expandTokens(h.proxyCommand, alias, h);
    for (auto& f : h.identityFiles)
        f = expandTokens(expandHome(f), alias, h);
    return h;
}

std::vector<std::string> SshConfig::aliases() const {
    std::vector<std::string> out;
    for (const auto& block : blocks_)
        for (const auto& p : block.patterns)
            if (!block.match && p.find_first_of("*?!") == std::string::npos &&
                std::find(out.begin(), out.end(), p) == out.end())
                out.push_back(p);
    return out;
}

} // namespace zenor::ssh
