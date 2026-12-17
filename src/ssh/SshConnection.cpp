#include "ssh/SshConnection.h"

#include "core/DiagnosticLog.h"
#include "core/Paths.h"
#include "ssh/NetConnect.h"
#include "ssh/X11Auth.h"

#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#include <libssh/server.h> // ssh_send_keepalive

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace zenor::ssh {

using Clock = std::chrono::steady_clock;

namespace {

void logLine(const char* level, const std::string& text) {
    auto& log = core::DiagnosticLog::instance();
    if (log.enabled())
        log.write(level, "ssh", text);
}

// Registro das threads vivas, para shutdownAll().
struct Registry {
    std::mutex mutex;
    std::condition_variable changed;
    int running = 0;
    std::list<std::weak_ptr<SshConnection::Impl>> connections;
};
Registry& registry() {
    static auto* r = new Registry; // nunca destruído: as threads podem sobreviver ao main
    return *r;
}

void initLibssh() {
    static std::once_flag once;
    std::call_once(once, [] { ssh_init(); });
    // O nível e o destino do log valem por thread na libssh.
    ssh_set_log_callback([](int priority, const char* function, const char* buffer, void*) {
        // Só avisos e eventos de protocolo: nos níveis acima a libssh despeja
        // pacotes.
        if (priority <= SSH_LOG_PROTOCOL)
            logLine(priority <= SSH_LOG_WARNING ? "WARN" : "DEBUG", std::string(function) + ": " + buffer);
    });
    ssh_set_log_level(core::DiagnosticLog::instance().enabled() ? SSH_LOG_PROTOCOL : SSH_LOG_NONE);
}

std::string keyTypeName(ssh_key key) {
    const auto type = ssh_key_type(key);
    if (type == SSH_KEYTYPE_ECDSA_P256 || type == SSH_KEYTYPE_ECDSA_P384 || type == SSH_KEYTYPE_ECDSA_P521)
        return ssh_pki_key_ecdsa_name(key);
    const char* name = ssh_key_type_to_char(type);
    return name != nullptr ? name : "";
}

constexpr std::size_t kChunk = 32768;
constexpr std::size_t kMaxQueued = 1024 * 1024; // para de ler um lado se o outro não escoa

} // namespace

const char* sshFailureId(SshFailure failure) {
    switch (failure) {
    case SshFailure::None:
        return "none";
    case SshFailure::Dns:
        return "dns";
    case SshFailure::Unreachable:
        return "unreachable";
    case SshFailure::PortClosed:
        return "port-closed";
    case SshFailure::Timeout:
        return "timeout";
    case SshFailure::Proxy:
        return "proxy";
    case SshFailure::Protocol:
        return "protocol";
    case SshFailure::Algorithms:
        return "algorithms";
    case SshFailure::HostKeyRejected:
        return "hostkey-rejected";
    case SshFailure::HostKeyRevoked:
        return "hostkey-revoked";
    case SshFailure::AuthRejected:
        return "auth-rejected";
    case SshFailure::NoAuthMethods:
        return "no-auth-methods";
    case SshFailure::Canceled:
        return "canceled";
    case SshFailure::NetworkLost:
        return "network-lost";
    case SshFailure::ServerClosed:
        return "server-closed";
    case SshFailure::Internal:
        break;
    }
    return "internal";
}

std::string libsshVersion() {
    return ssh_version(0);
}

void wipeSecret(std::string& secret) {
    volatile char* p = secret.data();
    for (std::size_t i = 0; i < secret.size(); ++i)
        p[i] = 0;
    secret.clear();
}

int spawnProxyCommand(const std::string& command) {
    std::array<int, 2> pair{};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair.data()) != 0)
        return -1;
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, pair[1], 0);
    ::posix_spawn_file_actions_adddup2(&actions, pair[1], 1);
    std::string shell = "/bin/sh";
    std::string flag = "-c";
    std::string text = "exec " + command;
    std::array<char*, 4> argv{shell.data(), flag.data(), text.data(), nullptr};
    pid_t pid = -1;
    const int rc = ::posix_spawn(&pid, "/bin/sh", &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(pair[1]);
    if (rc != 0) {
        ::close(pair[0]);
        return -1;
    }
    // O processo termina quando o socket fecha; alguém precisa recolhê-lo.
    std::thread([pid] {
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
    }).detach();
    return pair[0];
}

// --- Implementação ------------------------------------------------------------

struct Channel {
    SshConnection::ChannelId id = 0;
    ssh_channel handle = nullptr;
    // Passos da abertura; cada um devolve SSH_OK, SSH_AGAIN ou SSH_ERROR.
    std::deque<std::function<int()>> steps;
    bool ready = false;
    bool failed = false;
    ChannelEvents events;
    std::string out;
    std::size_t outPos = 0;
    bool wantEof = false;
    bool eofSent = false;
    bool remoteEof = false;
    bool closing = false;

    // Ligação a um socket local (túnel, X11, agente, salto).
    int fd = -1;
    bool fdConnecting = false;
    bool fdEof = false;
    bool fdWriteClosed = false;
    std::string toFd;
    std::size_t toFdPos = 0;
    std::uint64_t tunnel = 0;
    bool x11 = false; // a primeira mensagem ainda não passou
    std::string x11Head;

    [[nodiscard]] std::size_t queuedOut() const { return out.size() - outPos; }
    [[nodiscard]] std::size_t queuedFd() const { return toFd.size() - toFdPos; }
};

// Cliente do proxy SOCKS que ainda não disse aonde quer ir.
struct SocksClient {
    int fd = -1;
    std::uint64_t tunnel = 0;
    std::string in;
    int stage = 0; // 0 saudação, 1 senha, 2 pedido
    Clock::time_point since = Clock::now();
};

struct Tunnel {
    TunnelSpec spec;
    TunnelStatus status;
    int listenFd = -1;
    int remoteStep = 0; // encaminhamento remoto: 1 = pedindo, 2 = ativo
    bool changed = false;
};

struct SshConnection::Impl {
    SshConnection* facade = nullptr; // só dentro da thread
    SshConnectOptions options;
    SshCallbacks callbacks;

    std::atomic<bool> stopping{false};
    int wakeFd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    std::mutex mutex; // tasks, accepting, transportFd
    std::deque<std::function<void(SshConnection&)>> tasks;
    bool accepting = true;
    int transportFd = -1; // para interromper a libssh no meio de uma espera

    // Daqui para baixo, só na thread da conexão.
    ssh_session session = nullptr;
    ssh_event event = nullptr;
    ssh_callbacks_struct sessionCallbacks{};
    ssh_counter_struct received{};
    std::unique_ptr<SshConnection> jump;
    std::shared_ptr<std::optional<SshClosed>> jumpEnd;
    std::map<ChannelId, std::unique_ptr<Channel>> channels;
    ChannelId nextChannel = 1;
    std::map<std::uint64_t, Tunnel> tunnels;
    std::list<SocksClient> socks;
    X11Display x11;
    std::string x11Fake;
    Clock::time_point lastKeepAlive = Clock::now();
    Clock::time_point lastReceived = Clock::now();
    bool keepAlivePending = false; // a libssh trata um pedido global por vez
    bool forwardPending = false;

    std::unique_ptr<SftpClient> sftp;
    std::unique_ptr<FileTransferEngine> engine;
    FileTransferEngine::Callbacks transferCallbacks;
    std::vector<std::function<void(SftpClient*)>> sftpWaiting;
    bool sftpRequested = false;
    bool sftpFailed = false;

    SshClosed end;
    bool userShellClosed = false;

    ~Impl() {
        if (wakeFd >= 0)
            ::close(wakeFd);
    }

    void wake() const {
        const std::uint64_t one = 1;
        (void)!::write(wakeFd, &one, sizeof one);
    }

    void state(SshState s) const {
        if (callbacks.onState)
            callbacks.onState(s);
    }

