// Conexões SSH reais: SshConnection contra o sshd do OpenSSH, sem
// privilégios, numa porta alta e com chaves geradas aqui (PRD SSH, seção 12).
// Senha e perguntas do servidor, que um sshd sem root não oferece, usam um
// servidor mínimo feito com a libssh.
#include "core/DiagnosticLog.h"
#include "core/Paths.h"
#include "ssh/KnownHosts.h"
#include "ssh/NetConnect.h"
#include "ssh/SshConnection.h"
#include "ssh/SshKeys.h"
#include "ssh/Toolbox.h"
#include "terminal/Terminal.h"
#include "ztest.h"

#include <libssh/server.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace zenor::ssh;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

static fs::path gDir;
static std::string gSshd;
static std::string gSftpServer;
static std::string gUser;

static std::string shell(const std::string& command) {
    std::string out;
    FILE* p = ::popen(command.c_str(), "r");
    char buffer[4096];
    std::size_t n = 0;
    while (p != nullptr && (n = std::fread(buffer, 1, sizeof buffer, p)) > 0)
        out.append(buffer, n);
    if (p != nullptr)
        ::pclose(p);
    return out;
}

static std::uint16_t freePort() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    (void)!::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    socklen_t n = sizeof a;
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n);
    ::close(fd);
    return ntohs(a.sin_port);
}

static bool waitPort(std::uint16_t port) {
    for (int i = 0; i < 100; ++i) {
        const auto r = tcpConnect("127.0.0.1", port, -1);
        if (r.fd >= 0) {
            ::close(r.fd);
            return true;
        }
        std::this_thread::sleep_for(50ms);
    }
    return false;
}

// Um sshd em primeiro plano, encerrado no fim do escopo.
struct Sshd {
    std::uint16_t port = freePort();
    pid_t pid = -1;

    explicit Sshd(const std::string& hostKey = "host", const std::string& extra = {}) {
        const auto config = gDir / ("sshd" + std::to_string(port));
        (void)zenor::core::writeFileAtomically(
            config, extra + "\nListenAddress 127.0.0.1\nPort " + std::to_string(port) + "\nHostKey " +
                        (gDir / hostKey).string() + "\nAuthorizedKeysFile " + (gDir / "authorized").string() +
                        "\nPidFile none\nStrictModes no\nUsePAM no\nPasswordAuthentication no\n"
                        "KbdInteractiveAuthentication no\nX11Forwarding yes\nAcceptEnv LANG LC_* ZENOR_*\n"
                        "Subsystem sftp " +
                        gSftpServer + environment() + "\nMaxStartups 100\nMaxSessions 50\n");
        pid = ::fork();
        if (pid == 0) {
            const int log = ::open((gDir / "sshd.log").c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
            ::dup2(log, 2);
            ::execl(gSshd.c_str(), gSshd.c_str(), "-D", "-e", "-f", config.c_str(), nullptr);
            ::_exit(127);
        }
        waitPort(port);
    }
    // Os programas do teste podem estar fora do PATH padrão do sshd.
    static std::string environment() {
        std::string out = "\nSetEnv";
        for (const char* name : {"PATH", "LD_LIBRARY_PATH"})
            if (const char* v = std::getenv(name); v != nullptr && *v != '\0')
                out += std::string(" \"") + name + "=" + v + "\"";
        return out;
    }
    // Cada conexão é um processo filho, com sessão própria.
    void signalSessions(const std::string& signal) const {
        (void)shell("for p in $(pgrep -P " + std::to_string(pid) + "); do pkill -" + signal +
                    " -P $p; kill -" + signal + " $p; done 2>/dev/null");
    }
    void stopAll() {
        if (pid > 0) {
            signalSessions("KILL");
            ::kill(pid, SIGKILL);
            ::waitpid(pid, nullptr, 0);
            pid = -1;
        }
    }
    ~Sshd() { stopAll(); }
};

// A conexão com espera e registro do que aconteceu.
struct Client {
    std::mutex mutex;
    std::condition_variable changed;
    SshState state = SshState::Idle;
    std::optional<SshClosed> closed;
    std::vector<HostKeyQuestion> hostQuestions;
    std::vector<AuthQuestion> authQuestions;
    std::map<std::uint64_t, TunnelStatus> tunnels;
    HostKeyAnswer answer = HostKeyAnswer::Once;
    std::function<AuthAnswer(const AuthQuestion&)> onAuth;
    SshConnectOptions options;
    SshConnection connection;

