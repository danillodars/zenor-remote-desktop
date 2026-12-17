#include "ssh/KnownHosts.h"

#include "core/Paths.h"
#include "core/Sha256.h"
#include "ssh/ConfFile.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <optional>
#include <sstream>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zenor::ssh {

namespace {

std::string sha1(std::string_view message) {
    std::array<std::uint32_t, 5> h{0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U};
    std::string data(message);
    const std::uint64_t bits = static_cast<std::uint64_t>(message.size()) * 8;
    data += static_cast<char>(0x80);
    while (data.size() % 64 != 56)
        data += '\0';
    for (int i = 7; i >= 0; --i)
        data += static_cast<char>((bits >> (i * 8)) & 0xFF);
    for (std::size_t off = 0; off < data.size(); off += 64) {
        std::array<std::uint32_t, 80> w{};
        for (std::size_t i = 0; i < 16; ++i)
            for (std::size_t b = 0; b < 4; ++b)
                w[i] = (w[i] << 8) | static_cast<unsigned char>(data[off + i * 4 + b]);
        for (std::size_t i = 16; i < 80; ++i)
            w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        auto [a, b, c, d, e] = h;
        for (std::size_t i = 0; i < 80; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5A827999U;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1U;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCU;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6U;
            }
            const std::uint32_t t = std::rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = std::rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }
    std::string out;
    for (const auto v : h)
        for (int i = 3; i >= 0; --i)
            out += static_cast<char>((v >> (i * 8)) & 0xFF);
    return out;
}

bool globMatch(std::string_view pattern, std::string_view text) {
    if (pattern.empty())
        return text.empty();
    if (pattern.front() == '*') {
        while (!pattern.empty() && pattern.front() == '*')
            pattern.remove_prefix(1);
        for (std::size_t i = 0; i <= text.size(); ++i)
            if (globMatch(pattern, text.substr(i)))
                return true;
        return false;
    }
    if (text.empty() || (pattern.front() != '?' && pattern.front() != text.front()))
        return false;
    return globMatch(pattern.substr(1), text.substr(1));
}

bool hostsMatch(const std::string& hosts, const std::string& name) {
    if (hosts.rfind("|1|", 0) == 0) {
        const auto sep = hosts.find('|', 3);
        if (sep == std::string::npos)
            return false;
        const std::string salt = base64Decode(std::string_view(hosts).substr(3, sep - 3));
        return hmacSha1(salt, name) == base64Decode(std::string_view(hosts).substr(sep + 1));
    }
    bool matched = false;
    std::istringstream in(hosts);
    for (std::string pattern; std::getline(in, pattern, ',');) {
        const bool negated = !pattern.empty() && pattern.front() == '!';
        if (globMatch(lowered(negated ? pattern.substr(1) : pattern), name)) {
            if (negated)
                return false;
            matched = true;
        }
    }
    return matched;
}

struct ParsedLine {
    std::string marker;
    std::string hosts;
    std::string type;
    std::string blob;
};

std::optional<ParsedLine> parseLine(const std::string& line) {
    std::istringstream in(line);
    ParsedLine p;
    if (!(in >> p.hosts) || p.hosts.front() == '#')
        return std::nullopt;
    if (p.hosts.front() == '@') {
        p.marker = p.hosts;
        if (!(in >> p.hosts))
            return std::nullopt;
    }
    if (!(in >> p.type >> p.blob))
        return std::nullopt;
    return p;
}

std::vector<ParsedLine> readParsed(const std::filesystem::path& file) {
    std::vector<ParsedLine> out;
    const auto bytes = core::readWholeFile(file);
    if (!bytes)
        return out;
    for (const auto& line : splitLines(*bytes))
        if (auto p = parseLine(line))
            out.push_back(std::move(*p));
    return out;
}

} // namespace

std::string hmacSha1(std::string_view key, std::string_view message) {
    std::string k = key.size() > 64 ? sha1(key) : std::string(key);
    k.resize(64, '\0');
    std::string inner = k;
    std::string outer = k;
    for (auto& c : inner)
        c = static_cast<char>(c ^ 0x36);
    for (auto& c : outer)
        c = static_cast<char>(c ^ 0x5C);
    return sha1(outer + sha1(inner + std::string(message)));
}

std::string base64Decode(std::string_view text) {
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : text) {
        int v = -1;
        if (c >= 'A' && c <= 'Z')
            v = c - 'A';
        else if (c >= 'a' && c <= 'z')
            v = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            v = c - '0' + 52;
        else if (c == '+')
            v = 62;
        else if (c == '/')
            v = 63;
        else
            continue;
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xFF);
        }
    }
    return out;
}

std::string base64Encode(std::string_view bytes) {
    static constexpr std::string_view table =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::size_t n = std::min<std::size_t>(3, bytes.size() - i);
        std::uint32_t v = 0;
        for (std::size_t j = 0; j < 3; ++j)
            v = (v << 8) | (j < n ? static_cast<unsigned char>(bytes[i + j]) : 0U);
        for (std::size_t j = 0; j < 4; ++j)
            out += j <= n ? table[(v >> (18 - 6 * j)) & 63] : '=';
    }
    return out;
}

std::string publicKeyFingerprint(const std::string& keyBlobBase64) {
    const std::string hex = core::sha256Hex(base64Decode(keyBlobBase64));
    std::string bytes;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
        bytes += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    std::string out = base64Encode(bytes);
    while (!out.empty() && out.back() == '=')
        out.pop_back();
    return "SHA256:" + out;
}

