#include "security/SecretToolStore.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>

namespace zenor::security {

namespace {

constexpr const char* kSchema = "com.zenor.RemoteDesktop";
constexpr const char* kProbeSchema = "com.zenor.RemoteDesktop.probe";
// O nome de usuário fica num item próprio (o "segredo" dele é o nome): assim
// ele é lido com "lookup", que devolve o valor exato, sem depender do
// formato da saída de "secret-tool search".
constexpr const char* kUserSchema = "com.zenor.RemoteDesktop.username";

// A sondagem não desbloqueia nada: se demora, não há cofre que responda.
constexpr std::chrono::milliseconds kProbeTimeout = std::chrono::seconds(15);

struct RunResult {
    int exitCode = -1;
    std::string out;
    std::string err;
};

void wipe(std::string& s) {
    std::fill(s.begin(), s.end(), '\0');
    s.clear();
}

// Executa secret-tool sem shell; escreve 'input' no stdin do filho e lê
// stdout e stderr. O segredo nunca passa por argv nem pelo ambiente. Passado
// o tempo, ou com 'canceled', o filho é encerrado e o resultado é falha.
RunResult run(const std::vector<std::string>& args, const std::string& input,
              std::chrono::milliseconds timeout, const std::atomic<bool>& canceled) {
    RunResult result;
    if (canceled)
        return result;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::array<int, 2> inPipe{-1, -1};
    std::array<int, 2> outPipe{-1, -1};
    std::array<int, 2> errPipe{-1, -1};
    const auto closeAll = [&] {
        for (int fd : {inPipe[0], inPipe[1], outPipe[0], outPipe[1], errPipe[0], errPipe[1]})
            if (fd >= 0)
                ::close(fd);
    };
    if (::pipe2(inPipe.data(), O_CLOEXEC) != 0 || ::pipe2(outPipe.data(), O_CLOEXEC) != 0 ||
        ::pipe2(errPipe.data(), O_CLOEXEC) != 0) {
        closeAll();
        return result;
    }

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& a : args)
        argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);

    // O secret-tool recusa argumentos com acento (usuário, rótulo) quando o
    // locale não é UTF-8: sempre UTF-8 para ele. Montado antes do fork.
    std::string locale = "LC_ALL=C.UTF-8";
    std::vector<char*> envp{locale.data()};
    for (char** e = environ; e != nullptr && *e != nullptr; ++e)
        if (std::string_view(*e).substr(0, 7) != "LC_ALL=")
            envp.push_back(*e);
    envp.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        closeAll();
        return result;
    }
    if (pid == 0) {
        ::dup2(inPipe[0], STDIN_FILENO);
        ::dup2(outPipe[1], STDOUT_FILENO);
        ::dup2(errPipe[1], STDERR_FILENO);
        ::execvpe(argv[0], argv.data(), envp.data());
        ::_exit(127);
    }

    ::close(inPipe[0]);
    ::close(outPipe[1]);
    ::close(errPipe[1]);
    inPipe[0] = outPipe[1] = errPipe[1] = -1;

    // Um filho que termina cedo não pode derrubar o aplicativo com SIGPIPE.
    sigset_t pipeSet;
    sigset_t oldSet;
    sigemptyset(&pipeSet);
    sigaddset(&pipeSet, SIGPIPE);
    ::pthread_sigmask(SIG_BLOCK, &pipeSet, &oldSet);
    std::size_t written = 0;
    while (written < input.size()) {
        const ssize_t n = ::write(inPipe[1], input.data() + written, input.size() - written);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        written += static_cast<std::size_t>(n);
    }
    ::close(inPipe[1]);
    inPipe[1] = -1;
    const timespec zero{0, 0};
    while (::sigtimedwait(&pipeSet, nullptr, &zero) > 0) {
    }
    ::pthread_sigmask(SIG_SETMASK, &oldSet, nullptr);

    std::array<pollfd, 2> fds{{{outPipe[0], POLLIN, 0}, {errPipe[0], POLLIN, 0}}};
    std::array<char, 4096> buf{};
    int open = 2;
    bool abandoned = false;
    while (open > 0) {
        if (canceled || std::chrono::steady_clock::now() >= deadline) {
            abandoned = true;
            break;
        }
        const int ready = ::poll(fds.data(), fds.size(), 100); // curto: confere 'canceled'
        if (ready < 0 && errno != EINTR) {
            abandoned = true;
            break;
        }
        if (ready <= 0)
            continue;
        for (std::size_t i = 0; i < fds.size(); ++i) {
            if (fds[i].fd < 0 || (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0)
                continue;
            const ssize_t n = ::read(fds[i].fd, buf.data(), buf.size());
            if (n > 0) {
                (i == 0 ? result.out : result.err).append(buf.data(), static_cast<std::size_t>(n));
            } else if (n == 0 || errno != EINTR) {
                ::close(fds[i].fd);
                fds[i].fd = -1;
                --open;
            }
        }
    }
    for (auto& f : fds)
        if (f.fd >= 0)
            ::close(f.fd);
    std::fill(buf.begin(), buf.end(), '\0');

    // Sem isto, esperar o filho seria esperar para sempre.
    if (abandoned)
        ::kill(pid, SIGKILL);
    int status = 0;
    pid_t waited = 0;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited == pid && WIFEXITED(status) && !abandoned)
        result.exitCode = WEXITSTATUS(status);
    return result;
}