    explicit Client(std::uint16_t port) {
        options.profile.host = "127.0.0.1";
        options.profile.port = port;
        options.profile.username = gUser;
        options.profile.identityFile = (gDir / "cliente").string();
        options.profile.useAgent = false;
        options.knownHostsFile = gDir / "known_hosts_vazio";
    }
    void start() {
        SshCallbacks c;
        c.onState = [this](SshState s) { set([&] { state = s; }); };
        c.onHostKey = [this](const HostKeyQuestion& q) {
            set([&] { hostQuestions.push_back(q); });
            return answer;
        };
        c.onAuth = [this](const AuthQuestion& q) {
            set([&] { authQuestions.push_back(q); });
            return onAuth ? onAuth(q) : AuthAnswer{};
        };
        c.onClosed = [this](const SshClosed& r) { set([&] { closed = r; }); };
        c.onTunnel = [this](const TunnelStatus& t) { set([&] { tunnels[t.id] = t; }); };
        connection.start(options, std::move(c));
    }
    void set(const std::function<void()>& f) {
        const std::lock_guard lock(mutex);
        f();
        changed.notify_all();
    }
    bool wait(const std::function<bool()>& f, std::chrono::milliseconds t = 15s) {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, t, f);
    }
    bool connect() {
        start();
        wait([&] { return state == SshState::Connected || closed; });
        return state == SshState::Connected;
    }
    SshFailure failure() {
        wait([&] { return closed.has_value(); }, 30s);
        return closed ? closed->failure : SshFailure::None;
    }
    struct Output {
        std::string out;
        std::string err;
        int status = -99;
        bool opened = false;
    };
    Output exec(const std::string& command, const std::string& input = {},
                std::chrono::milliseconds t = 30s) {
        const auto o = std::make_shared<Output>();
        bool done = false;
        connection.post([&, o](SshConnection& c) {
            ChannelEvents e;
            e.opened = [this, o, &done](bool ok, const std::string&) {
                set([&] {
                    o->opened = ok;
                    done = !ok;
                });
            };
            e.data = [o](std::string_view d, bool isError) { (isError ? o->err : o->out) += d; };
            e.closed = [this, o, &done](int s) {
                set([&] {
                    o->status = s;
                    done = true;
                });
            };
            const auto id = c.exec(command, e);
            if (!input.empty())
                c.write(id, input);
            c.sendEof(id);
        });
        wait([&] { return done; }, t);
        return *o;
    }
    ~Client() {
        connection.stop();
        wait([&] { return closed.has_value() || state == SshState::Idle; });
    }
};

static std::string talk(std::uint16_t port, const std::string& send) {
    const auto r = tcpConnect("127.0.0.1", port, -1);
    if (r.fd < 0)
        return "<recusado>";
    setNonBlocking(r.fd, false);
    (void)!::write(r.fd, send.data(), send.size());
    ::shutdown(r.fd, SHUT_WR);
    std::string out;
    char buffer[65536];
    pollfd p{r.fd, POLLIN, 0};
    while (::poll(&p, 1, 10000) > 0) {
        const ssize_t n = ::read(r.fd, buffer, sizeof buffer);
        if (n <= 0)
            break;
        out.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(r.fd);
    return out;
}

// Servidor de eco: devolve tudo em maiúsculas quando o cliente termina.
struct Echo {
    int fd = -1;
    std::uint16_t port = 0;
    std::thread thread;
    Echo() {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        (void)!::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
        (void)!::listen(fd, 16);
        socklen_t n = sizeof a;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n);
        port = ntohs(a.sin_port);
        thread = std::thread([this] {
            for (;;) {
                const int c = ::accept(fd, nullptr, nullptr);
                if (c < 0)
                    return;
                std::string all;
                char b[65536];
                ssize_t r = 0;
                while ((r = ::read(c, b, sizeof b)) > 0)
                    all.append(b, static_cast<std::size_t>(r));
                for (auto& ch : all)
                    ch = static_cast<char>(::toupper(ch));
                for (std::size_t at = 0; at < all.size();) {
                    const ssize_t w = ::send(c, all.data() + at, all.size() - at, MSG_NOSIGNAL);
                    if (w <= 0)
                        break;
                    at += static_cast<std::size_t>(w);
                }
                ::close(c);
            }
        });
    }
    ~Echo() {
        ::shutdown(fd, SHUT_RDWR);
        ::close(fd);
        thread.join();
    }
};

ZTEST(chave_comando_e_saida) {
    Sshd server;
    Client c(server.port);
    ZCHECK(c.connect());
    ZCHECK(c.authQuestions.empty());
    const auto r = c.exec("cat; echo erro >&2; exit 7", "entrada\n");
    ZCHECK_EQ(r.out, std::string("entrada\n"));
    ZCHECK_EQ(r.err, std::string("erro\n"));
    ZCHECK_EQ(r.status, 7);
    // Vários ao mesmo tempo, na mesma conexão.
    std::atomic<int> sum{0};
    std::atomic<int> count{0};
    c.connection.post([&](SshConnection& s) {
        for (int i = 1; i <= 20; ++i) {
            ChannelEvents e;
            e.closed = [&](int status) {
                sum += status;
                ++count;
            };
            s.exec("exit " + std::to_string(i), e);
        }
    });
    for (int i = 0; i < 200 && count < 20; ++i)
        std::this_thread::sleep_for(50ms);
    ZCHECK_EQ(sum.load(), 210);
}

ZTEST(terminal_interativo) {
    Sshd server;
    Client c(server.port);
    ZCHECK(c.connect());
    zenor::terminal::Terminal t(24, 80);
    SshConnection::ChannelId id = 0;
    std::atomic<int> status{-99};
    c.connection.post([&](SshConnection& s) {
        ShellRequest r;
        r.cols = 80;
        r.rows = 24;
        r.command = "exec /bin/sh";
        r.environment = {"ZENOR_TESTE=ol\xC3\xA1", "NAO_ACEITA=1"};
        ChannelEvents e;
        e.data = [&](std::string_view d, bool) {
            const auto ev = t.feed(d);
            if (!ev.reply.empty())
                s.write(id, ev.reply);
        };
        e.closed = [&](int st) { status = st; };
        id = s.openShell(r, e);
        s.write(id, "echo \"[$ZENOR_TESTE]$TERM\"; stty size\r");
    });
    const auto has = [&](const std::string& text) {
        for (int i = 0; i < 200; ++i) {
            if (t.allText().find(text) != std::string::npos)
                return true;
            std::this_thread::sleep_for(25ms);
        }
        return false;
    };
    ZCHECK(has("[ol\xC3\xA1]xterm-256color"));
    ZCHECK(has("24 80"));
    c.connection.post([&](SshConnection& s) {
        s.resize(id, 100, 30);
        s.write(id, "stty size\r");
    });
    ZCHECK(has("30 100"));
    c.connection.post([&](SshConnection& s) { s.write(id, "exit 3\r"); });
    for (int i = 0; i < 200 && status == -99; ++i)
        std::this_thread::sleep_for(25ms);
    ZCHECK_EQ(status.load(), 3);
}