    [[nodiscard]] std::string sessionError() const {
        const char* text = session != nullptr ? ssh_get_error(session) : nullptr;
        return text != nullptr ? text : "";
    }

    void run();
    bool connectTransport();
    bool connectSession();
    bool verifyHost();
    bool authenticate();
    enum class AuthStep : std::uint8_t { Success, Partial, Denied, Failed };
    AuthStep fromAuth(int rc);
    AuthStep authKeys(bool& canceled);
    AuthStep authKeyFile(const std::string& path, bool explicitKey, bool& canceled);
    AuthStep authInteractive(bool& canceled);
    AuthStep authPassword(bool& canceled);
    [[nodiscard]] AuthQuestion question(AuthQuestion::Kind kind) const;
    AuthAnswer ask(const AuthQuestion& q) const {
        return callbacks.onAuth && !stopping ? callbacks.onAuth(q) : AuthAnswer{};
    }

    void loop();
    void runTasks();
    bool driveChannel(Channel& c);
    void finishChannel(Channel& c, int status);
    bool pumpFd(Channel& c);
    void acceptLocal(Tunnel& t);
    bool driveSocks(SocksClient& s, bool& done);
    void driveRemoteTunnels();
    void openTunnelChannel(int fd, std::uint64_t tunnel, const std::string& host, std::uint16_t port,
                           const std::string& greeting, const std::string& refusal);
    Channel& newChannel();
    Channel& bridge(ssh_channel handle, int fd, std::uint64_t tunnel);
    void startTunnel(const TunnelSpec& spec);
    void stopTunnel(std::uint64_t id);
    void publish(Tunnel& t) const {
        t.changed = false;
        if (callbacks.onTunnel)
            callbacks.onTunnel(t.status);
    }
    void cleanup();
};

void SshConnection::Impl::run() {
    initLibssh();
    state(SshState::Connecting);
    const bool ok = connectTransport() && connectSession() && verifyHost() && authenticate();
    if (ok && !stopping) {
        logLine("INFO", "conexão estabelecida");
        state(SshState::Connected);
        loop();
    }
    if (stopping && end.failure != SshFailure::None)
        end = {SshFailure::Canceled, {}, {}};
    cleanup();
    if (end.failure != SshFailure::None && jumpEnd && *jumpEnd) {
        // A causa está no servidor de salto, não no destino.
        const auto& j = **jumpEnd;
        if (j.failure != SshFailure::None && end.failure != SshFailure::Canceled)
            end = {j.failure, j.detail, j.jumpHost.empty() ? options.jumps.back().address() : j.jumpHost};
    }
    logLine("INFO", std::string("conexão encerrada: ") + sshFailureId(end.failure) +
                        (end.detail.empty() ? "" : " (" + end.detail + ")"));
    state(SshState::Closed);
    if (callbacks.onClosed)
        callbacks.onClosed(end);
    callbacks = {};
}

bool SshConnection::Impl::connectTransport() {
    const auto& p = options.profile;
    int fd = -1;
    const auto take = [&](const NetResult& r) {
        if (r.fd < 0)
            end = {r.failure, r.detail, {}};
        fd = r.fd;
        return fd >= 0;
    };
    if (!options.jumps.empty()) {
        // O último salto é quem alcança o destino; os anteriores são os
        // saltos dele. Cada um é uma conexão completa, com a sua identidade
        // conferida e a sua senha (SSH-08).
        SshConnectOptions o;
        o.profile = options.jumps.back();
        o.jumps.assign(options.jumps.begin(), options.jumps.end() - 1);
        o.knownHostsFile = options.knownHostsFile;
        o.isJump = true;
        jump = std::make_unique<SshConnection>();
        jumpEnd = std::make_shared<std::optional<SshClosed>>();
        struct Ready {
            std::mutex mutex;
            std::condition_variable changed;
            bool connected = false;
            bool closed = false;
        };
        const auto ready = std::make_shared<Ready>();
        SshCallbacks c;
        c.onHostKey = callbacks.onHostKey;
        c.onAuth = callbacks.onAuth;
        c.onState = [ready](SshState s) {
            if (s != SshState::Connected)
                return;
            const std::lock_guard lock(ready->mutex);
            ready->connected = true;
            ready->changed.notify_all();
        };
        c.onClosed = [ready, result = jumpEnd](const SshClosed& closed) {
            const std::lock_guard lock(ready->mutex);
            *result = closed;
            ready->closed = true;
            ready->changed.notify_all();
        };
        jump->start(std::move(o), std::move(c));
        {
            std::unique_lock lock(ready->mutex);
            while (!ready->connected && !ready->closed) {
                ready->changed.wait_for(lock, std::chrono::milliseconds(100));
                if (stopping)
                    break;
            }
            if (stopping || !ready->connected) {
                end = {stopping ? SshFailure::Canceled : SshFailure::Unreachable, {}, {}};
                return false;
            }
        }
        std::string error;
        fd = jump->openStream(p.host, p.port, error);
        if (fd < 0) {
            end = {stopping ? SshFailure::Canceled : SshFailure::Unreachable, error, {}};
            return false;
        }
    } else if (!p.proxyCommand.empty()) {
        fd = spawnProxyCommand(p.proxyCommand);
        if (fd < 0) {
            end = {SshFailure::Proxy, std::strerror(errno), {}};
            return false;
        }
    } else if (p.proxyKind != ProxyKind::None) {
        auto r = tcpConnect(p.proxyHost, p.proxyPort, wakeFd);
        if (r.fd < 0) {
            r.detail = p.proxyHost + ": " + r.detail;
            if (r.failure != SshFailure::Canceled)
                r.failure = SshFailure::Proxy;
        } else {
            r = proxyHandshake(r.fd, p.proxyKind, p.host, p.port, wakeFd);
        }
        if (!take(r))
            return false;
    } else if (!take(tcpConnect(p.host, p.port, wakeFd))) {
        return false;
    }
    setNonBlocking(fd, false);
    if (p.keepAliveSeconds > 0)
        setDeadPeerTimeout(fd, 2 * p.keepAliveSeconds); // sem efeito em socket local (salto)
    const std::lock_guard lock(mutex);
    transportFd = fd;
    return !stopping;
}