// "secret-tool lookup" imprime o segredo exatamente; por robustez, remove
// uma quebra de linha final se houver.
std::optional<std::string> lookupSecret(const std::vector<std::string>& args,
                                        std::chrono::milliseconds timeout,
                                        const std::atomic<bool>& canceled) {
    RunResult r = run(args, "", timeout, canceled);
    if (r.exitCode != 0) {
        wipe(r.out);
        return std::nullopt;
    }
    if (!r.out.empty() && r.out.back() == '\n')
        r.out.pop_back();
    std::string value = r.out;
    wipe(r.out);
    return value;
}

} // namespace

bool SecretToolStore::available() const {
    std::call_once(probed_, [this] {
        // Uma consulta que não encontra nada: com o Secret Service no ar,
        // termina com código 1 e stderr vazio; sem ele (sem D-Bus, sem
        // gnome-keyring/KWallet) o secret-tool explica o erro no stderr.
        RunResult r = run({"secret-tool", "lookup", "schema", kProbeSchema, "zenor-probe", "1"}, "",
                          std::min<std::chrono::milliseconds>(timeout_, kProbeTimeout), canceled_);
        available_ = (r.exitCode == 0 || r.exitCode == 1) && r.err.empty();
        wipe(r.out);
    });
    return available_;
}

// A senha fica num item com o usuário entre os atributos, e o item do nome
// diz qual vale. Gravar o nome é o que troca a credencial: até lá a anterior
// continua inteira, e uma falha em qualquer passo não a perde.
bool SecretToolStore::store(const std::string& target, const std::string& username,
                            const std::string& secret) {
    const auto previous = lookupUsername(target);
    const auto clearUser = [&](const std::string& user) {
        run({"secret-tool", "clear", "schema", kSchema, "target", target, "user", user}, "", timeout_,
            canceled_);
    };
    const std::string label = "Zenor Remote Desktop: " + username + "@" + target;
    RunResult r =
        run({"secret-tool", "store", "--label", label, "schema", kSchema, "target", target, "user", username},
            secret, timeout_, canceled_);
    wipe(r.out);
    if (r.exitCode != 0)
        return false;
    if (previous == username)
        return true;
    const RunResult u = run({"secret-tool", "store", "--label", "Zenor Remote Desktop: usuário de " + target,
                             "schema", kUserSchema, "target", target},
                            username, timeout_, canceled_);
    if (u.exitCode != 0) {
        clearUser(username);
        return false;
    }
    if (previous)
        clearUser(*previous);
    return true;
}

std::optional<std::string> SecretToolStore::lookupUsername(const std::string& target) {
    return lookupSecret({"secret-tool", "lookup", "schema", kUserSchema, "target", target}, timeout_,
                        canceled_);
}

std::optional<StoredCredential> SecretToolStore::lookup(const std::string& target) {
    const auto username = lookupUsername(target);
    std::vector<std::string> args{"secret-tool", "lookup", "schema", kSchema, "target", target};
    if (username)
        args.insert(args.end(), {"user", *username});
    auto secret = lookupSecret(args, timeout_, canceled_);
    if (!secret)
        return std::nullopt;
    StoredCredential cred{username.value_or(std::string()), *secret};
    std::fill(secret->begin(), secret->end(), '\0');
    return cred;
}

bool SecretToolStore::erase(const std::string& target) {
    const RunResult r =
        run({"secret-tool", "clear", "schema", kSchema, "target", target}, "", timeout_, canceled_);
    run({"secret-tool", "clear", "schema", kUserSchema, "target", target}, "", timeout_, canceled_);
    return r.exitCode == 0;
}

} // namespace zenor::security
