#include "ssh/Importers.h"

#include "core/Paths.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <map>
#include <optional>
#include <system_error>

namespace zenor::ssh {

namespace {

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

bool validUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (n == 0 || i + n > s.size())
            return false;
        for (std::size_t j = 1; j < n; ++j)
            if ((static_cast<unsigned char>(s[i + j]) & 0xC0) != 0x80)
                return false;
        i += n;
    }
    return true;
}

std::vector<std::string> split(std::string_view text, char sep) {
    std::vector<std::string> out;
    for (;;) {
        const auto pos = text.find(sep);
        out.emplace_back(text.substr(0, pos));
        if (pos == std::string_view::npos)
            return out;
        text.remove_prefix(pos + 1);
    }
}

std::optional<std::uint16_t> portOf(const std::string& text) {
    int v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || end != text.data() + text.size() || v <= 0 || v > 65535)
        return std::nullopt;
    return static_cast<std::uint16_t>(v);
}

const char* mobaType(int type) {
    switch (type) {
    case 1:
        return "Telnet";
    case 2:
        return "Rlogin";
    case 3:
        return "XDMCP";
    case 5:
        return "VNC";
    case 6:
        return "FTP";
    case 7:
        return "SFTP";
    case 8:
        return "Serial";
    case 10:
        return "Shell";
    case 11:
        return "Browser";
    case 12:
        return "Mosh";
    default:
        return "?";
    }
}

ImportedConnection puttyConnection(const std::string& name, const std::map<std::string, std::string>& v) {
    const auto get = [&](const char* key) {
        const auto it = v.find(key);
        return it == v.end() ? std::string() : it->second;
    };
    ImportedConnection c;
    c.profile.name = name;
    c.profile.host = get("HostName");
    c.profile.username = get("UserName");
    // "usuario@servidor" no campo do endereço.
    if (const auto at = c.profile.host.rfind('@'); at != std::string::npos) {
        if (c.profile.username.empty())
            c.profile.username = c.profile.host.substr(0, at);
        c.profile.host.erase(0, at + 1);
    }
    c.profile.port = portOf(get("PortNumber")).value_or(22);
    const std::string protocol = get("Protocol");
    if (!protocol.empty() && protocol != "ssh") {
        c.kind = ImportedConnection::Kind::Unsupported;
        c.sourceType = protocol;
    }
    c.profile.command = get("RemoteCommand");
    c.profile.compression = get("Compression") == "1";
    c.profile.agentForwarding = false; // nunca ligado por um arquivo importado
    if (!get("PublicKeyFile").empty())
        c.notes.emplace_back("key");
    if (!get("ProxyMethod").empty() && get("ProxyMethod") != "0")
        c.notes.emplace_back("proxy");
    if (!get("PortForwardings").empty())
        c.notes.emplace_back("tunnels");
    return c;
}

void dropInvalid(std::vector<ImportedConnection>& list) {
    std::erase_if(list, [](const ImportedConnection& c) {
        return c.kind != ImportedConnection::Kind::Unsupported && !c.profile.validate().empty();
    });
}

} // namespace

std::string toUtf8(std::string_view bytes) {
    if (bytes.size() >= 2 &&
        ((bytes[0] == '\xFF' && bytes[1] == '\xFE') || (bytes[0] == '\xFE' && bytes[1] == '\xFF'))) {
        const bool little = bytes[0] == '\xFF';
        std::string out;
        const auto unit = [&](std::size_t i) {
            const auto a = static_cast<unsigned char>(bytes[i]);
            const auto b = static_cast<unsigned char>(bytes[i + 1]);
            return static_cast<std::uint32_t>(little ? a | (b << 8) : (a << 8) | b);
        };
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            std::uint32_t cp = unit(i);
            if (cp >= 0xD800 && cp < 0xDC00 && i + 3 < bytes.size()) {
                const std::uint32_t low = unit(i + 2);
                if (low >= 0xDC00 && low < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 2;
                }
            }
            appendUtf8(out, cp);
        }
        return out;
    }
    if (bytes.rfind("\xEF\xBB\xBF", 0) == 0)
        bytes.remove_prefix(3);
    if (validUtf8(bytes))
        return std::string(bytes);
    std::string out;
    for (const char c : bytes)
        appendUtf8(out, static_cast<unsigned char>(c));
    return out;
}

std::vector<ImportedConnection> importMobaXterm(std::string_view raw) {
    const std::string text = toUtf8(raw);
    std::vector<ImportedConnection> out;
    bool inBookmarks = false;
    std::string folder;
    for (const auto& line : splitLines(text)) {
        const std::string t = trimmed(line);
        if (!t.empty() && t.front() == '[') {
            inBookmarks = lowered(t).rfind("[bookmarks", 0) == 0;
            folder.clear();
            continue;
        }
        const auto eq = t.find('=');
        if (!inBookmarks || eq == std::string::npos)
            continue;
        const std::string key = trimmed(t.substr(0, eq));
        const std::string value = trimmed(t.substr(eq + 1));
        if (lowered(key) == "subrep") {
            folder = value;
            std::replace(folder.begin(), folder.end(), '\\', '/');
            continue;
        }
        if (lowered(key) == "imgnum" || value.empty() || value.front() != '#')
            continue;
        // "#ícone#tipo%endereço%porta%usuário%..." e, depois de outro "#",
        // as opções do terminal.
        const auto parts = split(std::string_view(value).substr(1), '#');
        if (parts.size() < 2)
            continue;
        const auto f = split(parts[1], '%');
        int type = -1;
        std::from_chars(f[0].data(), f[0].data() + f[0].size(), type);
        const auto field = [&](std::size_t i) { return i < f.size() ? f[i] : std::string(); };
        ImportedConnection c;
        c.profile.name = key;
        c.profile.group = folder;
        c.profile.host = field(1);
        std::string user = field(3);
        // "[nome]" aponta para uma credencial guardada no MobaXterm.
        if (user.size() > 2 && user.front() == '[' && user.back() == ']') {
            user = user.substr(1, user.size() - 2);
            c.notes.emplace_back("credential");
        } else if (!user.empty() && (user.front() == '<' || user.front() == '[')) {
            user.clear();
        }
        c.profile.username = user;
        if (type == 0) {
            c.profile.port = portOf(field(2)).value_or(22);
            // Posições observadas em exportações, não documentadas pelo
            // MobaXterm: só viram aviso, para a pessoa conferir.
            if (!field(14).empty() && field(14) != "0" && field(14) != "-1")
                c.notes.emplace_back("key");
            if (!field(8).empty() && field(8) != "0" && field(8) != "-1" && !portOf(field(8)))
                c.notes.emplace_back("jump");
        } else if (type == 4) {
            c.kind = ImportedConnection::Kind::Rdp;
            c.profile.port = portOf(field(2)).value_or(3389);
        } else {
            c.kind = ImportedConnection::Kind::Unsupported;
            c.sourceType = mobaType(type);
        }
        out.push_back(std::move(c));
    }
    dropInvalid(out);
    return out;
}