ZTEST(identidade_do_servidor) {
    const auto known = gDir / "kh1";
    Sshd server;
    {
        Client c(server.port);
        c.options.knownHostsFile = known;
        c.answer = HostKeyAnswer::Save;
        ZCHECK(c.connect());
        ZCHECK(c.hostQuestions.size() == 1 && !c.hostQuestions[0].changed);
        const auto expected = shell("ssh-keygen -lf '" + (gDir / "host.pub").string() + "'");
        ZCHECK(expected.find(c.hostQuestions[0].fingerprint) != std::string::npos);
    }
    {
        Client c(server.port);
        c.options.knownHostsFile = known;
        ZCHECK(c.connect());
        ZCHECK(c.hostQuestions.empty());
    }
    // O ssh do sistema aceita o que o Zenor gravou (PRD, decisão D4).
    const auto real =
        shell("ssh -F none -o UserKnownHostsFile='" + known.string() +
              "' -o StrictHostKeyChecking=yes -o BatchMode=yes -i '" + (gDir / "cliente").string() + "' -p " +
              std::to_string(server.port) + " 127.0.0.1 echo certo 2>&1");
    ZCHECK_EQ(real, std::string("certo\n"));
    // Mesmo endereço, outra chave: pergunta antes de qualquer senha.
    const auto port = server.port;
    server.stopAll();
    const auto text = *zenor::core::readWholeFile(gDir / ("sshd" + std::to_string(port)));
    Sshd other("host2");
    auto lines = *zenor::core::readWholeFile(known);
    const std::string from = "]:" + std::to_string(port);
    lines.replace(lines.find(from), from.size(), "]:" + std::to_string(other.port));
    (void)zenor::core::writeFileAtomically(known, lines);
    Client c(other.port);
    c.options.knownHostsFile = known;
    c.answer = HostKeyAnswer::Reject;
    c.start();
    ZCHECK(c.failure() == SshFailure::HostKeyRejected);
    ZCHECK(c.hostQuestions.size() == 1 && c.hostQuestions[0].changed &&
           c.hostQuestions[0].knownFingerprints.size() == 1);
    ZCHECK(c.authQuestions.empty());
    // Revogada: nem pergunta.
    const auto blob = shell("cut -d' ' -f2 '" + (gDir / "host2.pub").string() + "'");
    (void)zenor::core::writeFileAtomically(known, "@revoked * ssh-ed25519 " + blob);
    Client r(other.port);
    r.options.knownHostsFile = known;
    r.answer = HostKeyAnswer::Save;
    r.start();
    ZCHECK(r.failure() == SshFailure::HostKeyRevoked);
    ZCHECK(r.hostQuestions.empty());
}

ZTEST(chave_com_frase) {
    Sshd server;
    Client c(server.port);
    c.options.profile.identityFile = (gDir / "comfrase").string();
    int asked = 0;
    c.onAuth = [&](const AuthQuestion& q) {
        ZCHECK(q.kind == AuthQuestion::Kind::KeyPassphrase && q.retry == (asked > 0));
        return AuthAnswer{true, {asked++ == 0 ? "errada" : "frase certa"}};
    };
    ZCHECK(c.connect());
    ZCHECK_EQ(asked, 2);
}

ZTEST(agente_e_encaminhamento) {
    const auto sock = gDir / "agente";
    const pid_t pid = ::fork();
    if (pid == 0) {
        (void)!::freopen("/dev/null", "w", stdout);
        ::execlp("ssh-agent", "ssh-agent", "-D", "-a", sock.c_str(), nullptr);
        ::_exit(127);
    }
    for (int i = 0; i < 100 && !fs::exists(sock); ++i)
        std::this_thread::sleep_for(20ms);
    ::setenv("SSH_AUTH_SOCK", sock.c_str(), 1);
    (void)shell("ssh-add '" + (gDir / "cliente").string() + "' 2>&1");
    Sshd server;
    {
        Client c(server.port);
        c.options.profile.identityFile = (gDir / "nao-existe").string();
        c.options.profile.useAgent = true;
        ZCHECK(c.connect());
        // Sem pedir, o servidor não alcança o agente.
        ZCHECK(c.exec("ssh-add -l 2>&1").out.find("SHA256:") == std::string::npos);
    }
    Client c(server.port);
    c.options.profile.agentForwarding = true;
    ZCHECK(c.connect());
    std::mutex m;
    std::string out;
    std::atomic<bool> done{false};
    c.connection.post([&](SshConnection& s) {
        ShellRequest r;
        r.agentForwarding = true;
        r.command = "ssh-add -l";
        ChannelEvents e;
        e.data = [&](std::string_view d, bool) {
            const std::lock_guard lock(m);
            out += d;
        };
        e.closed = [&](int) { done = true; };
        s.openShell(r, e);
    });
    for (int i = 0; i < 200 && !done; ++i)
        std::this_thread::sleep_for(25ms);
    {
        const std::lock_guard lock(m);
        ZCHECK(out.find("SHA256:") != std::string::npos);
    }
    ::unsetenv("SSH_AUTH_SOCK");
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
}

