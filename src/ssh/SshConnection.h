#pragma once

#include "ssh/FileTransfer.h"
#include "ssh/KnownHosts.h"
#include "ssh/SftpClient.h"
#include "ssh/SshProfile.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

enum class SshState : std::uint8_t { Idle, Connecting, Verifying, Authenticating, Connected, Closed };

enum class SshFailure : std::uint8_t {
    None, // encerrada a pedido, ou o servidor fechou depois do fim do terminal
    Dns,
    Unreachable,
    PortClosed,
    Timeout,
    Proxy,
    Protocol,   // o outro lado não fala SSH, ou a negociação falhou
    Algorithms, // sem algoritmo em comum (equipamento antigo, SSH-16)
    HostKeyRejected,
    HostKeyRevoked,
    AuthRejected,  // senha ou chave recusada
    NoAuthMethods, // o servidor não aceita nada do que o Zenor oferece
    Canceled,
    NetworkLost,
    ServerClosed,
    Internal,
};
[[nodiscard]] const char* sshFailureId(SshFailure failure);

struct HostKeyQuestion {
    std::string host;
    std::uint16_t port = 22;
    bool jump = false;
    std::string keyType;
    std::string fingerprint;
    bool changed = false;
    std::vector<std::string> knownFingerprints;
};
enum class HostKeyAnswer : std::uint8_t { Reject, Once, Save };

struct AuthPrompt {
    std::string text;
    bool echo = false;
};
struct AuthQuestion {
    enum class Kind : std::uint8_t { UserName, Password, KeyPassphrase, Interactive };
    Kind kind = Kind::Password;
    std::string host;
    std::uint16_t port = 22;
    std::string user;
    std::string target; // chave no cofre
    bool jump = false;
    bool retry = false; // a resposta anterior foi recusada
    std::string keyFile;
    std::string title;       // texto do servidor (Interactive)
    std::string instruction; // texto do servidor
    std::vector<AuthPrompt> prompts;
};
struct AuthAnswer {
    bool accepted = false;
    std::vector<std::string> values; // apagados da memória depois do uso
};

struct SshClosed {
    SshFailure failure = SshFailure::None;
    std::string detail;   // técnico, do sistema ou da libssh
    std::string jumpHost; // servidor de salto que falhou; vazio = o destino
};

enum class TunnelKind : std::uint8_t { Local = 0, Remote = 1, Dynamic = 2 };
struct TunnelSpec {
    std::uint64_t id = 0;
    TunnelKind kind = TunnelKind::Local;
    std::string bindAddress = "127.0.0.1";
    std::uint16_t listenPort = 0; // 0 = uma livre
    std::string targetHost;
    std::uint16_t targetPort = 0;
    // Só no Dynamic: exige usuário e senha (proxy interno das conexões RDP).
    std::string socksUser;
    std::string socksPassword;
};
struct TunnelStatus {
    std::uint64_t id = 0;
    bool active = false;
    std::uint16_t boundPort = 0;
    std::uint32_t connections = 0;
    std::uint64_t bytesIn = 0; // do servidor para cá
    std::uint64_t bytesOut = 0;
    std::string error; // "in-use", "permission", "refused", "address"
};

struct ShellRequest {
    int cols = 80;
    int rows = 24;
    std::string command; // vazio = shell de login
    std::vector<std::string> environment;
    bool agentForwarding = false;
    bool x11 = false;
    bool x11Trusted = false;
};

// Callbacks na thread da conexão. onHostKey e onAuth esperam a resposta do
// usuário; a interface deve responder também ao cancelar.
struct SshCallbacks {
    std::function<void(SshState)> onState;
    std::function<HostKeyAnswer(const HostKeyQuestion&)> onHostKey;
    std::function<AuthAnswer(const AuthQuestion&)> onAuth;
    std::function<void(const SshClosed&)> onClosed;
    std::function<void(const TunnelStatus&)> onTunnel;
};

struct SshConnectOptions {
    SshProfile profile;
    std::vector<SshProfile> jumps;        // já resolvidos, na ordem
    std::filesystem::path knownHostsFile; // vazio = ~/.ssh/known_hosts
    bool isJump = false;
};

// Canal de terminal ou de comando. Os métodos rodam na thread da conexão.
struct ChannelEvents {
    std::function<void(bool ok, const std::string& error)> opened;
    std::function<void(std::string_view data, bool isError)> data;
    std::function<void(int exitStatus)> closed; // -1 = sem código (queda)
    // Só com X11 pedido: o motivo de não funcionar (o de X11Display, ou
    // "refused" quando o servidor não deixa). Vazio = funcionando.
    std::function<void(const std::string& problem)> x11;
};

// Uma conexão SSH com a libssh (PRD SSH, 7.1). Um laço, numa thread própria,
// atende todos os canais: terminal, comandos, SFTP, túneis, X11 e agente.
//
// A thread mantém vivo o que usa: stop() só avisa e volta na hora, mesmo no
// meio de uma consulta de DNS. Antes de o programa terminar, shutdownAll().
class SshConnection {
  public:
    using ChannelId = std::uint64_t;

    SshConnection();
    ~SshConnection();
    SshConnection(const SshConnection&) = delete;
    SshConnection& operator=(const SshConnection&) = delete;

    void start(SshConnectOptions options, SshCallbacks callbacks);
    void stop();
    // Espera as threads de conexões paradas terminarem.
    static void shutdownAll(std::chrono::milliseconds timeout);

    // Executa na thread da conexão, se ela ainda estiver conectada.
    void post(std::function<void(SshConnection&)> task);

    // --- Só dentro de post() ou dos callbacks, com a conexão estabelecida ---
    ChannelId openShell(const ShellRequest& request, ChannelEvents events);
    ChannelId exec(const std::string& command, ChannelEvents events);
    void write(ChannelId channel, std::string_view data);
    void sendEof(ChannelId channel);
    void resize(ChannelId channel, int cols, int rows);
    void closeChannel(ChannelId channel);
    // Abre o SFTP na primeira vez; nulo na resposta = o servidor não oferece.
    void withSftp(std::function<void(SftpClient*)> ready);
    [[nodiscard]] FileTransferEngine* transfers();
    void setTransferCallbacks(FileTransferEngine::Callbacks callbacks);
    void addTunnel(const TunnelSpec& spec);
    void removeTunnel(std::uint64_t id);

    // Um par de sockets ligado a servidor:porta pelo outro lado; o descritor
    // passa a ser de quem chama. Seguro de qualquer thread; espera a abertura.
    [[nodiscard]] int openStream(const std::string& host, std::uint16_t port, std::string& error);

    struct Impl;

  private:
    std::shared_ptr<Impl> impl_;
};

// Executa um comando local ligado a um par de sockets (ProxyCommand).
[[nodiscard]] int spawnProxyCommand(const std::string& command);
// Versão da libssh carregada.
[[nodiscard]] std::string libsshVersion();

void wipeSecret(std::string& secret);

} // namespace zenor::ssh