std::vector<ImportedConnection> importPuttyReg(std::string_view raw) {
    std::vector<ImportedConnection> out;
    std::string name;
    std::map<std::string, std::string> values;
    const auto flush = [&] {
        if (!name.empty() && values.count("HostName") != 0 && !values["HostName"].empty())
            out.push_back(puttyConnection(name, values));
        name.clear();
        values.clear();
    };
    for (const auto& line : splitLines(toUtf8(raw))) {
        const std::string t = trimmed(line);
        if (!t.empty() && t.front() == '[') {
            flush();
            const auto pos = t.find("\\Sessions\\");
            if (pos != std::string::npos && t.back() == ']') {
                const std::string encoded = t.substr(pos + 10, t.size() - pos - 11);
                for (std::size_t i = 0; i < encoded.size(); ++i) {
                    if (encoded[i] == '%' && i + 2 < encoded.size()) {
                        name += static_cast<char>(std::strtol(encoded.substr(i + 1, 2).c_str(), nullptr, 16));
                        i += 2;
                    } else {
                        name += encoded[i];
                    }
                }
            }
            continue;
        }
        const auto sep = t.find("\"=");
        if (name.empty() || t.empty() || t.front() != '"' || sep == std::string::npos)
            continue;
        const std::string key = t.substr(1, sep - 1);
        const std::string value = t.substr(sep + 2);
        if (value.rfind("dword:", 0) == 0)
            values[key] = std::to_string(std::strtoul(value.substr(6).c_str(), nullptr, 16));
        else if (value.size() >= 2 && value.front() == '"')
            values[key] = value.substr(1, value.size() - 2);
    }
    flush();
    dropInvalid(out);
    return out;
}

std::vector<ImportedConnection> importPuttyDirectory(const std::filesystem::path& directory) {
    std::vector<ImportedConnection> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        const auto bytes = entry.is_regular_file(ec) ? core::readWholeFile(entry.path()) : std::nullopt;
        if (!bytes)
            continue;
        std::map<std::string, std::string> values;
        for (const auto& line : splitLines(*bytes))
            if (const auto eq = line.find('='); eq != std::string::npos)
                values[line.substr(0, eq)] = line.substr(eq + 1);
        std::string name;
        const std::string file = entry.path().filename().string();
        for (std::size_t i = 0; i < file.size(); ++i) {
            if (file[i] == '%' && i + 2 < file.size()) {
                name += static_cast<char>(std::strtol(file.substr(i + 1, 2).c_str(), nullptr, 16));
                i += 2;
            } else {
                name += file[i];
            }
        }
        if (!values["HostName"].empty())
            out.push_back(puttyConnection(name, values));
    }
    dropInvalid(out);
    return out;
}

std::vector<ImportedConnection> importSshConfig(const SshConfig& config) {
    std::vector<ImportedConnection> out;
    for (const auto& alias : config.aliases()) {
        const auto h = config.lookup(alias);
        ImportedConnection c;
        c.profile.name = alias;
        c.profile.host = h.hostName.empty() ? alias : h.hostName;
        c.profile.port = h.port == 0 ? 22 : h.port;
        c.profile.username = h.user;
        if (!h.identityFiles.empty())
            c.profile.identityFile = h.identityFiles.front();
        c.profile.compression = h.compression.value_or(false);
        if (h.serverAliveInterval)
            c.profile.keepAliveSeconds = std::clamp(*h.serverAliveInterval, 0, 3600);
        if (!h.proxyJump.empty())
            c.profile.jumps = split(h.proxyJump, ',');
        if (!h.proxyCommand.empty())
            c.notes.emplace_back("proxycommand");
        for (const auto& d : h.ignored)
            c.notes.push_back(d);
        out.push_back(std::move(c));
    }
    dropInvalid(out);
    return out;
}

std::vector<ImportedConnection> importConnections(std::string_view bytes) {
    const std::string text = toUtf8(bytes);
    if (text.find("\\Sessions\\") != std::string::npos && text.find("[HKEY_") != std::string::npos)
        return importPuttyReg(text);
    if (lowered(text).find("[bookmarks") != std::string::npos)
        return importMobaXterm(text);
    std::vector<ImportedConnection> out;
    for (auto& p : SshProfileStore::parseExport(text)) {
        ImportedConnection c;
        c.profile = std::move(p);
        out.push_back(std::move(c));
    }
    return out;
}

} // namespace zenor::ssh