ZTEST(erros_claros) {
    {
        Client c(freePort());
        c.start();
        ZCHECK(c.failure() == SshFailure::PortClosed);
    }
    {
        Client c(22);
        c.options.profile.host = "nao-existe.invalid";
        c.start();
        ZCHECK(c.failure() == SshFailure::Dns);
    }
    {
        Echo notSsh;
        Client c(notSsh.port);
        std::thread stopper([&] {
            std::this_thread::sleep_for(1500ms);
            c.connection.stop();
        });
        c.start();
        // Quem não fala nada é cancelável no meio da espera.
        const auto before = std::chrono::steady_clock::now();
        ZCHECK(c.failure() == SshFailure::Canceled);
        ZCHECK(std::chrono::steady_clock::now() - before < 5s);
        stopper.join();
    }
    Sshd server;
    Client c(server.port);
    c.options.profile.identityFile = (gDir / "estranha").string();
    c.start();
    ZCHECK(c.failure() == SshFailure::NoAuthMethods); // só aceita chave, e esta não serve
    Sshd old("host", "KexAlgorithms diffie-hellman-group14-sha1\n");
    {
        Client o(old.port);
        o.start();
        ZCHECK(o.failure() == SshFailure::Algorithms);
    }
    Client o(old.port);
    o.options.profile.legacyAlgorithms = true;
    ZCHECK(o.connect());
}

ZTEST(tuneis) {
    Sshd server;
    Echo echo;
    Client c(server.port);
    ZCHECK(c.connect());
    TunnelSpec local;
    local.id = 1;
    local.targetHost = "127.0.0.1";
    local.targetPort = echo.port;
    TunnelSpec remote = local;
    remote.id = 2;
    remote.kind = TunnelKind::Remote;
    TunnelSpec dynamic;
    dynamic.id = 3;
    dynamic.kind = TunnelKind::Dynamic;
    dynamic.socksUser = "u";
    dynamic.socksPassword = "segredo";
    TunnelSpec busy = local;
    busy.id = 4;
    busy.listenPort = echo.port;
    TunnelSpec dead = local;
    dead.id = 5;
    dead.targetPort = freePort();
    TunnelSpec open = dynamic;
    open.id = 6;
    open.socksUser.clear();
    open.socksPassword.clear();
    c.connection.post([&](SshConnection& s) {
        for (const auto& t : {local, remote, dynamic, busy, dead, open})
            s.addTunnel(t);
    });
    ZCHECK(c.wait([&] {
        return c.tunnels[1].active && c.tunnels[2].active && c.tunnels[3].active && c.tunnels[5].active &&
               c.tunnels[6].active && !c.tunnels[4].error.empty();
    }));
    ZCHECK_EQ(c.tunnels[4].error, std::string("in-use"));
    const std::string big(3000000, 'a');
    ZCHECK(talk(c.tunnels[1].boundPort, big) == std::string(3000000, 'A'));
    ZCHECK_EQ(talk(c.tunnels[2].boundPort, "abc"), std::string("ABC"));
    ZCHECK_EQ(talk(c.tunnels[5].boundPort, "abc"), std::string());
    ZCHECK(c.wait([&] { return c.tunnels[5].error == "refused" && c.tunnels[1].bytesIn >= big.size(); }));
    // O proxy interno exige a senha sorteada.
    const std::string port{static_cast<char>(echo.port >> 8), static_cast<char>(echo.port & 0xFF)};
    const std::string connect = std::string("\5\1\0\3\11localhost", 14) + port;
    ZCHECK_EQ(talk(c.tunnels[3].boundPort, std::string("\5\1\0", 3)), std::string("\5\xFF"));
    ZCHECK_EQ(talk(c.tunnels[3].boundPort, std::string("\5\1\2\1\1u\4erra", 11)), std::string("\5\2\1\1", 4));
    const auto good = talk(c.tunnels[3].boundPort, "\5\1\2\1\1u\7segredo" + connect + "oi");
    ZCHECK_EQ(good, std::string("\5\2\1\0\5\0\0\1\0\0\0\0\0\0OI", 16));
    // E serve de proxy SOCKS5 para outra conexão (SSH-15).
    Client through(server.port);
    through.options.profile.proxyKind = ProxyKind::Socks5;
    through.options.profile.proxyHost = "127.0.0.1";
    through.options.profile.proxyPort = c.tunnels[6].boundPort;
    ZCHECK(through.connect());
    ZCHECK_EQ(through.exec("echo sim").out, std::string("sim\n"));
    const auto p1 = c.tunnels[1].boundPort;
    const auto p2 = c.tunnels[2].boundPort;
    c.connection.post([](SshConnection& s) {
        s.removeTunnel(1);
        s.removeTunnel(2);
    });
    ZCHECK(c.wait([&] { return !c.tunnels[1].active && !c.tunnels[2].active; }));
    std::this_thread::sleep_for(300ms);
    ZCHECK_EQ(talk(p1, "x"), std::string("<recusado>"));
    ZCHECK_EQ(talk(p2, "x"), std::string("<recusado>"));
}