std::string knownHostsName(const std::string& host, std::uint16_t port) {
    const std::string h = lowered(host);
    return port == 22 ? h : "[" + h + "]:" + std::to_string(port);
}

KnownHosts::KnownHosts(std::filesystem::path userFile, std::vector<std::filesystem::path> globalFiles)
    : user_(std::move(userFile)), global_(std::move(globalFiles)) {
    if (user_.empty()) {
        user_ = core::homeDirectory() / ".ssh" / "known_hosts";
        if (global_.empty())
            global_ = {"/etc/ssh/ssh_known_hosts", "/etc/ssh/ssh_known_hosts2"};
    }
}

HostKeyCheck KnownHosts::check(const std::string& host, std::uint16_t port, const std::string& keyType,
                               const std::string& keyBlob) const {
    const std::string name = knownHostsName(host, port);
    HostKeyCheck out;
    bool trusted = false;
    auto files = global_;
    files.insert(files.begin(), user_);
    for (const auto& file : files) {
        for (const auto& p : readParsed(file)) {
            if (!hostsMatch(p.hosts, name))
                continue;
            const bool same = p.type == keyType && p.blob == keyBlob;
            if (p.marker == "@revoked") {
                if (same) {
                    out.verdict = HostKeyVerdict::Revoked;
                    return out;
                }
                continue;
            }
            if (!p.marker.empty()) // @cert-authority: certificados de host não são usados
                continue;
            if (same)
                trusted = true;
            else
                out.knownFingerprints.push_back(publicKeyFingerprint(p.blob));
        }
    }
    out.verdict = trusted                         ? HostKeyVerdict::Trusted
                  : out.knownFingerprints.empty() ? HostKeyVerdict::Unknown
                                                  : HostKeyVerdict::Changed;
    return out;
}

std::vector<std::string> KnownHosts::knownKeyTypes(const std::string& host, std::uint16_t port) const {
    const std::string name = knownHostsName(host, port);
    std::vector<std::string> out;
    auto files = global_;
    files.insert(files.begin(), user_);
    for (const auto& file : files)
        for (const auto& p : readParsed(file))
            if (p.marker.empty() && hostsMatch(p.hosts, name) &&
                std::find(out.begin(), out.end(), p.type) == out.end())
                out.push_back(p.type);
    return out;
}

bool KnownHosts::add(const std::string& host, std::uint16_t port, const std::string& keyType,
                     const std::string& keyBlob) {
    std::error_code ec;
    const auto dir = user_.parent_path();
    if (!std::filesystem::exists(dir, ec)) {
        std::filesystem::create_directories(dir, ec);
        std::filesystem::permissions(dir, std::filesystem::perms::owner_all, ec);
    }
    // Um arquivo editado à mão pode não terminar em quebra de linha.
    std::string line;
    if (const auto bytes = core::readWholeFile(user_); bytes && !bytes->empty() && bytes->back() != '\n')
        line = "\n";
    line += knownHostsName(host, port) + " " + keyType + " " + keyBlob + "\n";
    const int fd = ::open(user_.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    ssize_t written = -1;
    do {
        written = ::write(fd, line.data(), line.size());
    } while (written < 0 && errno == EINTR);
    return ::close(fd) == 0 && written == static_cast<ssize_t>(line.size());
}

bool KnownHosts::rewriteWithout(const std::vector<std::string>& removed) const {
    const auto bytes = core::readWholeFile(user_);
    if (!bytes)
        return false;
    std::string out;
    for (const auto& line : splitLines(*bytes))
        if (std::find(removed.begin(), removed.end(), line) == removed.end())
            out += line + "\n";
    // O arquivo pode ser um link simbólico (dotfiles): regrava o alvo.
    std::error_code ec;
    const auto target = std::filesystem::canonical(user_, ec);
    const auto& path = ec ? user_ : target;
    struct stat st {};
    const bool hadMode = ::stat(path.c_str(), &st) == 0;
    if (!core::writeFileAtomically(path, out))
        return false;
    if (hadMode)
        ::chmod(path.c_str(), st.st_mode & 0777);
    return true;
}

bool KnownHosts::replace(const std::string& host, std::uint16_t port, const std::string& keyType,
                         const std::string& keyBlob) {
    const std::string name = knownHostsName(host, port);
    std::vector<std::string> removed;
    if (const auto bytes = core::readWholeFile(user_)) {
        for (const auto& line : splitLines(*bytes)) {
            const auto p = parseLine(line);
            if (!p || !p->marker.empty() || !hostsMatch(p->hosts, name))
                continue;
            // Uma linha que vale para vários servidores fica: não é só deste.
            if (p->hosts.find_first_of("*?") == std::string::npos)
                removed.push_back(line);
        }
    }
    if (!removed.empty() && !rewriteWithout(removed))
        return false;
    return add(host, port, keyType, keyBlob);
}

std::vector<KnownHostEntry> KnownHosts::entries() const {
    std::vector<KnownHostEntry> out;
    const auto bytes = core::readWholeFile(user_);
    if (!bytes)
        return out;
    for (const auto& line : splitLines(*bytes)) {
        const auto p = parseLine(line);
        if (!p)
            continue;
        KnownHostEntry e;
        e.hashed = p->hosts.rfind("|1|", 0) == 0;
        e.hosts = e.hashed ? std::string() : p->hosts;
        e.keyType = p->type;
        e.fingerprint = publicKeyFingerprint(p->blob);
        e.line = line;
        e.revoked = p->marker == "@revoked";
        out.push_back(std::move(e));
    }
    return out;
}

bool KnownHosts::removeLine(const std::string& line) {
    return rewriteWithout({line});
}

} // namespace zenor::ssh