bool SshConnection::Impl::connectSession() {
    const auto& p = options.profile;
    session = ssh_new();
    if (session == nullptr) {
        ::close(transportFd);
        end = {SshFailure::Internal, "ssh_new", {}};
        return false;
    }
    const auto set = [&](ssh_options_e option, const void* value) {
        ssh_options_set(session, option, value);
    };
    const int no = 0;
    const bool off = false;
    const unsigned port = p.port;
    const long timeout = 30;
    // O Zenor lê o ~/.ssh/config por conta própria: a libssh rodaria "Match
    // exec" sem perguntar.
    set(SSH_OPTIONS_PROCESS_CONFIG, &off);
    set(SSH_OPTIONS_HOST, p.host.c_str());
    set(SSH_OPTIONS_PORT, &port);
    set(SSH_OPTIONS_USER, p.username.c_str());
    set(SSH_OPTIONS_FD, &transportFd);
    set(SSH_OPTIONS_TIMEOUT, &timeout);
    set(SSH_OPTIONS_GSSAPI_AUTH, &no);
    set(SSH_OPTIONS_COMPRESSION, p.compression ? "yes" : "no");
    // A conferência é do KnownHosts; a libssh não grava nada.
    set(SSH_OPTIONS_KNOWNHOSTS, "/dev/null");
    set(SSH_OPTIONS_GLOBAL_KNOWNHOSTS, "/dev/null");

    // Tipos de chave já conhecidos primeiro (ver KnownHosts::knownKeyTypes).
    std::vector<std::string> keys;
    const auto push = [&](const std::string& k) {
        if (std::find(keys.begin(), keys.end(), k) == keys.end())
            keys.push_back(k);
    };
    for (const auto& type : KnownHosts(options.knownHostsFile).knownKeyTypes(p.host, p.port)) {
        if (type == "ssh-rsa") {
            push("rsa-sha2-512");
            push("rsa-sha2-256");
        } else if (type == "ssh-ed25519" || type.rfind("ecdsa-sha2-nistp", 0) == 0) {
            push(type);
        }
    }
    for (const char* k : {"ssh-ed25519", "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp384", "ecdsa-sha2-nistp521",
                          "rsa-sha2-512", "rsa-sha2-256"})
        push(k);
    std::string kex = "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,ecdh-sha2-nistp384,"
                      "ecdh-sha2-nistp521,diffie-hellman-group18-sha512,diffie-hellman-group16-sha512,"
                      "diffie-hellman-group-exchange-sha256,diffie-hellman-group14-sha256";
    std::string ciphers = "chacha20-poly1305@openssh.com,aes256-gcm@openssh.com,aes128-gcm@openssh.com,"
                          "aes256-ctr,aes192-ctr,aes128-ctr";
    std::string macs =
        "hmac-sha2-256-etm@openssh.com,hmac-sha2-512-etm@openssh.com,hmac-sha2-256,hmac-sha2-512";
    if (p.legacyAlgorithms) { // SSH-16: só quando a pessoa liga nesta conexão
        push("ssh-rsa");
        kex += ",diffie-hellman-group14-sha1,diffie-hellman-group1-sha1";
        ciphers += ",aes256-cbc,aes128-cbc,3des-cbc";
        macs += ",hmac-sha1";
        const int small = 1024;
        set(SSH_OPTIONS_RSA_MIN_SIZE, &small);
    }
    std::string hostKeys;
    for (const auto& k : keys)
        hostKeys += (hostKeys.empty() ? "" : ",") + k;
    set(SSH_OPTIONS_HOSTKEYS, hostKeys.c_str());
    set(SSH_OPTIONS_PUBLICKEY_ACCEPTED_TYPES, hostKeys.c_str());
    set(SSH_OPTIONS_KEY_EXCHANGE, kex.c_str());
    set(SSH_OPTIONS_CIPHERS_C_S, ciphers.c_str());
    set(SSH_OPTIONS_CIPHERS_S_C, ciphers.c_str());
    set(SSH_OPTIONS_HMAC_C_S, macs.c_str());
    set(SSH_OPTIONS_HMAC_S_C, macs.c_str());

    if (ssh_connect(session) == SSH_OK)
        return true;
    const std::string error = sessionError();
    const std::string low = lowered(error);
    SshFailure failure = SshFailure::Protocol;
    if (low.find("no match for method") != std::string::npos || low.find("kex error") != std::string::npos)
        failure = SshFailure::Algorithms;
    else if (low.find("timeout") != std::string::npos)
        failure = SshFailure::Timeout;
    end = {failure, error, {}};
    return false;
}

bool SshConnection::Impl::verifyHost() {
    state(SshState::Verifying);
    const auto& p = options.profile;
    ssh_key key = nullptr;
    char* base64 = nullptr;
    if (ssh_get_server_publickey(session, &key) != SSH_OK ||
        ssh_pki_export_pubkey_base64(key, &base64) != SSH_OK) {
        ssh_key_free(key);
        end = {SshFailure::Protocol, sessionError(), {}};
        return false;
    }
    const std::string blob = base64;
    const std::string type = keyTypeName(key);
    ssh_string_free_char(base64);
    ssh_key_free(key);

    KnownHosts known(options.knownHostsFile);
    const auto check = known.check(p.host, p.port, type, blob);
    if (check.verdict == HostKeyVerdict::Trusted)
        return true;
    if (check.verdict == HostKeyVerdict::Revoked) {
        end = {SshFailure::HostKeyRevoked, publicKeyFingerprint(blob), {}};
        return false;
    }
    HostKeyQuestion q;
    q.host = p.host;
    q.port = p.port;
    q.jump = options.isJump;
    q.keyType = type;
    q.fingerprint = publicKeyFingerprint(blob);
    q.changed = check.verdict == HostKeyVerdict::Changed;
    q.knownFingerprints = check.knownFingerprints;
    const auto answer = callbacks.onHostKey && !stopping ? callbacks.onHostKey(q) : HostKeyAnswer::Reject;
    if (answer == HostKeyAnswer::Reject || stopping) {
        end = {SshFailure::HostKeyRejected, q.fingerprint, {}};
        return false;
    }
    if (answer == HostKeyAnswer::Save) {
        const bool saved =
            q.changed ? known.replace(p.host, p.port, type, blob) : known.add(p.host, p.port, type, blob);
        if (!saved)
            logLine("WARN", "não foi possível gravar em " + known.userFile().string());
    }
    return true;
}

AuthQuestion SshConnection::Impl::question(AuthQuestion::Kind kind) const {
    const auto& p = options.profile;
    AuthQuestion q;
    q.kind = kind;
    q.host = p.host;
    q.port = p.port;
    q.user = p.username;
    q.target = p.targetKey();
    q.jump = options.isJump;
    return q;
}

SshConnection::Impl::AuthStep SshConnection::Impl::fromAuth(int rc) {
    switch (rc) {
    case SSH_AUTH_SUCCESS:
        return AuthStep::Success;
    case SSH_AUTH_PARTIAL:
        return AuthStep::Partial;
    case SSH_AUTH_DENIED:
        return AuthStep::Denied;
    default:
        end = {ssh_is_connected(session) != 0 ? SshFailure::Protocol : SshFailure::ServerClosed,
               sessionError(),
               {}};
        return AuthStep::Failed;
    }
}

SshConnection::Impl::AuthStep SshConnection::Impl::authKeyFile(const std::string& path, bool explicitKey,
                                                               bool& canceled) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        return AuthStep::Denied;
    // Com a parte pública ao lado, pergunta antes ao servidor se a chave
    // serve: evita pedir a frase de uma chave que ele não aceita.
    ssh_key pub = nullptr;
    if (ssh_pki_import_pubkey_file((path + ".pub").c_str(), &pub) == SSH_OK) {
        const int rc = ssh_userauth_try_publickey(session, nullptr, pub);
        ssh_key_free(pub);
        if (rc != SSH_AUTH_SUCCESS)
            return fromAuth(rc);
    } else if (!explicitKey) {
        const auto bytes = core::readWholeFile(path);
        if (!bytes || bytes->find("PRIVATE KEY") == std::string::npos)
            return AuthStep::Denied;
    }
    ssh_key key = nullptr;
    int rc = ssh_pki_import_privkey_file(path.c_str(), nullptr, nullptr, nullptr, &key);
    if (rc == SSH_EOF)
        return AuthStep::Denied; // sem permissão de leitura
    for (int attempt = 0; rc != SSH_OK && attempt < 3; ++attempt) {
        auto q = question(AuthQuestion::Kind::KeyPassphrase);
        q.keyFile = path;
        q.target = "ssh-key://" + path;
        q.retry = attempt > 0;
        auto answer = ask(q);
        if (!answer.accepted || answer.values.empty()) {
            // Sem a frase, os outros métodos ainda podem servir.
            canceled = stopping.load();
            return AuthStep::Denied;
        }
        rc = ssh_pki_import_privkey_file(path.c_str(), answer.values.front().c_str(), nullptr, nullptr, &key);
        wipeSecret(answer.values.front());
    }
    if (rc != SSH_OK)
        return AuthStep::Denied;
    rc = ssh_userauth_publickey(session, nullptr, key);
    ssh_key_free(key);
    return fromAuth(rc);
}

