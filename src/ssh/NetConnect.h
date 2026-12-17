#pragma once

#include "ssh/SshConnection.h"

#include <string>

namespace zenor::ssh {

// Conexão TCP e proxies, sem a libssh: assim dá para cancelar a qualquer
// momento e dizer exatamente o que falhou (SSH-12, SSH-15).
struct NetResult {
    int fd = -1;
    SshFailure failure = SshFailure::None;
    std::string detail;
};

// cancelFd fica legível para interromper a espera.
[[nodiscard]] NetResult tcpConnect(const std::string& host, std::uint16_t port, int cancelFd);
// Negocia com o proxy já conectado em 'fd' (fecha em falha).
[[nodiscard]] NetResult proxyHandshake(int fd, ProxyKind kind, const std::string& host, std::uint16_t port,
                                       int cancelFd);
void setNonBlocking(int fd, bool enabled);
// Queda detectada pelo sistema quando nada é confirmado nesse tempo (SSH-10).
void setDeadPeerTimeout(int fd, int seconds);

} // namespace zenor::ssh
