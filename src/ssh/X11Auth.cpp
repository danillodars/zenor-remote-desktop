#include "ssh/X11Auth.h"

#include "ssh/ConfFile.h"
#include "ssh/NetConnect.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace zenor::ssh {

namespace {

// Roda o xauth e devolve a saída; vazio e code != 0 em falha.
std::string runXauth(const std::vector<std::string>& args, int& code) {
    code = 127;
    std::array<int, 2> out{};
    if (::pipe2(out.data(), O_CLOEXEC) != 0)
        return {};
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, out[1], 1);
    ::posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    ::posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    std::vector<char*> argv;
    std::string program = "xauth";
    argv.push_back(program.data());
    std::vector<std::string> copy = args;
    for (auto& a : copy)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "xauth", &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(out[1]);
    std::string text;
    if (rc == 0) {
        std::array<char, 1024> buffer{};
        for (;;) {
            pollfd p{out[0], POLLIN, 0};
            if (::poll(&p, 1, 5000) <= 0) {
                ::kill(pid, SIGKILL);
                break;
            }
            const ssize_t n = ::read(out[0], buffer.data(), buffer.size());
            if (n <= 0)
                break;
            text.append(buffer.data(), static_cast<std::size_t>(n));
        }
        int status = 0;
        ::waitpid(pid, &status, 0);
        code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    }
    ::close(out[0]);
    return text;
}

std::string cookieFrom(const std::string& listing) {
    for (const auto& line : splitLines(listing)) {
        std::istringstream in(line);
        std::string name;
        std::string protocol;
        std::string hex;
        if (in >> name >> protocol >> hex && protocol == "MIT-MAGIC-COOKIE-1")
            return hexToBytes(hex);
    }
    return {};
}

std::size_t padded(std::size_t n) {
    return (n + 3) & ~static_cast<std::size_t>(3);
}

} // namespace

std::string randomHex(std::size_t bytes) {
    std::string raw(bytes, '\0');
    std::size_t done = 0;
    while (done < bytes) {
        const ssize_t n = ::getrandom(raw.data() + done, bytes - done, 0);
        if (n > 0)
            done += static_cast<std::size_t>(n);
        else if (errno != EINTR)
            std::abort(); // sem números aleatórios não há cookie seguro
    }
    static constexpr std::string_view digits = "0123456789abcdef";
    std::string out;
    for (const char c : raw) {
        out += digits[static_cast<unsigned char>(c) >> 4];
        out += digits[static_cast<unsigned char>(c) & 15];
    }
    return out;
}

std::string hexToBytes(std::string_view hex) {
    std::string out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        unsigned v = 0;
        const auto [end, ec] = std::from_chars(hex.data() + i, hex.data() + i + 2, v, 16);
        if (ec != std::errc{} || end != hex.data() + i + 2)
            return {};
        out += static_cast<char>(v);
    }
    return out;
}

X11Display prepareX11(bool trusted) {
    X11Display d;
    const char* env = std::getenv("DISPLAY");
    const std::string name = env != nullptr ? env : "";
    const auto colon = name.rfind(':');
    if (colon == std::string::npos) {
        d.error = "no-display";
        return d;
    }
    const std::string numbers = name.substr(colon + 1);
    const auto dot = numbers.find('.');
    std::from_chars(numbers.data(), numbers.data() + std::min(dot, numbers.size()), d.display);
    if (dot != std::string::npos)
        std::from_chars(numbers.data() + dot + 1, numbers.data() + numbers.size(), d.screen);
    const std::string host = name.substr(0, colon);
    if (host.empty() || host == "unix")
        d.socketPath = "/tmp/.X11-unix/X" + std::to_string(d.display);
    else
        d.host = host;
    int code = 0;
    if (trusted) {
        d.realCookie = cookieFrom(runXauth({"list", name}, code));
        if (code == 127) {
            d.error = "no-xauth";
            return d;
        }
        // Sem cookie, o servidor X pode aceitar pelo usuário (Xwayland).
        d.ok = true;
        return d;
    }
    // O cookie restrito é gerado num arquivo à parte, para não trocar o da
    // sessão gráfica em ~/.Xauthority.
    std::string file = "/tmp/zenor-xauth-XXXXXX";
    const int fd = ::mkstemp(file.data());
    if (fd < 0) {
        d.error = "no-xauth";
        return d;
    }
    ::close(fd);
    runXauth({"-f", file, "generate", name, "MIT-MAGIC-COOKIE-1", "untrusted", "timeout", "0"}, code);
    const bool missing = code == 127;
    d.realCookie = cookieFrom(runXauth({"-f", file, "list", name}, code));
    ::unlink(file.c_str());
    if (missing)
        d.error = "no-xauth";
    else if (d.realCookie.empty())
        d.error = "no-untrusted";
    d.ok = d.error.empty();
    return d;
}

int connectX11(const X11Display& d) {
    if (d.socketPath.empty()) {
        const auto r = tcpConnect(d.host, static_cast<std::uint16_t>(6000 + d.display), -1);
        return r.fd;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (fd < 0 || d.socketPath.size() >= sizeof address.sun_path)
        return -1;
    std::memcpy(address.sun_path, d.socketPath.c_str(), d.socketPath.size() + 1);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        ::close(fd);
        return -1;
    }
    setNonBlocking(fd, true);
    return fd;
}

bool replaceX11Cookie(std::string& buffer, std::string_view fake, std::string_view real, bool& rejected) {
    rejected = false;
    if (buffer.size() < 12)
        return false;
    const bool big = buffer[0] == 'B';
    if (!big && buffer[0] != 'l') {
        rejected = true;
        return true;
    }
    const auto u16 = [&](std::size_t i) {
        const auto a = static_cast<unsigned char>(buffer[i]);
        const auto b = static_cast<unsigned char>(buffer[i + 1]);
        return static_cast<std::size_t>(big ? (a << 8) | b : a | (b << 8));
    };
    const std::size_t protoLength = u16(6);
    const std::size_t dataLength = u16(8);
    const std::size_t total = 12 + padded(protoLength) + padded(dataLength);
    if (buffer.size() < total)
        return false;
    const std::string_view proto = std::string_view(buffer).substr(12, protoLength);
    const std::string_view data = std::string_view(buffer).substr(12 + padded(protoLength), dataLength);
    if (proto != "MIT-MAGIC-COOKIE-1" || data != fake) {
        rejected = true;
        return true;
    }
    // Sem cookie local a mensagem segue sem autenticação.
    const std::string protoOut = real.empty() ? std::string() : std::string(proto);
    std::string head = buffer.substr(0, 12);
    const auto put16 = [&](std::size_t i, std::size_t v) {
        head[i + (big ? 0 : 1)] = static_cast<char>(v >> 8);
        head[i + (big ? 1 : 0)] = static_cast<char>(v & 0xFF);
    };
    put16(6, protoOut.size());
    put16(8, real.size());
    std::string out = head + protoOut;
    out.resize(12 + padded(protoOut.size()), '\0');
    out += real;
    out.resize(12 + padded(protoOut.size()) + padded(real.size()), '\0');
    buffer = out + buffer.substr(total);
    return true;
}

} // namespace zenor::ssh