SshConnection::Impl::AuthStep SshConnection::Impl::authKeys(bool& canceled) {
    const auto& p = options.profile;
    AuthStep step = AuthStep::Denied;
    if (!p.identityFile.empty()) {
        step = authKeyFile(p.identityFile, true, canceled);
        if (step != AuthStep::Denied || canceled)
            return step;
    }
    if (p.useAgent && std::getenv("SSH_AUTH_SOCK") != nullptr) {
        const int rc = ssh_userauth_agent(session, nullptr);
        if (rc == SSH_AUTH_SUCCESS || rc == SSH_AUTH_PARTIAL)
            return fromAuth(rc);
        if (ssh_is_connected(session) == 0)
            return fromAuth(SSH_AUTH_ERROR);
        // Agente vazio ou parado não impede os outros métodos.
    }
    if (p.identityFile.empty()) {
        const auto dir = core::homeDirectory() / ".ssh";
        for (const char* name : {"id_ed25519", "id_ecdsa", "id_rsa"}) {
            step = authKeyFile((dir / name).string(), false, canceled);
            if (step != AuthStep::Denied || canceled)
                return step;
        }
    }
    return step;
}

SshConnection::Impl::AuthStep SshConnection::Impl::authInteractive(bool& canceled) {
    AuthStep step = AuthStep::Denied;
    for (int attempt = 0; attempt < 3; ++attempt) {
        int rc = ssh_userauth_kbdint(session, nullptr, nullptr);
        bool asked = false;
        while (rc == SSH_AUTH_INFO) {
            const int count = ssh_userauth_kbdint_getnprompts(session);
            auto q = question(AuthQuestion::Kind::Interactive);
            q.retry = attempt > 0;
            const auto text = [](const char* t) { return std::string(t != nullptr ? t : ""); };
            q.title = text(ssh_userauth_kbdint_getname(session));
            q.instruction = text(ssh_userauth_kbdint_getinstruction(session));
            for (int i = 0; i < count; ++i) {
                char echo = 0;
                const char* prompt = ssh_userauth_kbdint_getprompt(session, static_cast<unsigned>(i), &echo);
                q.prompts.push_back({text(prompt), echo != 0});
            }
            if (count > 0) {
                asked = true;
                auto answer = ask(q);
                if (!answer.accepted) {
                    canceled = true;
                    return AuthStep::Denied;
                }
                answer.values.resize(static_cast<std::size_t>(count));
                for (int i = 0; i < count; ++i) {
                    auto& value = answer.values[static_cast<std::size_t>(i)];
                    ssh_userauth_kbdint_setanswer(session, static_cast<unsigned>(i), value.c_str());
                    wipeSecret(value);
                }
            }
            rc = ssh_userauth_kbdint(session, nullptr, nullptr);
        }
        step = fromAuth(rc);
        if (step != AuthStep::Denied || !asked)
            return step;
    }
    return step;
}

SshConnection::Impl::AuthStep SshConnection::Impl::authPassword(bool& canceled) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto q = question(AuthQuestion::Kind::Password);
        q.retry = attempt > 0;
        auto answer = ask(q);
        if (!answer.accepted || answer.values.empty()) {
            canceled = true;
            return AuthStep::Denied;
        }
        const int rc = ssh_userauth_password(session, nullptr, answer.values.front().c_str());
        wipeSecret(answer.values.front());
        const auto step = fromAuth(rc);
        if (step != AuthStep::Denied)
            return step;
    }
    return AuthStep::Denied;
}

bool SshConnection::Impl::authenticate() {
    state(SshState::Authenticating);
    auto step = fromAuth(ssh_userauth_none(session, nullptr));
    bool tried = false;
    bool canceled = false;
    unsigned done = 0; // métodos que já passaram (autenticação em duas etapas)
    while (step != AuthStep::Success && step != AuthStep::Failed && !stopping) {
        const auto methods = static_cast<unsigned>(ssh_userauth_list(session, nullptr)) & ~done;
        step = AuthStep::Denied;
        const auto attempt = [&](unsigned bit, AuthStep (Impl::*method)(bool&)) {
            if (step != AuthStep::Denied || canceled || (methods & bit) == 0)
                return;
            tried = true;
            step = (this->*method)(canceled);
            if (step == AuthStep::Partial)
                done |= bit;
        };
        attempt(SSH_AUTH_METHOD_PUBLICKEY, &Impl::authKeys);
        attempt(SSH_AUTH_METHOD_INTERACTIVE, &Impl::authInteractive);
        attempt(SSH_AUTH_METHOD_PASSWORD, &Impl::authPassword);
        if (canceled) {
            end = {SshFailure::Canceled, {}, {}};
            return false;
        }
        if (step == AuthStep::Denied)
            break;
    }
    if (step == AuthStep::Success)
        return true;
    if (stopping)
        end = {SshFailure::Canceled, {}, {}};
    else if (step == AuthStep::Denied) {
        const bool onlyKeys = (ssh_userauth_list(session, nullptr) &
                               (SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_INTERACTIVE)) == 0;
        end = {tried && !onlyKeys ? SshFailure::AuthRejected : SshFailure::NoAuthMethods, sessionError(), {}};
    }
    return false;
}

// --- Laço ---------------------------------------------------------------------

Channel& SshConnection::Impl::newChannel() {
    auto c = std::make_unique<Channel>();
    c->id = nextChannel++;
    c->handle = ssh_channel_new(session);
    auto& ref = *c;
    channels[c->id] = std::move(c);
    return ref;
}

Channel& SshConnection::Impl::bridge(ssh_channel handle, int fd, std::uint64_t tunnel) {
    auto c = std::make_unique<Channel>();
    c->id = nextChannel++;
    c->handle = handle;
    c->fd = fd;
    c->tunnel = tunnel;
    c->ready = true;
    setNonBlocking(fd, true);
    auto& ref = *c;
    channels[c->id] = std::move(c);
    if (const auto it = tunnels.find(tunnel); it != tunnels.end()) {
        ++it->second.status.connections;
        it->second.changed = true;
    }
    return ref;
}

void SshConnection::Impl::runTasks() {
    std::deque<std::function<void(SshConnection&)>> batch;
    {
        const std::lock_guard lock(mutex);
        batch.swap(tasks);
    }
    for (auto& t : batch)
        t(*facade);
}

