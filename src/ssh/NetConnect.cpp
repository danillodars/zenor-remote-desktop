#include "ssh/NetConnect.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace zenor::ssh {

namespace {

constexpr int kConnectTimeoutMs = 15000;
using Clock = std::chrono::steady_clock;

enum class Wait { Ready, Timeout, Canceled };

Wait waitFor(int fd, short events, int cancelFd, int timeoutMs) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0)
            return Wait::Timeout;
        std::array<pollfd, 2> p{{{fd, events, 0}, {cancelFd, POLLIN, 0}}};
        const int n = ::poll(p.data(), cancelFd >= 0 ? 2 : 1, static_cast<int>(left));
        if (n < 0 && errno == EINTR)
            continue;
        if (cancelFd >= 0 && p[1].revents != 0)
            return Wait::Canceled;
        return n > 0 ? Wait::Ready : Wait::Timeout;
    }
}

NetResult failed(int fd, SshFailure failure, std::string detail) {
    if (fd >= 0)
        ::close(fd);
    return {-1, failure, std::move(detail)};
}

SshFailure fromErrno(int error) {
    switch (error) {
    case ECONNREFUSED:
        return SshFailure::PortClosed;
    case ETIMEDOUT:
        return SshFailure::Timeout;
    default:
        return SshFailure::Unreachable;
    }
}

bool sendAll(int fd, const std::string& data, int cancelFd) {
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::send(fd, data.data() + done, data.size() - done, MSG_NOSIGNAL);
        if (n > 0) {
            done += static_cast<std::size_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (waitFor(fd, POLLOUT, cancelFd, kConnectTimeoutMs) != Wait::Ready)
                return false;
        } else {
            return false;
        }
    }
    return true;
}

bool receiveExactly(int fd, std::string& out, std::size_t count, int cancelFd) {
    out.clear();
    while (out.size() < count) {
        std::array<char, 512> buffer{};
        const std::size_t want = std::min(buffer.size(), count - out.size());
        const ssize_t n = ::recv(fd, buffer.data(), want, 0);
        if (n > 0)
            out.append(buffer.data(), static_cast<std::size_t>(n));
        else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (waitFor(fd, POLLIN, cancelFd, kConnectTimeoutMs) != Wait::Ready)
                return false;
        } else {
            return false;
        }
    }
    return true;
}

} // namespace

void setNonBlocking(int fd, bool enabled) {
    const int flags = ::fcntl(fd, F_GETFL);
    ::fcntl(fd, F_SETFL, enabled ? flags | O_NONBLOCK : flags & ~O_NONBLOCK);
}

void setDeadPeerTimeout(int fd, int seconds) {
    const unsigned ms = static_cast<unsigned>(seconds) * 1000U;
    ::setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &ms, sizeof ms);
}

NetResult tcpConnect(const std::string& host, std::uint16_t port, int cancelFd) {
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_ADDRCONFIG;
    addrinfo* list = nullptr;
    int rc = ::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list);
    if (rc != 0) { // sem rede além do loopback, AI_ADDRCONFIG esconde o ::1
        hints.ai_flags = 0;
        rc = ::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list);
    }
    if (rc != 0)
        return failed(-1, SshFailure::Dns, ::gai_strerror(rc));
    NetResult last = failed(-1, SshFailure::Unreachable, {});
    for (const addrinfo* a = list; a != nullptr; a = a->ai_next) {
        const int fd = ::socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
        if (fd < 0)
            continue;
        int error = ::connect(fd, a->ai_addr, a->ai_addrlen) == 0 ? 0 : errno;
        if (error == EINPROGRESS) {
            const Wait w = waitFor(fd, POLLOUT, cancelFd, kConnectTimeoutMs);
            if (w == Wait::Canceled) {
                last = failed(fd, SshFailure::Canceled, {});
                break;
            }
            socklen_t size = sizeof error;
            if (w == Wait::Timeout)
                error = ETIMEDOUT;
            else
                ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size);
        }
        if (error == 0) {
            const int on = 1;
            ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
            ::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
            last = {fd, SshFailure::None, {}};
            break;
        }
        last = failed(fd, fromErrno(error), std::strerror(error));
    }
    ::freeaddrinfo(list);
    return last;
}

NetResult proxyHandshake(int fd, ProxyKind kind, const std::string& host, std::uint16_t port, int cancelFd) {
    const auto bad = [&](const std::string& why) { return failed(fd, SshFailure::Proxy, why); };
    std::string in;
    if (kind == ProxyKind::Http) {
        const std::string target =
            (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port);
        if (!sendAll(fd, "CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n\r\n", cancelFd))
            return bad("connection lost");
        std::string head;
        while (head.size() < 16384 &&
               (head.size() < 4 || head.compare(head.size() - 4, 4, "\r\n\r\n") != 0)) {
            // Byte a byte: o que vem depois do cabeçalho já é do SSH.
            if (!receiveExactly(fd, in, 1, cancelFd))
                return bad("no answer");
            head += in;
        }
        const std::string status = head.substr(0, head.find('\r'));
        if (status.rfind("HTTP/1.", 0) != 0 || status.size() < 12 || status[9] != '2')
            return bad(status);
        return {fd, SshFailure::None, {}};
    }
    if (host.size() > 255)
        return bad("name too long");
    if (!sendAll(fd, std::string("\x05\x01\x00", 3), cancelFd) || !receiveExactly(fd, in, 2, cancelFd))
        return bad("no answer");
    if (in[0] != 5 || in[1] != 0)
        return bad("authentication required");
    std::string request("\x05\x01\x00\x03", 4);
    request += static_cast<char>(host.size());
    request += host;
    request += static_cast<char>(port >> 8);
    request += static_cast<char>(port & 0xFF);
    if (!sendAll(fd, request, cancelFd) || !receiveExactly(fd, in, 4, cancelFd))
        return bad("no answer");
    if (in[0] != 5 || in[1] != 0)
        return bad("refused (" + std::to_string(static_cast<int>(in[1])) + ")");
    std::size_t rest = 0;
    if (in[3] == 1)
        rest = 4;
    else if (in[3] == 4)
        rest = 16;
    else if (receiveExactly(fd, in, 1, cancelFd))
        rest = static_cast<unsigned char>(in[0]);
    if (!receiveExactly(fd, in, rest + 2, cancelFd))
        return bad("no answer");
    return {fd, SshFailure::None, {}};
}

} // namespace zenor::ssh