// SSH-15: proxy HTTP mínimo, que aceita ou recusa o CONNECT e depois repassa.
ZTEST(proxy_http) {
    const Sshd server;
    for (const bool accepts : {true, false}) {
        const int listening = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ZCHECK(::bind(listening, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
        ZCHECK(::listen(listening, 1) == 0);
        socklen_t size = sizeof a;
        ::getsockname(listening, reinterpret_cast<sockaddr*>(&a), &size);
        std::string request;
        std::thread proxy([&] {
            const int client = ::accept(listening, nullptr, nullptr);
            char b[16384];
            while (request.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::read(client, b, sizeof b);
                if (n <= 0)
                    break;
                request.append(b, static_cast<std::size_t>(n));
            }
            const std::string answer = accepts ? "HTTP/1.1 200 Connection established\r\nVia: teste\r\n\r\n"
                                               : "HTTP/1.1 403 Forbidden\r\n\r\n";
            (void)!::write(client, answer.data(), answer.size());
            const int target = accepts ? tcpConnect("127.0.0.1", server.port, -1).fd : -1;
            while (target >= 0) {
                std::array<pollfd, 2> p{{{client, POLLIN, 0}, {target, POLLIN, 0}}};
                if (::poll(p.data(), p.size(), 20000) <= 0)
                    break;
                const bool fromClient = p[0].revents != 0;
                const ssize_t n = ::read(fromClient ? client : target, b, sizeof b);
                if (n <= 0 ||
                    ::send(fromClient ? target : client, b, static_cast<std::size_t>(n), MSG_NOSIGNAL) != n)
                    break;
            }
            ::close(client);
            if (target >= 0)
                ::close(target);
        });
        {
            Client c(server.port);
            c.options.profile.proxyKind = ProxyKind::Http;
            c.options.profile.proxyHost = "127.0.0.1";
            c.options.profile.proxyPort = ntohs(a.sin_port);
            if (accepts) {
                ZCHECK(c.connect());
                ZCHECK_EQ(c.exec("echo sim").out, std::string("sim\n"));
            } else {
                ZCHECK(!c.connect());
                ZCHECK(c.failure() == SshFailure::Proxy);
            }
        }
        proxy.join();
        ::close(listening);
        ZCHECK(request.starts_with("CONNECT 127.0.0.1:" + std::to_string(server.port) + " HTTP/1.1\r\n"));
    }
}

ZTEST(servidor_de_salto) {
    Sshd first;
    Sshd second("host2");
    Client c(second.port);
    SshProfile jump;
    jump.host = "127.0.0.1";
    jump.port = first.port;
    jump.username = gUser;
    jump.identityFile = (gDir / "comfrase").string();
    c.options.jumps = {jump, jump}; // dois saltos
    c.onAuth = [](const AuthQuestion& q) { return AuthAnswer{q.jump, {"frase certa"}}; };
    ZCHECK(c.connect());
    ZCHECK_EQ(c.hostQuestions.size(), std::size_t{3});
    ZCHECK(c.hostQuestions[0].jump && c.hostQuestions[1].jump && !c.hostQuestions[2].jump);
    ZCHECK(c.authQuestions.size() == 2 && c.authQuestions[0].jump && c.authQuestions[0].port == first.port);
    ZCHECK(c.exec("echo $SSH_CONNECTION").out.find("127.0.0.1") == 0);
    ZCHECK_EQ(c.exec("head -c 3000000 /dev/zero | wc -c").out, std::string("3000000\n"));
    // A queda do salto é dita pelo nome dele.
    first.stopAll();
    ZCHECK(c.failure() == SshFailure::NetworkLost);
    Client d(second.port);
    d.options.jumps = {jump};
    d.start();
    ZCHECK(d.failure() == SshFailure::PortClosed);
    ZCHECK_EQ(d.closed->jumpHost, jump.address());
}

ZTEST(sftp_e_terminal_na_mesma_conexao) {
    Sshd server;
    Client c(server.port);
    ZCHECK(c.connect());
    const auto src = gDir / "grande";
    (void)shell("head -c 80000000 /dev/urandom > '" + src.string() + "'");
    std::atomic<int> done{0};
    std::atomic<bool> ok{true};
    const auto begin = std::chrono::steady_clock::now();
    c.connection.post([&](SshConnection& s) {
        s.setTransferCallbacks({[](std::uint64_t, std::uint64_t, std::uint64_t) {},
                                [&](const TransferResult& r) {
                                    ok = ok && r.outcome == TransferOutcome::Completed;
                                    ++done;
                                }});
        s.withSftp([&](SftpClient* client) {
            if (client == nullptr) {
                ok = false;
                done = 1;
                return;
            }
            TransferRequest r;
            r.id = 1;
            r.localPath = src;
            r.remotePath = gDir / "grande-enviado";
            s.transfers()->start(r);
        });
    });
    // Com o envio em andamento, um comando responde logo (NFR-18).
    std::chrono::milliseconds worst{0};
    while (done == 0) {
        const auto t = std::chrono::steady_clock::now();
        (void)c.exec("true");
        worst = std::max(worst, std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - t));
        std::this_thread::sleep_for(10ms);
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin)
            .count();
    std::printf("envio de 80 MB: %lld ms; pior resposta de um comando: %lld ms\n", static_cast<long long>(ms),
                static_cast<long long>(worst.count()));
    ZCHECK(ok);
    ZCHECK(shell("cmp '" + src.string() + "' '" + (gDir / "grande-enviado").string() + "' && echo igual") ==
           "igual\n");
    fs::remove(src);
    fs::remove(gDir / "grande-enviado");
}

ZTEST(servidor_sem_sftp) {
    const auto old = gSftpServer;
    gSftpServer = "/nao/existe";
    Sshd server;
    gSftpServer = old;
    Client c(server.port);
    ZCHECK(c.connect());
    std::atomic<int> answer{0};
    c.connection.post([&](SshConnection& s) {
        s.withSftp([&](SftpClient* client) { answer = client == nullptr ? 1 : 2; });
    });
    for (int i = 0; i < 400 && answer == 0; ++i)
        std::this_thread::sleep_for(25ms);
    ZCHECK_EQ(answer.load(), 1);
    ZCHECK_EQ(c.exec("echo vivo").out, std::string("vivo\n"));
}

ZTEST(saida_continua) {
    Sshd server;
    Client c(server.port);
    ZCHECK(c.connect());
    zenor::terminal::Terminal t(50, 200);
    std::atomic<bool> done{false};
    const auto begin = std::chrono::steady_clock::now();
    c.connection.post([&](SshConnection& s) {
        ShellRequest r;
        r.cols = 200;
        r.rows = 50;
        r.command = "yes 'uma linha comum de texto com uns sessenta caracteres no total' | head -c 100000000";
        ChannelEvents e;
        e.data = [&](std::string_view d, bool) { (void)t.feed(d); };
        e.closed = [&](int) { done = true; };
        s.openShell(r, e);
    });
    for (int i = 0; i < 4000 && !done; ++i)
        std::this_thread::sleep_for(10ms);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::printf("saída contínua: %.0f MB/s\n", 100.0 / s);
    ZCHECK(done);
}

ZTEST(servidor_parado_e_queda) {
    Sshd server;
    Client c(server.port);
    c.options.profile.keepAliveSeconds = 1;
    ZCHECK(c.connect());
    std::this_thread::sleep_for(3500ms); // respondendo, continua viva
    ZCHECK(!c.closed);
    ZCHECK_EQ(c.exec("echo vivo").out, std::string("vivo\n"));
    server.signalSessions("STOP");
    ZCHECK(c.wait([&] { return c.closed.has_value(); }, 6s));
    ZCHECK(c.closed && c.closed->failure == SshFailure::NetworkLost);
    server.signalSessions("CONT");
}

ZTEST(sessao_que_sobrevive_a_queda) {
    if (shell("command -v tmux").empty())
        return;
    Sshd server;
    const std::string id = "teste-" + std::to_string(::getpid());
    const auto open = [&](Client& c, zenor::terminal::Terminal& t, const std::string& keys) {
        ZCHECK(c.connect());
        c.connection.post([&t, id, keys](SshConnection& s) {
            ShellRequest r;
            r.command = "export SHELL=/bin/sh; " + persistentShellCommand(id);
            ChannelEvents e;
            const auto ch = std::make_shared<SshConnection::ChannelId>(0);
            e.data = [&t, &s, ch](std::string_view d, bool) {
                const auto ev = t.feed(d);
                if (!ev.reply.empty())
                    s.write(*ch, ev.reply);
            };
            *ch = s.openShell(r, e);
            if (!keys.empty())
                s.write(*ch, keys);
        });
    };
    const auto has = [](const zenor::terminal::Terminal& t, const std::string& text) {
        for (int i = 0; i < 300; ++i) {
            if (t.allText().find(text) != std::string::npos)
                return true;
            std::this_thread::sleep_for(20ms);
        }
        std::printf("--- terminal:\n%s---\n", t.allText().c_str());
        return false;
    };
    {
        zenor::terminal::Terminal t(24, 80);
        Client c(server.port);
        open(c, t, "");
        std::this_thread::sleep_for(1s);
        c.connection.post([](SshConnection& s) { s.write(1, "X=guardado; echo pronto$((1+1))\r"); });
        ZCHECK(has(t, "pronto2"));
        c.connection.stop(); // a queda
        c.failure();
    }
    Client c(server.port);
    zenor::terminal::Terminal t(24, 80);
    open(c, t, "");
    ZCHECK(has(t, "pronto2")); // a tela voltou
    c.connection.post([](SshConnection& s) { s.write(1, "echo [$X]\r"); });
    ZCHECK(has(t, "[guardado]"));
    const auto list = c.exec(persistentListCommand()).out;
    ZCHECK(list.find("tmux\n") == 0 && list.find(id + " 1 ") != std::string::npos);
    ZCHECK_EQ(c.exec(persistentKillCommand(id)).status, 0);
    ZCHECK(c.exec(persistentListCommand()).out.find(id) == std::string::npos);
}

ZTEST(x11) {
    if (shell("command -v Xvfb").empty() || shell("command -v xauth").empty())
        return;
    const std::string display = ":" + std::to_string(200 + ::getpid() % 500);
    const auto auth = gDir / "xauth";
    ::setenv("XAUTHORITY", auth.c_str(), 1);
    (void)shell("touch '" + auth.string() + "'; xauth add " + display +
                " . 00112233445566778899aabbccddeeff 2>&1");
    const pid_t pid = ::fork();
    if (pid == 0) {
        (void)!::freopen("/dev/null", "w", stderr);
        ::execlp("Xvfb", "Xvfb", display.c_str(), "-auth", auth.c_str(), "-nolisten", "tcp", "-noreset",
                 nullptr);
        ::_exit(127);
    }
    ::setenv("DISPLAY", display.c_str(), 1);
    std::this_thread::sleep_for(1500ms);
    Sshd server("host", "XAuthLocation " + shell("command -v xauth | tr -d '\\n'") + "\n");
    for (const bool trusted : {true, false}) {
        Client c(server.port);
        ZCHECK(c.connect());
        std::mutex m;
        std::string out;
        std::atomic<bool> done{false};
        c.connection.post([&](SshConnection& s) {
            ShellRequest r;
            r.x11 = true;
            r.x11Trusted = trusted;
            // O cliente X mais simples: a mensagem inicial com o cookie que o
            // xauth do servidor tem.
            r.command = "python3 '" + (gDir / "x.py").string() + "' $DISPLAY";
            ChannelEvents e;
            e.data = [&](std::string_view d, bool) {
                const std::lock_guard lock(m);
                out += d;
            };
            e.closed = [&](int) { done = true; };
            s.openShell(r, e);
        });
        for (int i = 0; i < 400 && !done; ++i)
            std::this_thread::sleep_for(25ms);
        const std::lock_guard lock(m);
        if (out.find("aceito recusado") == std::string::npos)
            std::printf("x11 (confiável=%d): %s\n", trusted ? 1 : 0, out.c_str());
        ZCHECK(out.find("aceito recusado") != std::string::npos);
        ZCHECK(out.find("00112233445566778899aabbccddeeff") == std::string::npos);
    }
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
    ::unsetenv("DISPLAY");
}

// --- Senha e perguntas, contra um servidor mínimo da libssh ---------------------

struct PasswordServer {
    std::uint16_t port = freePort();
    ssh_bind bind = ssh_bind_new();
    std::thread thread;
    std::atomic<bool> stop{false};
    std::string password = "Segr3do-da-Silva!";
    bool twoSteps = false;
    std::vector<std::string> seen;

    explicit PasswordServer(bool two = false) : twoSteps(two) {
        const std::string key = (gDir / "host").string();
        const unsigned p = port;
        ssh_bind_options_set(bind, SSH_BIND_OPTIONS_BINDADDR, "127.0.0.1");
        ssh_bind_options_set(bind, SSH_BIND_OPTIONS_BINDPORT, &p);
        ssh_bind_options_set(bind, SSH_BIND_OPTIONS_HOSTKEY, key.c_str());
        (void)ssh_bind_listen(bind);
        thread = std::thread([this] {
            while (!stop) {
                ssh_session s = ssh_new();
                if (ssh_bind_accept(bind, s) == SSH_OK && ssh_handle_key_exchange(s) == SSH_OK)
                    serve(s);
                ssh_disconnect(s);
                ssh_free(s);
            }
        });
    }
    void serve(ssh_session s) {
        bool passwordDone = false;
        const int methods = SSH_AUTH_METHOD_PASSWORD | (twoSteps ? SSH_AUTH_METHOD_INTERACTIVE : 0);
        ssh_set_auth_methods(s, methods);
        while (ssh_message m = ssh_message_get(s)) {
            const int type = ssh_message_type(m);
            const int sub = ssh_message_subtype(m);
            bool handled = false;
            if (type == SSH_REQUEST_AUTH && sub == SSH_AUTH_METHOD_PASSWORD) {
                seen.emplace_back(ssh_message_auth_password(m));
                if (seen.back() == password) {
                    if (twoSteps) {
                        passwordDone = true;
                        ssh_set_auth_methods(s, SSH_AUTH_METHOD_INTERACTIVE);
                        ssh_message_auth_reply_success(m, 1);
                    } else {
                        ssh_message_auth_reply_success(m, 0);
                    }
                    handled = true;
                }
            } else if (type == SSH_REQUEST_AUTH && sub == SSH_AUTH_METHOD_INTERACTIVE && passwordDone) {
                if (ssh_message_auth_kbdint_is_response(m) == 0) {
                    const char* prompts[] = {"C\xC3\xB3"
                                             "digo: "};
                    char echo[] = {1};
                    ssh_message_auth_interactive_request(m, "Segunda etapa",
                                                         "Digite o c\xC3\xB3"
                                                         "digo do aplicativo",
                                                         1, prompts, echo);
                    handled = true;
                } else if (ssh_userauth_kbdint_getnanswers(s) == 1 &&
                           std::string(ssh_userauth_kbdint_getanswer(s, 0)) == "123456") {
                    ssh_message_auth_reply_success(m, 0);
                    handled = true;
                }
            }
            if (!handled)
                ssh_message_reply_default(m);
            ssh_message_free(m);
        }
    }
    ~PasswordServer() {
        stop = true;
        const auto r = tcpConnect("127.0.0.1", port, -1);
        if (r.fd >= 0)
            ::close(r.fd);
        thread.join();
        ssh_bind_free(bind);
    }
};

ZTEST(senha) {
    PasswordServer server;
    {
        Client c(server.port);
        c.options.profile.identityFile.clear();
        c.onAuth = [&](const AuthQuestion& q) {
            ZCHECK(q.kind == AuthQuestion::Kind::Password);
            ZCHECK_EQ(q.target, "ssh://" + gUser + "@127.0.0.1:" + std::to_string(server.port));
            return AuthAnswer{true, {q.retry ? server.password : "errada"}};
        };
        ZCHECK(c.connect());
    }
    {
        Client c(server.port);
        c.onAuth = [](const AuthQuestion&) { return AuthAnswer{true, {"sempre errada"}}; };
        c.start();
        ZCHECK(c.failure() == SshFailure::AuthRejected);
        ZCHECK_EQ(c.authQuestions.size(), std::size_t{3});
    }
    Client c(server.port);
    c.start(); // sem resposta = a pessoa cancelou
    ZCHECK(c.failure() == SshFailure::Canceled);
    // Identidade trocada: a senha nunca sai daqui (SSH-06).
    const auto before = server.seen.size();
    const auto known = gDir / "kh-senha";
    const auto other = shell("cut -d' ' -f2 '" + (gDir / "host2.pub").string() + "'");
    (void)zenor::core::writeFileAtomically(known, "[127.0.0.1]:" + std::to_string(server.port) +
                                                      " ssh-ed25519 " + other);
    Client t(server.port);
    t.options.knownHostsFile = known;
    t.answer = HostKeyAnswer::Reject;
    t.onAuth = [&](const AuthQuestion&) { return AuthAnswer{true, {server.password}}; };
    t.start();
    ZCHECK(t.failure() == SshFailure::HostKeyRejected);
    ZCHECK(t.authQuestions.empty() && server.seen.size() == before);
}

ZTEST(senha_e_codigo) {
    PasswordServer server(true);
    Client c(server.port);
    c.onAuth = [&](const AuthQuestion& q) {
        if (q.kind == AuthQuestion::Kind::Password)
            return AuthAnswer{true, {server.password}};
        ZCHECK(q.title == "Segunda etapa" && q.prompts.size() == 1 && q.prompts[0].echo);
        return AuthAnswer{true, {"123456"}};
    };
    ZCHECK(c.connect());
}

ZTEST(chaves) {
    const auto file = gDir / "nova";
    ZCHECK(generateKey(file, KeyKind::Ed25519, "frase", "ana@pc").empty());
    ZCHECK_EQ(generateKey(file, KeyKind::Ed25519, "", ""), std::string("exists"));
    ZCHECK(generateKey(gDir / "nova-rsa", KeyKind::Rsa3072, "", "").empty());
    ZCHECK((fs::status(file).permissions() & fs::perms::all) == fs::perms(0600));
    // O ssh-keygen lê as duas.
    ZCHECK(shell("ssh-keygen -y -P frase -f '" + file.string() + "'").rfind("ssh-ed25519 ", 0) == 0);
    ZCHECK(shell("ssh-keygen -y -P '' -f '" + (gDir / "nova-rsa").string() + "'").rfind("ssh-rsa ", 0) == 0);
    bool found = false;
    for (const auto& k : listKeys(gDir)) {
        if (k.file != file)
            continue;
        found = true;
        ZCHECK(k.hasPassphrase && k.type == "ssh-ed25519" && k.comment == "ana@pc");
        ZCHECK(shell("ssh-keygen -lf '" + file.string() + ".pub'").find(k.fingerprint) != std::string::npos);
    }
    ZCHECK(found);
    if (shell("command -v puttygen").empty())
        return;
    for (const char* version : {"2", "3"}) {
        const auto ppk = gDir / (std::string("v") + version + ".ppk");
        (void)zenor::core::writeFileAtomically(gDir / "frase.txt", "frase\n");
        (void)shell("puttygen '" + (gDir / "cliente").string() +
                    "' -O private --ppk-param version=" + version + " --new-passphrase '" +
                    (gDir / "frase.txt").string() + "' -o '" + ppk.string() + "' 2>&1");
        ZCHECK(ppkNeedsPassphrase(ppk));
        const auto out = gDir / (std::string("importada") + version);
        ZCHECK_EQ(importPpk(ppk, out, "errada"), std::string("passphrase"));
        ZCHECK(!fs::exists(out));
        ZCHECK_EQ(importPpk(ppk, out, "frase"), std::string());
        ZCHECK_EQ(importPpk(ppk, out, "frase"), std::string("exists"));
        // A chave importada entra no servidor, com a mesma frase.
        Sshd server;
        Client c(server.port);
        c.options.profile.identityFile = out;
        c.onAuth = [](const AuthQuestion&) { return AuthAnswer{true, {"frase"}}; };
        ZCHECK(c.connect());
    }
}

// NFR-20 e NFR-21: nada do que passou pelas conexões deste teste está no log.
static void checkLog() {
    const auto log = zenor::core::readWholeFile(gDir / "log" / "zenor.log").value_or("");
    ztest::currentCase = "log_sem_segredos";
    ZCHECK(log.find("conex") != std::string::npos);
    for (const char* secret : {"Segr3do-da-Silva!", "frase certa", "123456", "segredo", "guardado",
                               "grande-enviado", "uma linha comum"})
        ZCHECK(log.find(secret) == std::string::npos);
}

int main(int argc, char** argv) {
    ::signal(SIGPIPE, SIG_IGN);
    gSshd = argc > 1 ? argv[1] : "";
    gSftpServer = argc > 2 ? argv[2] : "";
    if (gSshd.empty() || ::access(gSshd.c_str(), X_OK) != 0 || shell("command -v ssh-keygen").empty()) {
        std::puts("sshd ausente (pacote openssh-server): teste pulado");
        return 77;
    }
    // Como root (contêiner do CI), o sshd exige a pasta que o serviço criaria.
    if (::geteuid() == 0)
        ::mkdir("/run/sshd", 0755);
    const char* user = std::getenv("USER");
    gUser = user != nullptr ? user : shell("id -un | tr -d '\\n'");
    std::string t = (fs::temp_directory_path() / "zenor-e2e-XXXXXX").string();
    gDir = ::mkdtemp(t.data());
    for (const char* k : {"host", "host2", "cliente", "estranha"})
        (void)shell("ssh-keygen -q -t ed25519 -N '' -f '" + (gDir / k).string() + "'");
    (void)shell("ssh-keygen -q -t ed25519 -N 'frase certa' -f '" + (gDir / "comfrase").string() + "'");
    (void)shell("cat '" + (gDir / "cliente.pub").string() + "' '" + (gDir / "comfrase.pub").string() +
                "' > '" + (gDir / "authorized").string() + "'");
    (void)zenor::core::writeFileAtomically(gDir / "x.py", R"(import socket, struct, subprocess, sys
name = sys.argv[1]
listing = subprocess.run([ 'xauth', 'list', name ], capture_output=True, text=True).stdout.split()
print(listing)
def hello(cookie):
    port = 6000 + int(name.split(':')[1].split('.')[0])
    s = socket.create_connection(('localhost', port))
    p = b'MIT-MAGIC-COOKIE-1'
    s.sendall(struct.pack('<BBHHHHH', ord('l'), 0, 11, 0, len(p), len(cookie), 0) + p + b'\0\0' + cookie)
    d = s.recv(1)
    return d == b'\1'
good = bytes.fromhex(listing[2])
print('aceito' if hello(good) else 'falhou', 'recusado' if not hello(b'\0' * 16) else 'entrou')
)");
    zenor::core::DiagnosticLog::instance().enable({gDir / "log"});
    int rc = 0;
    if (argc > 3) { // um caso só, para depurar
        for (const auto& c : ztest::registry())
            if (std::string(argv[3]) == c.name) {
                ztest::currentCase = c.name;
                c.fn();
            }
        rc = ztest::failures;
    } else {
        rc = ztest::runAll();
        checkLog();
        rc = ztest::failures == 0 ? rc : 1;
    }
    SshConnection::shutdownAll(5s);
    if (std::getenv("ZENOR_E2E_KEEP") == nullptr)
        fs::remove_all(gDir);
    else
        std::printf("arquivos em %s\n", gDir.c_str());
    return rc;
}