void SshConnection::Impl::loop() {
    ssh_set_blocking(session, 0);
    event = ssh_event_new();
    ssh_event_add_session(event, session);

    sessionCallbacks = {};
    sessionCallbacks.userdata = this;
    sessionCallbacks.channel_open_request_x11_function = [](ssh_session s, const char*, int,
                                                            void* data) -> ssh_channel {
        auto* self = static_cast<Impl*>(data);
        const int fd = self->x11.ok ? connectX11(self->x11) : -1;
        if (fd < 0)
            return nullptr;
        const ssh_channel channel = ssh_channel_new(s);
        self->bridge(channel, fd, 0).x11 = true;
        return channel;
    };
    sessionCallbacks.channel_open_request_auth_agent_function = [](ssh_session s, void* data) -> ssh_channel {
        auto* self = static_cast<Impl*>(data);
        const char* path = std::getenv("SSH_AUTH_SOCK");
        // Só para quem pediu o encaminhamento nesta conexão.
        if (path == nullptr || !self->options.profile.agentForwarding)
            return nullptr;
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0 || std::strlen(path) >= sizeof address.sun_path) {
            if (fd >= 0)
                ::close(fd);
            return nullptr;
        }
        std::strcpy(address.sun_path, path);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
            ::close(fd);
            return nullptr;
        }
        const ssh_channel channel = ssh_channel_new(s);
        self->bridge(channel, fd, 0);
        return channel;
    };
    ssh_callbacks_init(&sessionCallbacks);
    ssh_set_callbacks(session, &sessionCallbacks);
    ssh_set_counters(session, nullptr, &received);

    auto lastPublish = Clock::now();
    lastKeepAlive = lastReceived = lastPublish;
    while (!stopping) {
        runTasks();
        if (ssh_event_dopoll(event, 0) == SSH_ERROR || ssh_is_connected(session) == 0) {
            if (end.failure == SshFailure::None)
                end = {userShellClosed ? SshFailure::None : SshFailure::NetworkLost, sessionError(), {}};
            break;
        }
        // Qualquer leitura de um canal faz a libssh receber pacotes de todos. O
        // que chega para um canal já lido nesta rodada não está mais no socket:
        // sem esta conta, o poll dormiria 1 s com dados à espera.
        const auto packets = received.in_packets;
        bool progress = false;
        driveRemoteTunnels();
        for (auto it = socks.begin(); it != socks.end();) {
            bool done = false;
            progress = driveSocks(*it, done) || progress;
            it = done ? socks.erase(it) : std::next(it);
        }
        // Os tratadores podem abrir canais: percorre pelos identificadores.
        std::vector<ChannelId> ids;
        for (const auto& [id, c] : channels)
            ids.push_back(id);
        for (const auto id : ids) {
            const auto it = channels.find(id);
            if (it == channels.end())
                continue;
            progress = driveChannel(*it->second) || progress;
        }
        const auto now = Clock::now();
        if (now - lastPublish > std::chrono::milliseconds(500)) {
            lastPublish = now;
            for (auto& [id, t] : tunnels)
                if (t.changed)
                    publish(t);
        }
        const int keepAlive = options.profile.keepAliveSeconds;
        if (keepAlive > 0 && now - lastKeepAlive > std::chrono::seconds(keepAlive)) {
            // O pedido exige resposta: um servidor parado também é percebido,
            // não só uma rede caída (SSH-10).
            if (now - lastReceived > std::chrono::seconds(3 * keepAlive - 1)) {
                end = {SshFailure::NetworkLost, "keepalive", {}};
                break;
            }
            lastKeepAlive = now;
            if (!forwardPending) {
                ssh_send_keepalive(session);
                keepAlivePending = true;
            }
        } else if (keepAlivePending && lastReceived > lastKeepAlive) {
            // A segunda chamada recolhe a resposta; sem ela, a próxima não
            // enviaria nada.
            ssh_send_keepalive(session);
            keepAlivePending = false;
        }

        std::vector<pollfd> fds;
        const auto flags = static_cast<unsigned>(ssh_get_poll_flags(session));
        short events = POLLIN;
        if ((flags & SSH_WRITE_PENDING) != 0)
            events = static_cast<short>(events | POLLOUT);
        fds.push_back({ssh_get_fd(session), events, 0});
        fds.push_back({wakeFd, POLLIN, 0});
        for (const auto& [id, t] : tunnels)
            if (t.listenFd >= 0)
                fds.push_back({t.listenFd, POLLIN, 0});
        for (const auto& s : socks)
            fds.push_back({s.fd, POLLIN, 0});
        bool waiting = false;
        for (const auto& [id, c] : channels) {
            waiting = waiting || !c->steps.empty();
            if (c->fd < 0)
                continue;
            short want = 0;
            if (c->fdConnecting || c->queuedFd() > 0)
                want = static_cast<short>(want | POLLOUT);
            if (c->ready && !c->fdConnecting && !c->fdEof && c->queuedOut() < kMaxQueued)
                want = static_cast<short>(want | POLLIN);
            if (want != 0)
                fds.push_back({c->fd, want, 0});
        }
        int timeout = 1000;
        if (progress || received.in_packets != packets)
            timeout = 0;
        else if (waiting)
            timeout = 100;
        if (::poll(fds.data(), fds.size(), timeout) < 0 && errno != EINTR) {
            end = {SshFailure::Internal, std::strerror(errno), {}};
            break;
        }
        if (fds[0].revents != 0)
            lastReceived = Clock::now();
        if (fds[1].revents != 0) {
            std::uint64_t ignored = 0;
            (void)!::read(wakeFd, &ignored, sizeof ignored);
        }
        for (auto& [id, t] : tunnels)
            if (t.listenFd >= 0)
                acceptLocal(t);
    }
}

void SshConnection::Impl::finishChannel(Channel& c, int status) {
    const ChannelId id = c.id;
    if (c.fd >= 0) {
        ::close(std::exchange(c.fd, -1));
        if (const auto it = tunnels.find(c.tunnel);
            it != tunnels.end() && it->second.status.connections > 0) {
            --it->second.status.connections;
            it->second.changed = true;
        }
    }
    const auto closed = std::move(c.events.closed);
    if (c.handle != nullptr) {
        if (ssh_channel_is_open(c.handle) != 0)
            ssh_channel_close(c.handle);
        ssh_channel_free(c.handle);
        c.handle = nullptr;
    }
    channels.erase(id);
    if (closed)
        closed(status);
}

bool SshConnection::Impl::driveChannel(Channel& c) {
    if (!c.steps.empty()) {
        const int rc = c.steps.front()();
        if (rc == SSH_AGAIN)
            return false;
        c.steps.pop_front();
        if (rc != SSH_OK) {
            const std::string error = sessionError();
            c.events.closed = {};
            const auto opened = std::move(c.events.opened);
            finishChannel(c, -1);
            if (opened)
                opened(false, error);
            return true;
        }
        if (c.steps.empty()) {
            c.ready = true;
            if (c.events.opened)
                std::exchange(c.events.opened, nullptr)(true, {});
        }
        return true;
    }
    const ChannelId id = c.id;
    bool progress = false;

    // Do servidor para cá. Com o socket local cheio, não lê: a janela do SSH
    // segura o servidor.
    if (c.fd < 0 || c.queuedFd() < kMaxQueued) {
        std::array<char, kChunk> buffer; // NOLINT: preenchido pela leitura
        for (const int isError : {0, 1}) {
            for (int round = 0; round < 8; ++round) {
                const int n = ssh_channel_read_nonblocking(c.handle, buffer.data(),
                                                           static_cast<uint32_t>(buffer.size()), isError);
                if (n <= 0)
                    break;
                progress = true;
                const std::string_view data(buffer.data(), static_cast<std::size_t>(n));
                if (c.fd >= 0) {
                    c.toFd += data;
                    if (const auto it = tunnels.find(c.tunnel); it != tunnels.end()) {
                        it->second.status.bytesIn += data.size();
                        it->second.changed = true;
                    }
                    if (c.queuedFd() >= kMaxQueued)
                        break;
                } else if (c.events.data) {
                    c.events.data(data, isError != 0);
                    if (channels.find(id) == channels.end())
                        return true;
                }
            }
        }
        c.remoteEof = c.remoteEof || ssh_channel_is_eof(c.handle) != 0;
    }
    if (c.fd >= 0)
        progress = pumpFd(c) || progress;

    // Daqui para o servidor.
    while (c.queuedOut() > 0 && !c.eofSent) {
        const auto n = static_cast<uint32_t>(std::min<std::size_t>(c.queuedOut(), kChunk));
        const int written = ssh_channel_write(c.handle, c.out.data() + c.outPos, n);
        if (written <= 0)
            break;
        progress = true;
        c.outPos += static_cast<std::size_t>(written);
        if (c.outPos == c.out.size()) {
            c.out.clear();
            c.outPos = 0;
        } else if (c.outPos > kMaxQueued) {
            c.out.erase(0, c.outPos);
            c.outPos = 0;
        }
        if ((static_cast<unsigned>(ssh_get_poll_flags(session)) & SSH_WRITE_PENDING) != 0)
            break; // o socket encheu: espera escoar
    }
    if ((c.wantEof || c.fdEof) && !c.eofSent && c.queuedOut() == 0) {
        c.eofSent = true;
        ssh_channel_send_eof(c.handle);
    }

    if (c.fd >= 0) {
        const bool bothDone = (c.remoteEof || c.fdWriteClosed) && c.queuedFd() == 0 && c.fdEof && c.eofSent;
        if (bothDone || (ssh_channel_is_closed(c.handle) != 0 && c.queuedFd() == 0)) {
            finishChannel(c, 0);
            return true;
        }
    } else if (c.closing || ssh_channel_is_closed(c.handle) != 0) {
        finishChannel(c, ssh_channel_get_exit_status(c.handle));
        return true;
    }
    return progress;
}

bool SshConnection::Impl::pumpFd(Channel& c) {
    bool progress = false;
    if (c.fdConnecting) {
        pollfd p{c.fd, POLLOUT, 0};
        if (::poll(&p, 1, 0) <= 0)
            return false;
        c.fdConnecting = false;
        int error = 0;
        socklen_t size = sizeof error;
        ::getsockopt(c.fd, SOL_SOCKET, SO_ERROR, &error, &size);
        if (error != 0) {
            if (const auto it = tunnels.find(c.tunnel); it != tunnels.end()) {
                it->second.status.error = "refused";
                it->second.changed = true;
            }
            c.fdEof = true;
            c.fdWriteClosed = true;
            c.toFd.clear();
            c.toFdPos = 0;
            return true;
        }
        progress = true;
    }
    if (c.x11 && c.queuedFd() > 0) {
        // Nenhum programa passa sem apresentar o cookie desta sessão.
        c.x11Head += std::string_view(c.toFd).substr(c.toFdPos);
        c.toFd.clear();
        c.toFdPos = 0;
        bool rejected = false;
        if (!replaceX11Cookie(c.x11Head, x11Fake, x11.realCookie, rejected))
            return progress;
        c.x11 = false;
        if (rejected) {
            logLine("WARN", "X11: cookie recusado");
            c.fdEof = true;
            c.fdWriteClosed = true;
            return true;
        }
        c.toFd = std::exchange(c.x11Head, {});
    }
    while (c.queuedFd() > 0) {
        const ssize_t n = ::send(c.fd, c.toFd.data() + c.toFdPos, c.queuedFd(), MSG_NOSIGNAL);
        if (n > 0) {
            c.toFdPos += static_cast<std::size_t>(n);
            progress = true;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            if (errno != EAGAIN) {
                c.toFd.clear();
                c.toFdPos = 0;
                c.fdWriteClosed = true;
                c.fdEof = true;
                progress = true;
            }
            break;
        }
    }
    if (c.queuedFd() == 0) {
        c.toFd.clear();
        c.toFdPos = 0;
        if (c.remoteEof && !c.fdWriteClosed) {
            ::shutdown(c.fd, SHUT_WR);
            c.fdWriteClosed = true;
            progress = true;
        }
    }
    if (!c.fdEof && c.queuedOut() < kMaxQueued) {
        std::array<char, kChunk> buffer; // NOLINT
        const ssize_t n = ::recv(c.fd, buffer.data(), buffer.size(), 0);
        if (n > 0) {
            c.out.append(buffer.data(), static_cast<std::size_t>(n));
            progress = true;
            if (const auto it = tunnels.find(c.tunnel); it != tunnels.end()) {
                it->second.status.bytesOut += static_cast<std::uint64_t>(n);
                it->second.changed = true;
            }
        } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
            c.fdEof = true;
            progress = true;
        }
    }
    return progress;
}

// --- Túneis -------------------------------------------------------------------

void SshConnection::Impl::startTunnel(const TunnelSpec& spec) {
    stopTunnel(spec.id);
    auto& t = tunnels[spec.id];
    t.spec = spec;
    t.status.id = spec.id;
    if (spec.kind == TunnelKind::Remote) {
        t.remoteStep = 1;
        return;
    }
    const std::string bind = spec.bindAddress.empty() ? "127.0.0.1" : spec.bindAddress;
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE | AI_NUMERICHOST | AI_NUMERICSERV;
    addrinfo* a = nullptr;
    if (::getaddrinfo(bind.c_str(), std::to_string(spec.listenPort).c_str(), &hints, &a) != 0) {
        t.status.error = "address";
        publish(t);
        return;
    }
    const int fd = ::socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    const int on = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (fd < 0 || ::bind(fd, a->ai_addr, a->ai_addrlen) != 0 || ::listen(fd, 64) != 0) {
        t.status.error = errno == EADDRINUSE ? "in-use" : errno == EACCES ? "permission" : "address";
        if (fd >= 0)
            ::close(fd);
    } else {
        sockaddr_storage bound{};
        socklen_t size = sizeof bound;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &size);
        t.status.boundPort =
            ntohs(bound.ss_family == AF_INET6 ? reinterpret_cast<const sockaddr_in6*>(&bound)->sin6_port
                                              : reinterpret_cast<const sockaddr_in*>(&bound)->sin_port);
        t.listenFd = fd;
        t.status.active = true;
    }
    ::freeaddrinfo(a);
    publish(t);
}

void SshConnection::Impl::stopTunnel(std::uint64_t id) {
    const auto it = tunnels.find(id);
    if (it == tunnels.end())
        return;
    auto& t = it->second;
    if (t.listenFd >= 0)
        ::close(t.listenFd);
    if (t.remoteStep == 2 && session != nullptr)
        ssh_channel_cancel_forward(session, t.spec.bindAddress.c_str(), t.status.boundPort);
    for (auto s = socks.begin(); s != socks.end();) {
        if (s->tunnel == id) {
            ::close(s->fd);
            s = socks.erase(s);
        } else {
            ++s;
        }
    }
    std::vector<ChannelId> ids;
    for (const auto& [cid, c] : channels)
        if (c->tunnel == id)
            ids.push_back(cid);
    for (const auto cid : ids)
        finishChannel(*channels[cid], -1);
    t.status.active = false;
    t.status.connections = 0;
    publish(t);
    tunnels.erase(it);
}

void SshConnection::Impl::acceptLocal(Tunnel& t) {
    for (;;) {
        const int fd = ::accept4(t.listenFd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0)
            return;
        const int on = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        if (t.spec.kind == TunnelKind::Dynamic)
            socks.push_back({fd, t.spec.id, {}, 0, Clock::now()});
        else
            openTunnelChannel(fd, t.spec.id, t.spec.targetHost, t.spec.targetPort, {}, {});
    }
}

void SshConnection::Impl::openTunnelChannel(int fd, std::uint64_t tunnel, const std::string& host,
                                            std::uint16_t port, const std::string& greeting,
                                            const std::string& refusal) {
    auto& c = bridge(ssh_channel_new(session), fd, tunnel);
    c.ready = false;
    const ssh_channel handle = c.handle;
    c.steps.push_back([handle, host, port] {
        return ssh_channel_open_forward(handle, host.c_str(), port, "127.0.0.1", 0);
    });
    // O descritor é duplicado porque, na recusa, o canal já foi desfeito.
    const int reply = refusal.empty() ? -1 : ::fcntl(fd, F_DUPFD_CLOEXEC, 0);
    const ChannelId id = c.id;
    c.events.opened = [this, id, tunnel, greeting, refusal, reply](bool ok, const std::string&) {
        if (ok) {
            if (const auto it = channels.find(id); it != channels.end())
                it->second->toFd = greeting;
        } else {
            if (reply >= 0)
                (void)!::send(reply, refusal.data(), refusal.size(), MSG_NOSIGNAL);
            if (const auto it = tunnels.find(tunnel); it != tunnels.end()) {
                it->second.status.error = "refused";
                it->second.changed = true;
            }
        }
        if (reply >= 0)
            ::close(reply);
    };
}

bool SshConnection::Impl::driveSocks(SocksClient& s, bool& done) {
    const auto it = tunnels.find(s.tunnel);
    const auto drop = [&] {
        ::close(s.fd);
        done = true;
        return true;
    };
    if (it == tunnels.end() || Clock::now() - s.since > std::chrono::seconds(30))
        return drop();
    const auto& spec = it->second.spec;
    std::array<char, 1024> buffer{};
    const ssize_t n = ::recv(s.fd, buffer.data(), buffer.size(), 0);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
        return drop();
    if (n > 0)
        s.in.append(buffer.data(), static_cast<std::size_t>(n));
    const auto reply = [&](std::string_view data) {
        (void)!::send(s.fd, data.data(), data.size(), MSG_NOSIGNAL);
    };
    const auto byte = [&](std::size_t i) {
        return static_cast<std::size_t>(static_cast<unsigned char>(s.in[i]));
    };
    if (s.stage == 0) {
        if (s.in.size() < 2 || s.in.size() < 2 + byte(1))
            return n > 0;
        if (s.in[0] != 5)
            return drop();
        const std::string methods = s.in.substr(2, byte(1));
        const char wanted = spec.socksUser.empty() ? '\0' : '\2';
        if (methods.find(wanted) == std::string::npos) {
            reply(std::string_view("\x05\xFF", 2));
            return drop();
        }
        s.in.erase(0, 2 + byte(1));
        const std::array<char, 2> answer{5, wanted};
        reply({answer.data(), answer.size()});
        s.stage = wanted == '\0' ? 2 : 1;
    }
    if (s.stage == 1) {
        if (s.in.size() < 2 || s.in.size() < 3 + byte(1) || s.in.size() < 3 + byte(1) + byte(2 + byte(1)))
            return n > 0;
        const std::size_t userLength = byte(1);
        const std::string user = s.in.substr(2, userLength);
        const std::size_t passLength = byte(2 + userLength);
        const std::string pass = s.in.substr(3 + userLength, passLength);
        s.in.erase(0, 3 + userLength + passLength);
        const bool ok = user == spec.socksUser && pass == spec.socksPassword;
        reply(std::string_view(ok ? "\x01\x00" : "\x01\x01", 2));
        if (!ok)
            return drop();
        s.stage = 2;
    }
    if (s.in.size() < 5)
        return n > 0;
    if (s.in[0] != 5 || s.in[1] != 1) { // só CONNECT
        reply(std::string_view("\x05\x07\x00\x01\0\0\0\0\0\0", 10));
        return drop();
    }
    std::size_t need = 0;
    std::string host;
    if (s.in[3] == 1)
        need = 10;
    else if (s.in[3] == 4)
        need = 22;
    else if (s.in[3] == 3)
        need = 7 + byte(4);
    else
        return drop();
    if (s.in.size() < need)
        return n > 0;
    if (s.in[3] == 3) {
        host = s.in.substr(5, byte(4));
    } else {
        std::array<char, INET6_ADDRSTRLEN> text{};
        ::inet_ntop(s.in[3] == 1 ? AF_INET : AF_INET6, s.in.data() + 4, text.data(), text.size());
        host = text.data();
    }
    const auto port = static_cast<std::uint16_t>((byte(need - 2) << 8) | byte(need - 1));
    const std::string early = s.in.substr(need);
    const ChannelId id = nextChannel;
    openTunnelChannel(s.fd, s.tunnel, host, port, std::string("\x05\x00\x00\x01\0\0\0\0\0\0", 10),
                      std::string("\x05\x05\x00\x01\0\0\0\0\0\0", 10));
    channels[id]->out = early;
    done = true;
    return true;
}

void SshConnection::Impl::driveRemoteTunnels() {
    bool listening = false;
    bool requesting = false;
    for (auto& [id, t] : tunnels) {
        if (t.remoteStep == 1 && !requesting && !keepAlivePending) {
            int bound = 0;
            const int rc =
                ssh_channel_listen_forward(session, t.spec.bindAddress.c_str(), t.spec.listenPort, &bound);
            if (rc == SSH_AGAIN) {
                requesting = true;
                continue;
            }
            t.remoteStep = rc == SSH_OK ? 2 : 0;
            t.status.active = rc == SSH_OK;
            t.status.boundPort = bound > 0 ? static_cast<std::uint16_t>(bound) : t.spec.listenPort;
            t.status.error = rc == SSH_OK ? "" : "refused-remote";
            publish(t);
        }
        listening = listening || t.remoteStep == 2;
    }
    forwardPending = requesting;
    while (listening) {
        int port = 0;
        char* origin = nullptr;
        int originPort = 0;
        const ssh_channel handle = ssh_channel_open_forward_port(session, 0, &port, &origin, &originPort);
        if (origin != nullptr)
            ssh_string_free_char(origin);
        if (handle == nullptr)
            break;
        const auto it = std::find_if(tunnels.begin(), tunnels.end(), [&](const auto& e) {
            return e.second.remoteStep == 2 && e.second.status.boundPort == port;
        });
        if (it == tunnels.end()) {
            ssh_channel_free(handle);
            continue;
        }
        addrinfo hints{};
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* a = nullptr;
        int fd = -1;
        if (::getaddrinfo(it->second.spec.targetHost.c_str(),
                          std::to_string(it->second.spec.targetPort).c_str(), &hints, &a) == 0) {
            fd = ::socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
            if (fd >= 0 && ::connect(fd, a->ai_addr, a->ai_addrlen) != 0 && errno != EINPROGRESS) {
                ::close(fd);
                fd = -1;
            }
            ::freeaddrinfo(a);
        }
        if (fd < 0) {
            it->second.status.error = "refused";
            it->second.changed = true;
            ssh_channel_close(handle);
            ssh_channel_free(handle);
            continue;
        }
        bridge(handle, fd, it->first).fdConnecting = true;
    }
}

void SshConnection::Impl::cleanup() {
    {
        const std::lock_guard lock(mutex);
        accepting = false;
        tasks.clear();
    }
    // Os pedidos em andamento falham antes de a conexão sumir.
    if (engine)
        engine->abortAll();
    if (sftp)
        sftp->abort();
    for (auto& w : std::exchange(sftpWaiting, {}))
        w(nullptr);
    while (!channels.empty()) {
        auto& c = *channels.begin()->second;
        const auto opened = std::move(c.events.opened);
        finishChannel(c, -1);
        if (opened)
            opened(false, "closed");
    }
    for (auto& s : socks)
        ::close(s.fd);
    socks.clear();
    while (!tunnels.empty()) {
        const ssh_session saved = std::exchange(session, nullptr); // sem pedir cancelamento: acabou
        stopTunnel(tunnels.begin()->first);
        session = saved;
    }
    engine.reset();
    sftp.reset();
    const std::lock_guard lock(mutex);
    if (session != nullptr) {
        if (event != nullptr) {
            ssh_event_remove_session(event, session);
            ssh_event_free(event);
        }
        if (ssh_is_connected(session) != 0)
            ssh_disconnect(session);
        ssh_free(session); // fecha também o socket
        session = nullptr;
    }
    transportFd = -1;
    jump.reset();
}

// --- Fachada ------------------------------------------------------------------

SshConnection::SshConnection() : impl_(std::make_shared<Impl>()) {}

SshConnection::~SshConnection() {
    stop();
}

void SshConnection::start(SshConnectOptions options, SshCallbacks callbacks) {
    impl_->options = std::move(options);
    impl_->callbacks = std::move(callbacks);
    {
        auto& r = registry();
        const std::lock_guard lock(r.mutex);
        ++r.running;
        std::erase_if(r.connections, [](const auto& w) { return w.expired(); });
        r.connections.push_back(impl_);
    }
    std::thread([impl = impl_] {
        // Uma fachada só da thread: a original pode ser destruída antes.
        SshConnection local;
        local.impl_ = impl;
        impl->facade = &local;
        impl->run();
        impl->facade = nullptr;
        local.impl_ = std::make_shared<Impl>();
        auto& r = registry();
        const std::lock_guard lock(r.mutex);
        --r.running;
        r.changed.notify_all();
    }).detach();
}

void SshConnection::stop() {
    if (impl_->stopping.exchange(true))
        return;
    impl_->wake();
    const std::lock_guard lock(impl_->mutex);
    if (impl_->transportFd >= 0)
        ::shutdown(impl_->transportFd, SHUT_RDWR);
}

void SshConnection::shutdownAll(std::chrono::milliseconds timeout) {
    auto& r = registry();
    std::vector<std::shared_ptr<Impl>> alive;
    std::unique_lock lock(r.mutex);
    for (const auto& w : r.connections)
        if (auto c = w.lock())
            alive.push_back(std::move(c));
    lock.unlock();
    for (const auto& c : alive) {
        c->stopping = true;
        c->wake();
        const std::lock_guard inner(c->mutex);
        if (c->transportFd >= 0)
            ::shutdown(c->transportFd, SHUT_RDWR);
    }
    alive.clear();
    lock.lock();
    r.changed.wait_for(lock, timeout, [&] { return r.running == 0; });
}

void SshConnection::post(std::function<void(SshConnection&)> task) {
    {
        const std::lock_guard lock(impl_->mutex);
        if (!impl_->accepting)
            return;
        impl_->tasks.push_back(std::move(task));
    }
    impl_->wake();
}

SshConnection::ChannelId SshConnection::openShell(const ShellRequest& request, ChannelEvents events) {
    auto& i = *impl_;
    auto& c = i.newChannel();
    const ssh_channel h = c.handle;
    const auto closed = std::move(events.closed);
    events.closed = [&i, closed](int status) {
        i.userShellClosed = true;
        if (closed)
            closed(status);
    };
    c.events = std::move(events);
    c.steps.push_back([h] { return ssh_channel_open_session(h); });
    const ssh_session session = i.session;
    for (const auto& e : request.environment) {
        const auto eq = e.find('=');
        if (eq == std::string::npos)
            continue;
        c.steps.push_back([h, session, name = e.substr(0, eq), value = e.substr(eq + 1)] {
            const int rc = ssh_channel_request_env(h, name.c_str(), value.c_str());
            // Recusar uma variável é comum (AcceptEnv) e não impede a sessão.
            return rc == SSH_ERROR && ssh_is_connected(session) != 0 ? SSH_OK : rc;
        });
    }
    if (request.agentForwarding)
        c.steps.push_back([h, session] {
            const int rc = ssh_channel_request_auth_agent(h);
            return rc == SSH_ERROR && ssh_is_connected(session) != 0 ? SSH_OK : rc;
        });
    c.steps.push_back([h, cols = request.cols, rows = request.rows] {
        return ssh_channel_request_pty_size(h, "xterm-256color", cols, rows);
    });
    if (request.x11) {
        if (!i.x11.ok)
            i.x11 = prepareX11(request.x11Trusted);
        if (i.x11.ok) {
            const std::string cookie = randomHex(16);
            i.x11Fake = hexToBytes(cookie);
            c.steps.push_back([h, session, cookie, screen = i.x11.screen, report = c.events.x11] {
                const int rc = ssh_channel_request_x11(h, 0, "MIT-MAGIC-COOKIE-1", cookie.c_str(), screen);
                if (report && rc != SSH_AGAIN)
                    report(rc == SSH_OK ? "" : "refused");
                return rc == SSH_ERROR && ssh_is_connected(session) != 0 ? SSH_OK : rc;
            });
        } else if (c.events.x11) {
            c.events.x11(i.x11.error);
        }
    }
    c.steps.push_back([h, command = request.command] {
        return command.empty() ? ssh_channel_request_shell(h) : ssh_channel_request_exec(h, command.c_str());
    });
    return c.id;
}

SshConnection::ChannelId SshConnection::exec(const std::string& command, ChannelEvents events) {
    auto& c = impl_->newChannel();
    const ssh_channel h = c.handle;
    c.events = std::move(events);
    c.steps.push_back([h] { return ssh_channel_open_session(h); });
    c.steps.push_back([h, command] { return ssh_channel_request_exec(h, command.c_str()); });
    return c.id;
}

void SshConnection::write(ChannelId channel, std::string_view data) {
    if (const auto it = impl_->channels.find(channel); it != impl_->channels.end())
        it->second->out += data;
}

void SshConnection::sendEof(ChannelId channel) {
    if (const auto it = impl_->channels.find(channel); it != impl_->channels.end())
        it->second->wantEof = true;
}

void SshConnection::resize(ChannelId channel, int cols, int rows) {
    if (const auto it = impl_->channels.find(channel); it != impl_->channels.end() && it->second->ready)
        ssh_channel_change_pty_size(it->second->handle, cols, rows);
}

void SshConnection::closeChannel(ChannelId channel) {
    if (const auto it = impl_->channels.find(channel); it != impl_->channels.end())
        it->second->closing = true;
}

void SshConnection::withSftp(std::function<void(SftpClient*)> ready) {
    auto& i = *impl_;
    if (i.sftpFailed) {
        ready(nullptr);
        return;
    }
    if (i.sftp && i.sftp->ready()) {
        ready(i.sftp.get());
        return;
    }
    i.sftpWaiting.push_back(std::move(ready));
    if (i.sftpRequested)
        return;
    i.sftpRequested = true;
    auto& c = i.newChannel();
    const ssh_channel h = c.handle;
    const ChannelId id = c.id;
    const auto answer = [&i](SftpClient* client) {
        i.sftpFailed = client == nullptr;
        for (auto& w : std::exchange(i.sftpWaiting, {}))
            w(client);
    };
    c.steps.push_back([h] { return ssh_channel_open_session(h); });
    c.steps.push_back([h] { return ssh_channel_request_sftp(h); });
    c.events.opened = [&i, id, answer](bool ok, const std::string&) {
        if (!ok) {
            answer(nullptr);
            return;
        }
        i.sftp = std::make_unique<SftpClient>([&i, id](std::string data) {
            if (const auto it = i.channels.find(id); it != i.channels.end())
                it->second->out += data;
        });
        i.engine = std::make_unique<FileTransferEngine>(*i.sftp, i.transferCallbacks);
        i.sftp->start([&i, answer](bool started) { answer(started ? i.sftp.get() : nullptr); });
    };
    c.events.data = [&i, id](std::string_view data, bool isError) {
        if (!isError && i.sftp && !i.sftp->feed(data))
            if (const auto it = i.channels.find(id); it != i.channels.end())
                it->second->closing = true;
    };
    c.events.closed = [&i, answer](int) {
        if (i.engine)
            i.engine->abortAll();
        if (i.sftp)
            i.sftp->abort();
        i.sftpFailed = true;
        answer(nullptr);
    };
}

FileTransferEngine* SshConnection::transfers() {
    return impl_->engine.get();
}

void SshConnection::setTransferCallbacks(FileTransferEngine::Callbacks callbacks) {
    impl_->transferCallbacks = std::move(callbacks);
}

void SshConnection::addTunnel(const TunnelSpec& spec) {
    impl_->startTunnel(spec);
}

void SshConnection::removeTunnel(std::uint64_t id) {
    impl_->stopTunnel(id);
}

int SshConnection::openStream(const std::string& host, std::uint16_t port, std::string& error) {
    struct Result {
        std::mutex mutex;
        std::condition_variable changed;
        bool done = false;
        bool ok = false;
        std::string error;
    };
    std::array<int, 2> pair{};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair.data()) != 0) {
        error = std::strerror(errno);
        return -1;
    }
    const auto result = std::make_shared<Result>();
    const auto finished = [result](bool ok, const std::string& text) {
        const std::lock_guard lock(result->mutex);
        result->done = true;
        result->ok = ok;
        result->error = text;
        result->changed.notify_all();
    };
    post([fd = pair[1], host, port, finished](SshConnection& self) {
        auto& i = *self.impl_;
        auto& c = i.bridge(ssh_channel_new(i.session), fd, 0);
        c.ready = false;
        const ssh_channel h = c.handle;
        c.steps.push_back(
            [h, host, port] { return ssh_channel_open_forward(h, host.c_str(), port, "127.0.0.1", 0); });
        c.events.opened = finished;
    });
    std::unique_lock lock(result->mutex);
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    while (!result->done && Clock::now() < deadline && !impl_->stopping) {
        result->changed.wait_for(lock, std::chrono::milliseconds(100));
        const std::lock_guard inner(impl_->mutex);
        if (!impl_->accepting)
            break;
    }
    if (!result->ok) {
        error = result->done ? result->error : "timeout";
        ::close(pair[0]);
        return -1;
    }
    return pair[0];
}

} // namespace zenor::ssh
