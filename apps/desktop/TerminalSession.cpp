#include "TerminalSession.h"

#include "RemoteFiles.h"
#include "core/Paths.h"
#include "core/ReconnectPolicy.h"
#include "transfer/PathSafety.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QLocale>
#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>

#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <thread>
#include <utility>

using namespace zenor::ssh;
using zenor::terminal::TerminalEvents;

namespace {

constexpr std::size_t kFeedChunk = 16 * 1024;
constexpr int kMonitorSeconds = 5;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

QString shown(const std::string& s) {
    return qs(zenor::terminal::displayText(s));
}

} // namespace

// --- Ponte com a thread da conexão --------------------------------------------------

void TerminalSession::Core::toOwner(std::function<void(TerminalSession&)> task) {
    const std::lock_guard lock(mutex);
    if (owner == nullptr)
        return;
    QMetaObject::invokeMethod(owner, [o = owner, task = std::move(task)] { task(*o); }, Qt::QueuedConnection);
}

std::string TerminalSession::Core::feed(std::string_view data) {
    std::string converted;
    if (charset) {
        converted = charset->toUtf8(data);
        data = converted;
    }
    {
        const std::lock_guard lock(mutex);
        if (log)
            log->write(QByteArray::fromStdString(logFilter.feed(data)));
    }
    std::string reply;
    while (!data.empty()) {
        // Em pedaços: a interface consegue desenhar no meio de uma saída longa.
        auto events = terminal->feed(data.substr(0, kFeedChunk));
        data.remove_prefix(std::min(kFeedChunk, data.size()));
        reply += std::exchange(events.reply, {});
        if (events.title || events.directory || events.clipboard || events.bell || events.shellIntegration ||
            !events.finished.empty())
            toOwner([events = std::move(events)](TerminalSession& s) { s.applyEvents(events); });
    }
    if (!outputPending.exchange(true))
        toOwner([this](TerminalSession& s) {
            outputPending = false;
            if (!s.focused_ && !s.attention_) {
                s.attention_ = true;
                emit s.attentionChanged();
            }
            emit s.outputChanged();
        });
    return reply;
}

// --- Terminal deste computador (TER-16) ------------------------------------------------

struct TerminalSession::LocalShell {
    int fd = -1;
    pid_t pid = -1;
    std::thread reader;
    std::atomic<bool> stop{false};

    ~LocalShell() {
        stop = true;
        if (pid > 0)
            ::kill(pid, SIGHUP);
        if (reader.joinable())
            reader.join();
        if (fd >= 0)
            ::close(fd);
    }
    void write(std::string_view bytes) const {
        while (!bytes.empty()) {
            const ssize_t n = ::write(fd, bytes.data(), bytes.size());
            if (n > 0) {
                bytes.remove_prefix(static_cast<std::size_t>(n));
                continue;
            }
            pollfd p{fd, POLLOUT, 0};
            if ((errno != EAGAIN && errno != EINTR) || ::poll(&p, 1, 500) <= 0)
                return; // o programa não lê: nada a fazer
        }
    }
};

void TerminalSession::startLocal() {
    const struct passwd* user = ::getpwuid(::getuid());
    const std::string shell =
        user != nullptr && user->pw_shell != nullptr && *user->pw_shell != '\0' ? user->pw_shell : "/bin/sh";
    const std::string home = zenor::core::homeDirectory().string();
    const std::string argv0 = "-" + shell.substr(shell.rfind('/') + 1);
    auto local = std::make_unique<LocalShell>();
    winsize size{};
    size.ws_row = static_cast<unsigned short>(rows_);
    size.ws_col = static_cast<unsigned short>(cols_);
    local->pid = ::forkpty(&local->fd, nullptr, nullptr, &size);
    if (local->pid == 0) {
        for (int s = 1; s < NSIG; ++s)
            ::signal(s, SIG_DFL);
        ::setenv("TERM", "xterm-256color", 1);
        ::setenv("COLORTERM", "truecolor", 1);
        if (::chdir(home.c_str()) != 0) {
            // Fica na pasta atual.
        }
        ::execl(shell.c_str(), argv0.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    if (local->pid < 0) {
        shellEnded_ = true;
        exitStatus_ = -1;
        emit statusChanged();
        return;
    }
    ::fcntl(local->fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(local->fd, F_SETFL, O_NONBLOCK);
    shellOpen_ = true;
    shellEnded_ = false;
    everOpened_ = true;
    local->reader = std::thread([core = core_, l = local.get()] {
        std::string buffer(65536, '\0');
        while (!l->stop) {
            pollfd p{l->fd, POLLIN, 0};
            if (::poll(&p, 1, 200) <= 0)
                continue;
            const ssize_t n = ::read(l->fd, buffer.data(), buffer.size());
            if (n > 0) {
                const auto reply = core->feed(std::string_view(buffer.data(), static_cast<std::size_t>(n)));
                if (!reply.empty())
                    l->write(reply);
            } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                break;
            }
        }
        int status = 0;
        for (int i = 0; i < 20 && ::waitpid(l->pid, &status, WNOHANG) == 0; ++i) {
            if (i == 10)
                ::kill(l->pid, SIGKILL);
            ::usleep(50000);
        }
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        l->pid = -1;
        core->toOwner([code](TerminalSession& s) { s.shellClosed(code); });
    });
    localShell_ = std::move(local);
    emit statusChanged();
}

// --- Vida da sessão -----------------------------------------------------------------------

TerminalSession::TerminalSession(Options options, TerminalSettings* settings, CredentialVault* vault,
                                 QObject* parent)
    : QObject(parent), settings_(settings), core_(std::make_shared<Core>()), production_(options.production),
      local_(options.local) {
    const auto& p = options.setup.profile;
    core_->owner = this;
    core_->terminal = std::make_unique<zenor::terminal::Terminal>(
        rows_, cols_, p.scrollback > 0 ? p.scrollback : settings->scrollback());
    core_->terminal->setAllowClipboardWrite(settings->allowClipboardWrite());
    if (!p.charset.empty())
        core_->charset = zenor::terminal::CharsetConverter::create(p.charset);
    connect(settings_, &TerminalSettings::changed, this, [this] {
        core_->terminal->setAllowClipboardWrite(settings_->allowClipboardWrite());
        if (profile().scrollback == 0)
            core_->terminal->setScrollback(settings_->scrollback());
    });

    for (auto& [name, spec] : options.tunnels) {
        TunnelRow row;
        row.name = name;
        row.spec = spec;
        row.spec.id = nextTunnel_++;
        row.status.id = row.spec.id;
        row.saved = true;
        tunnels_.push_back(std::move(row));
    }
    monitorEnabled_ = p.monitor;
    link_.configure(std::move(options.setup), vault);
    files_ = new RemoteFiles(this, this);

    connect(&link_, &SshLink::opened, this, &TerminalSession::onOpened);
    connect(&link_, &SshLink::closed, this, &TerminalSession::onClosed);
    connect(&link_, &SshLink::stateChanged, this, &TerminalSession::statusChanged);
    connect(&link_, &SshLink::tunnelStatus, this, &TerminalSession::onTunnel);

    delayTimer_.setSingleShot(true);
    connect(&delayTimer_, &QTimer::timeout, this, &TerminalSession::sendDelayedLine);
    reconnectTimer_.setInterval(1000);
    connect(&reconnectTimer_, &QTimer::timeout, this, [this] {
        if (--reconnectIn_ <= 0)
            reconnect();
        else
            emit reconnectChanged();
    });
}

TerminalSession::~TerminalSession() {
    {
        const std::lock_guard lock(core_->mutex);
        core_->owner = nullptr;
        core_->log.reset();
    }
    localShell_.reset();
}

void TerminalSession::start() {
    if (everOpened_ || link_.state() != SshLink::Idle)
        return;
    if (settings_->logAlways() || profile().logOutput)
        startLogging();
    if (local_)
        startLocal();
    else
        link_.open();
    emit statusChanged();
}

void TerminalSession::reconnect() {
    if (active() || closing_ || (link_.state() > SshLink::Idle && link_.state() < SshLink::Connected))
        return;
    reconnectTimer_.stop();
    reconnectIn_ = -1;
    emit reconnectChanged();
    shellEnded_ = false;
    if (everOpened_) {
        // Sai da tela do programa que morreu, sem apagar o texto.
        (void)core_->terminal->feed(
            "\x1b[?1049l\x1b[!p\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1006l\x1b[?1004l"
            "\x1b[?2004l\x1b[?25h\x1b[0m\r\n");
        shellIntegration_ = false;
        emit shellIntegrationChanged();
    }
    if (local_) {
        localShell_.reset();
        startLocal();
        return;
    }
    link_.open();
    emit statusChanged();
}

void TerminalSession::cancelReconnect() {
    reconnectTimer_.stop();
    reconnectAttempts_ = 0;
    if (reconnectIn_ < 0)
        return;
    reconnectIn_ = -1;
    emit reconnectChanged();
    emit statusChanged();
}

void TerminalSession::close(bool endOnServer) {
    if (closing_)
        return;
    closing_ = true;
    reconnectTimer_.stop();
    files_->shutdown();
    const auto finish = [this] {
        link_.close();
        localShell_.reset();
        stopLogging();
        emit closedForGood();
    };
    if (endOnServer && persistentStarted_ && link_.connected()) {
        const auto done = std::make_shared<bool>(false);
        const auto once = [done, finish] {
            if (!std::exchange(*done, true))
                finish();
        };
        runCommand(persistentKillCommand(persistentId_), [once](int, const std::string&) { once(); });
        QTimer::singleShot(3000, this, once);
        return;
    }
    finish();
}

void TerminalSession::onOpened() {
    ++epoch_;
    reconnectAttempts_ = 0;
    core_->terminal->setAllowClipboardWrite(settings_->allowClipboardWrite());
    files_->connected();
    startTunnels();
    if (monitorEnabled_)
        startMonitor();
    if (filesOnly()) {
        everOpened_ = true;
        emit statusChanged();
        return;
    }
    if (!profile().persistentSession) {
        if (everOpened_)
            note(tr("Sessão nova no servidor. O programa que rodava antes pode ter sido encerrado."));
        openShell();
        return;
    }
    // SSH-19: antes, o que já está rodando lá.
    runCommand(persistentListCommand(), [this](int, const std::string& output) {
        tmuxAvailable_ = false;
        persistentNotice_.clear();
        QVariantList running;
        bool resumed = false;
        for (const auto& line : splitLines(output)) {
            if (trimmed(line) == "tmux") {
                tmuxAvailable_ = true;
                continue;
            }
            const auto fields = QString::fromStdString(line).split(QLatin1Char(' '));
            if (fields.size() < 3 || !validPersistentId(fields[0].toStdString()))
                continue;
            resumed = resumed || fields[0].toStdString() == persistentId_;
            running << QVariantMap{
                {"id", fields[0]},
                {"attached", fields[1] != QLatin1String("0")},
                {"started", QLocale().toString(QDateTime::fromSecsSinceEpoch(fields[2].toLongLong()),
                                               QLocale::ShortFormat)},
                {"command", shown(fields.mid(3).join(QLatin1Char(' ')).toStdString())}};
        }
        if (!tmuxAvailable_) {
            persistentNotice_ =
                tr("O servidor não tem o tmux: esta sessão não sobrevive a uma queda. Instale o "
                   "pacote tmux nele para usar essa opção.");
            emit persistentChanged();
            openShell();
            return;
        }
        emit persistentChanged();
        if (!persistentId_.empty()) {
            note(resumed ? tr("De volta à sessão que continuou no servidor.")
                         : tr("A sessão de antes não existe mais no servidor. Esta é nova."));
            openShell();
            return;
        }
        if (!running.isEmpty()) {
            emit persistentChoices(running);
            return;
        }
        choosePersistent({});
    });
}

void TerminalSession::choosePersistent(const QString& id) {
    if (!persistentId_.empty() || shellOpen_ || !link_.connected())
        return;
    if (!id.isEmpty() && validPersistentId(id.toStdString())) {
        persistentId_ = id.toStdString();
    } else {
        persistentNew_ = true;
        QString base = name().normalized(QString::NormalizationForm_KD);
        base.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9]+")));
        persistentId_ = QStringLiteral("%1-%2-%3")
                            .arg(base.left(24).isEmpty() ? QStringLiteral("zenor") : base.left(24),
                                 QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")),
                                 QString::number(QRandomGenerator::global()->bounded(0x1000, 0xffff), 16))
                            .toStdString();
    }
    openShell();
}

void TerminalSession::openShell() {
    const auto& p = profile();
    ShellRequest r;
    r.cols = cols_;
    r.rows = rows_;
    r.agentForwarding = p.agentForwarding;
    r.x11 = p.x11;
    r.x11Trusted = p.x11Trusted;
    r.environment = p.environment;
    r.environment.emplace_back("COLORTERM=truecolor");
    if (p.sendLocale) {
        for (const char* name : {"LANG", "LC_CTYPE", "LC_NUMERIC", "LC_TIME", "LC_COLLATE", "LC_MONETARY",
                                 "LC_MESSAGES", "LC_PAPER", "LC_MEASUREMENT", "LC_ALL"})
            if (const char* value = std::getenv(name); value != nullptr && *value != '\0')
                r.environment.push_back(std::string(name) + "=" + value);
    }
    if (!persistentId_.empty() && tmuxAvailable_) {
        r.command = persistentShellCommand(persistentId_);
        persistentStarted_ = true;
    }
    // O comando ao entrar roda dentro da sessão mantida, digitado nela só
    // quando ela é nova; nas outras, é o programa do canal.
    const bool typed = std::exchange(persistentNew_, false) && persistentStarted_ && !p.command.empty();
    if (!persistentStarted_)
        r.command = p.command;
    x11Notice_.clear();

    ChannelEvents e;
    const auto core = core_;
    const quint64 epoch = epoch_;
    const auto channel = std::make_shared<SshConnection::ChannelId>(0);
    const auto connection = std::make_shared<SshConnection*>(nullptr);
    e.opened = [core, epoch, typed, command = p.command](bool ok, const std::string& error) {
        core->toOwner([=](TerminalSession& s) {
            if (s.epoch_ != epoch)
                return;
            if (!ok) {
                s.note(tr("O servidor não abriu o terminal: %1").arg(shown(error)));
                s.shellClosed(-1);
                return;
            }
            s.shellOpen_ = true;
            s.everOpened_ = true;
            s.resizeTerminal(s.cols_, s.rows_); // pode ter mudado na espera
            if (typed)
                s.send(command + "\r");
            emit s.statusChanged();
        });
    };
    e.data = [core, channel, connection](std::string_view data, bool) {
        const auto reply = core->feed(data);
        if (!reply.empty() && *connection != nullptr)
            (*connection)->write(*channel, reply);
    };
    e.closed = [core, epoch](int status) {
        core->toOwner([=](TerminalSession& s) {
            if (s.epoch_ == epoch)
                s.shellClosed(status);
        });
    };
    e.x11 = [core](const std::string& problem) {
        core->toOwner([problem](TerminalSession& s) {
            if (problem.empty())
                s.x11Notice_.clear();
            else if (problem == "refused")
                s.x11Notice_ =
                    tr("O servidor não permite abrir programas gráficos (X11Forwarding desligado, ou falta o "
                       "xauth nele).");
            else if (problem == "no-xauth")
                s.x11Notice_ =
                    tr("Programas gráficos não vão abrir: falta o programa xauth neste computador (pacote "
                       "xauth).");
            else if (problem == "no-untrusted")
                s.x11Notice_ =
                    tr("O modo restrito do X11 não está disponível neste computador. O modo completo, em "
                       "Túneis e X11, dá ao servidor acesso à sua tela e ao teclado.");
            else
                s.x11Notice_ =
                    tr("Programas gráficos não vão abrir: este computador não tem X11 nem Xwayland em uso.");
            emit s.statusChanged();
        });
    };
    link_.post([core, r, e, channel, connection](SshConnection& c) {
        *connection = &c;
        *channel = c.openShell(r, e);
        core->toOwner([id = *channel](TerminalSession& s) { s.shell_ = id; });
    });
}

void TerminalSession::shellClosed(int status) {
    shellOpen_ = false;
    exitStatus_ = status;
    delayedLines_.clear();
    if (status < 0 && !local_)
        return; // a queda da conexão conta o resto
    shellEnded_ = true;
    persistentId_.clear(); // a sessão do tmux também acabou
    persistentStarted_ = false;
    emit persistentChanged();
    if (!local_) {
        if (!profile().command.empty() && !profile().keepOpenAfterCommand) {
            close(false);
            return;
        }
        if (files_->busy())
            connect(
                files_, &RemoteFiles::idle, this,
                [this] {
                    if (shellEnded_)
                        link_.close();
                },
                Qt::SingleShotConnection);
        else
            link_.close();
    }
    emit statusChanged();
}

void TerminalSession::onClosed(bool wasError) {
    ++epoch_;
    shellOpen_ = false;
    monitorRunning_ = false;
    lastSample_.reset();
    monitor_.clear();
    emit monitorChanged();
    files_->disconnected();
    for (auto& t : tunnels_) {
        t.status.active = false;
        t.status.connections = 0;
    }
    std::erase_if(tunnels_, [](const TunnelRow& t) { return !t.saved; });
    emit tunnelsChanged();
    if (wasError && !closing_ && !shellEnded_ && everOpened_ && profile().autoReconnect)
        scheduleReconnect();
    emit statusChanged();
}

void TerminalSession::scheduleReconnect() {
    const auto f = link_.failure();
    const bool passing = f == SshFailure::NetworkLost || f == SshFailure::ServerClosed ||
                         f == SshFailure::Timeout || f == SshFailure::Unreachable ||
                         f == SshFailure::PortClosed || f == SshFailure::Dns;
    zenor::core::ReconnectPolicy::Config config;
    config.initialDelay = std::chrono::milliseconds(2000);
    config.maxAttempts = 12;
    const zenor::core::ReconnectPolicy policy(config);
    if (!passing || !policy.shouldRetry(static_cast<std::uint32_t>(reconnectAttempts_)))
        return;
    ++reconnectAttempts_;
    const auto delay = policy.delayFor(static_cast<std::uint32_t>(reconnectAttempts_),
                                       QRandomGenerator::global()->generateDouble());
    reconnectIn_ = std::max(1, static_cast<int>((delay.count() + 999) / 1000));
    reconnectTimer_.start();
    emit reconnectChanged();
}

// --- Estado -----------------------------------------------------------------------------------

QString TerminalSession::name() const {
    if (!name_.isEmpty())
        return name_;
    return local_ ? tr("Este computador") : qs(profile().displayName());
}

void TerminalSession::setName(const QString& name) {
    if (name_ == name.trimmed())
        return;
    name_ = name.trimmed();
    emit titleChanged();
}

QString TerminalSession::server() const {
    if (local_)
        return tr("Este computador");
    return SshLink::serverLabel(profile().username, profile().host, profile().port);
}

QString TerminalSession::connectionName() const {
    return qs(profile().name);
}

bool TerminalSession::active() const {
    return local_ ? shellOpen_ : link_.connected() && !shellEnded_;
}

QString TerminalSession::status() const {
    if (shellEnded_)
        return QStringLiteral("ended");
    if (active())
        return QStringLiteral("active");
    if (!local_ && link_.state() == SshLink::Closed)
        return link_.failure() == SshFailure::None ? QStringLiteral("ended") : QStringLiteral("lost");
    return QStringLiteral("connecting");
}

QString TerminalSession::statusText() const {
    if (shellEnded_)
        return exitStatus_ == 0 ? tr("Encerrada") : tr("Encerrada com o código %1").arg(exitStatus_);
    if (active())
        return tr("Conectada");
    switch (link_.state()) {
    case SshLink::Verifying:
        return tr("Conferindo a identidade do servidor...");
    case SshLink::Authenticating:
        return tr("Entrando...");
    case SshLink::Closed:
        return link_.errorTitle();
    default:
        return tr("Conectando...");
    }
}

void TerminalSession::setFocused(bool focused) {
    if (focused_ == focused)
        return;
    focused_ = focused;
    if (focused)
        attention_ = false;
    emit attentionChanged();
    if (active()) {
        const auto bytes = core_->terminal->encodeFocus(focused);
        if (!bytes.empty())
            send(bytes);
    }
}

void TerminalSession::setParticipating(bool on) {
    if (participating_ == on)
        return;
    participating_ = on;
    emit participatingChanged();
}

void TerminalSession::resizeTerminal(int cols, int rows) {
    cols_ = std::clamp(cols, 2, 2000);
    rows_ = std::clamp(rows, 1, 1000);
    if (core_->terminal->cols() != cols_ || core_->terminal->rows() != rows_)
        core_->terminal->resize(rows_, cols_);
    if (!shellOpen_)
        return;
    if (localShell_) {
        winsize size{};
        size.ws_row = static_cast<unsigned short>(rows_);
        size.ws_col = static_cast<unsigned short>(cols_);
        ::ioctl(localShell_->fd, TIOCSWINSZ, &size);
        return;
    }
    link_.post(
        [id = shell_, c = cols_, r = rows_](SshConnection& connection) { connection.resize(id, c, r); });
}

void TerminalSession::applyEvents(const TerminalEvents& e) {
    if (e.title && *e.title != title_.toStdString()) {
        title_ = qs(*e.title);
        emit titleChanged();
    }
    if (e.directory && *e.directory != directory_.toStdString()) {
        directory_ = qs(*e.directory);
        emit directoryChanged();
    }
    if (e.clipboard && settings_->allowClipboardWrite() && focused_)
        if (QClipboard* clipboard = QGuiApplication::clipboard())
            clipboard->setText(qs(*e.clipboard));
    if (e.bell && !focused_ && !attention_) {
        attention_ = true;
        emit attentionChanged();
    }
    if ((e.shellIntegration || e.directory) && !shellIntegration_) {
        shellIntegration_ = true;
        emit shellIntegrationChanged();
    }
    for (const auto& f : e.finished)
        emit commandFinished(f.known, f.status, f.duration.count());
}

// --- Entrada ---------------------------------------------------------------------------------------

void TerminalSession::userInput(const TerminalInput& input) {
    if (router_)
        router_(this, input);
    else
        applyInput(input);
}

void TerminalSession::applyInput(const TerminalInput& input) {
    using zenor::terminal::Key;
    if (!active()) {
        if (input.kind == TerminalInput::Kind::Key && input.key == Key::Enter)
            reconnect();
        return;
    }
    auto& t = *core_->terminal;
    switch (input.kind) {
    case TerminalInput::Kind::Text:
        send(t.encodeText(input.text, input.modifiers));
        break;
    case TerminalInput::Kind::Key:
        if (input.key == Key::Backspace && (input.modifiers & ~zenor::terminal::Shift) == 0) {
            send(profile().backspaceCtrlH ? "\x08" : "\x7f");
            break;
        }
        send(t.encodeKey(input.key, input.modifiers, input.number));
        break;
    case TerminalInput::Kind::Raw:
        send(input.text);
        break;
    case TerminalInput::Kind::Paste:
        sendPaste(input.text);
        break;
    }
}

void TerminalSession::send(std::string bytes) {
    if (bytes.empty() || !shellOpen_)
        return;
    if (localShell_) {
        localShell_->write(bytes);
        return;
    }
    link_.post([core = core_, id = shell_, bytes = std::move(bytes)](SshConnection& c) {
        c.write(id, core->charset ? core->charset->fromUtf8(bytes) : bytes);
    });
}

void TerminalSession::sendPaste(const std::string& text) {
    if (profile().pasteDelayMs <= 0 || text.find('\r') == std::string::npos) {
        send(core_->terminal->encodePaste(text));
        return;
    }
    // TER-13: equipamentos lentos perdem o que chega rápido demais.
    std::size_t start = 0;
    while (start < text.size()) {
        const auto end = text.find('\r', start);
        delayedLines_.push_back(text.substr(start, end == std::string::npos ? end : end - start + 1));
        start = end == std::string::npos ? text.size() : end + 1;
    }
    if (!delayTimer_.isActive())
        sendDelayedLine();
}

void TerminalSession::sendDelayedLine() {
    if (delayedLines_.empty())
        return;
    send(delayedLines_.front());
    delayedLines_.pop_front();
    if (!delayedLines_.empty())
        delayTimer_.start(profile().pasteDelayMs);
}

void TerminalSession::pasteClipboard() {
    if (const QClipboard* clipboard = QGuiApplication::clipboard())
        requestPaste(clipboard->text());
}

void TerminalSession::requestPaste(const QString& text) {
    if (text.isEmpty() || !active())
        return;
    auto paste = sanitizePaste(text.toStdString());
    if (paste.text.empty())
        return;
    QVariantMap scope = pasteScope_ ? pasteScope_() : QVariantMap{};
    const int servers = std::max(1, scope.value(QStringLiteral("servers")).toInt());
    const bool production = production_ || scope.value(QStringLiteral("production")).toBool();
    const bool several = paste.lines > 1;
    if (servers > 1 || (several && (production || settings_->warnMultilinePaste()))) {
        QString preview = qs(paste.text);
        preview.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        scope["servers"] = servers;
        scope["production"] = production;
        // A quebra do fim executa, mas não é uma linha a mais para quem lê.
        scope["lines"] = paste.lines - (several && paste.text.back() == '\r' ? 1 : 0);
        scope["changed"] = paste.changed;
        constexpr qsizetype kShown = 20000;
        scope["text"] = preview.size() <= kShown
                            ? preview
                            : preview.left(kShown) + QLatin1Char('\n') +
                                  tr("[mais %1 caracteres que não cabem aqui]").arg(preview.size() - kShown);
        if (!scope.contains(QStringLiteral("names")))
            scope["names"] = QStringList{name()};
        pendingPaste_ = std::move(paste);
        emit pasteConfirmation(scope);
        return;
    }
    userInput({TerminalInput::Kind::Paste, paste.text});
}

void TerminalSession::confirmPaste(bool accepted) {
    const auto paste = std::exchange(pendingPaste_, std::nullopt);
    if (accepted && paste)
        userInput({TerminalInput::Kind::Paste, paste->text});
}

void TerminalSession::insertText(const QString& text) {
    // Nunca executa: a última quebra de linha sai, e a pessoa tecla Enter.
    auto paste = sanitizePaste(text.toStdString());
    while (!paste.text.empty() && paste.text.back() == '\r')
        paste.text.pop_back();
    if (!paste.text.empty())
        userInput({TerminalInput::Kind::Paste, paste.text});
}

bool TerminalSession::atPasswordPrompt() const {
    return zenor::terminal::looksLikePasswordPrompt(core_->terminal->cursorLineText());
}

void TerminalSession::note(const QString& text) {
    (void)core_->terminal->feed("\r\x1b[0;7m " + text.toStdString() + " \x1b[0m\r\n");
    emit outputChanged();
}

// --- Terminal -----------------------------------------------------------------------------------------

void TerminalSession::clearScrollback() {
    core_->terminal->clearScrollback();
    emit outputChanged();
}

void TerminalSession::resetTerminal() {
    core_->terminal->reset();
    emit outputChanged();
}

bool TerminalSession::logging() const {
    const std::lock_guard lock(core_->mutex);
    return core_->log != nullptr;
}

bool TerminalSession::startLogging(const QString& directory) {
    if (logging())
        return true;
    const QString dir = directory.isEmpty() ? settings_->logDirectory() : directory;
    const QString base = QString::fromStdString(zenor::transfer::sanitizeRemoteName(name().toStdString()));
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
    QString path;
    int fd = -1;
    if (QDir().mkpath(dir)) {
        for (int n = 0; n < 100 && fd < 0; ++n) {
            path = QStringLiteral("%1/%2-%3%4.log")
                       .arg(dir, base, stamp, n == 0 ? QString() : QStringLiteral("-%1").arg(n));
            fd = ::open(QFile::encodeName(path).constData(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (fd < 0 && errno != EEXIST)
                break;
        }
    }
    auto file = std::make_unique<QFile>();
    if (fd < 0 ||
        !file->open(fd, QIODevice::WriteOnly | QIODevice::Unbuffered, QFileDevice::AutoCloseHandle)) {
        if (fd >= 0)
            ::close(fd);
        logFile_.clear();
        emit loggingChanged();
        return false;
    }
    {
        const std::lock_guard lock(core_->mutex);
        core_->log = std::move(file);
        core_->logFilter = {};
    }
    logFile_ = path;
    emit loggingChanged();
    return true;
}

void TerminalSession::stopLogging() {
    {
        const std::lock_guard lock(core_->mutex);
        if (!core_->log)
            return;
        core_->log.reset();
    }
    emit loggingChanged();
}

QString TerminalSession::saveText(const QUrl& file) {
    QFile out(file.toLocalFile());
    const QByteArray text = QByteArray::fromStdString(core_->terminal->allText());
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        !out.setPermissions(QFile::ReadOwner | QFile::WriteOwner) || out.write(text) != text.size())
        return tr("Não foi possível gravar o arquivo: %1").arg(out.errorString());
    return {};
}

void TerminalSession::offerShellIntegration() {
    const auto offer = [this](const std::string& output) {
        std::string shell = trimmed(output);
        shell = shell.substr(shell.rfind('/') + 1);
        emit shellIntegrationOffered(qs(shell), qs(shellIntegrationCommand(shell)).trimmed());
    };
    if (local_) {
        const struct passwd* user = ::getpwuid(::getuid());
        offer(user != nullptr && user->pw_shell != nullptr ? user->pw_shell : "");
        return;
    }
    runCommand("printf '%s\\n' \"$SHELL\"", [offer](int, const std::string& output) { offer(output); });
}

void TerminalSession::enableShellIntegration(const QString& shell) {
    const auto command = shellIntegrationCommand(shell.toStdString());
    if (!command.empty())
        send(command + "\r");
}

// --- Comandos em canais próprios ---------------------------------------------------------------------------

void TerminalSession::runCommand(const std::string& command, CommandDone done, std::size_t maxBytes) {
    if (!link_.connected()) {
        QMetaObject::invokeMethod(this, [done = std::move(done)] { done(-1, {}); }, Qt::QueuedConnection);
        return;
    }
    const auto output = std::make_shared<std::string>();
    const auto answered = std::make_shared<std::atomic<bool>>(false);
    const auto core = core_;
    const auto finish = [core, output, answered, done = std::move(done)](int status) {
        if (answered->exchange(true))
            return;
        core->toOwner([done, output, status](TerminalSession&) { done(status, *output); });
    };
    ChannelEvents e;
    e.opened = [finish](bool ok, const std::string&) {
        if (!ok)
            finish(-1);
    };
    e.data = [output, maxBytes](std::string_view data, bool isError) {
        if (!isError && output->size() < maxBytes)
            output->append(data.substr(0, maxBytes - output->size()));
    };
    e.closed = finish;
    link_.post([command, e](SshConnection& c) { c.sendEof(c.exec(command, e)); });
}

// --- Monitor (MON-01)
// ------------------------------------------------------------------------------------------

void TerminalSession::setMonitorEnabled(bool on) {
    if (monitorEnabled_ == on)
        return;
    monitorEnabled_ = on;
    if (on)
        startMonitor();
    else
        stopMonitor();
    emit monitorChanged();
}

void TerminalSession::startMonitor() {
    if (monitorRunning_ || !link_.connected())
        return;
    monitorRunning_ = true;
    monitorBuffer_.clear();
    lastSample_.reset();
    const auto core = core_;
    const quint64 epoch = epoch_;
    ChannelEvents e;
    e.data = [core, epoch](std::string_view data, bool isError) {
        if (!isError)
            core->toOwner([epoch, text = std::string(data)](TerminalSession& s) {
                if (s.epoch_ == epoch)
                    s.onMonitorData(text);
            });
    };
    const auto ended = [core, epoch] {
        core->toOwner([epoch](TerminalSession& s) {
            if (s.epoch_ != epoch || !s.monitorRunning_)
                return;
            s.monitorRunning_ = false;
            if (s.monitorEnabled_) {
                s.monitor_ = {{"available", false}};
                emit s.monitorChanged();
            }
        });
    };
    e.opened = [ended](bool ok, const std::string&) {
        if (!ok)
            ended();
    };
    e.closed = [ended](int) { ended(); };
    link_.post([core, e](SshConnection& c) {
        const auto id = c.exec(monitorCommand(kMonitorSeconds), e);
        core->toOwner([id](TerminalSession& s) {
            s.monitorChannel_ = id;
            if (!s.monitorRunning_) // desligado antes de abrir
                s.link_.post([id](SshConnection& connection) { connection.closeChannel(id); });
        });
    });
}

void TerminalSession::stopMonitor() {
    if (!monitorRunning_)
        return;
    monitorRunning_ = false;
    monitor_.clear();
    link_.post([id = monitorChannel_](SshConnection& c) { c.closeChannel(id); });
}

void TerminalSession::onMonitorData(const std::string& data) {
    monitorBuffer_ += data;
    if (monitorBuffer_.size() > 256 * 1024) // não é a nossa saída
        monitorBuffer_.clear();
    for (;;) {
        const auto end = monitorBuffer_.find(kMonitorEnd);
        if (end == std::string::npos)
            return;
        const auto sample = parseMonitorBlock(std::string_view(monitorBuffer_).substr(0, end));
        monitorBuffer_.erase(0, end + kMonitorEnd.size());
        if (!sample)
            continue;
        QVariantMap m{{"available", true}};
        const double seconds =
            lastSample_ ? std::max(0.1, static_cast<double>(sampleClock_.elapsed()) / 1000.0) : 0;
        if (lastSample_ && sample->cpuTotal > lastSample_->cpuTotal) {
            m["cpu"] =
                100.0 *
                static_cast<double>(sample->cpuBusy - std::min(sample->cpuBusy, lastSample_->cpuBusy)) /
                static_cast<double>(sample->cpuTotal - lastSample_->cpuTotal);
            const auto rate = [&](std::uint64_t now, std::uint64_t before) {
                return tr("%1/s").arg(QLocale().formattedDataSize(
                    static_cast<qint64>(static_cast<double>(now >= before ? now - before : 0) / seconds), 1));
            };
            m["received"] = rate(sample->netReceived, lastSample_->netReceived);
            m["sent"] = rate(sample->netSent, lastSample_->netSent);
        }
        const auto kb = [](std::uint64_t v) {
            return QLocale().formattedDataSize(static_cast<qint64>(v) * 1024, 1);
        };
        const auto percent = [](std::uint64_t used, std::uint64_t total) {
            return total == 0 ? 0.0 : 100.0 * static_cast<double>(used) / static_cast<double>(total);
        };
        m["memory"] = percent(sample->memoryUsedKb, sample->memoryTotalKb);
        m["memoryText"] = tr("%1 de %2").arg(kb(sample->memoryUsedKb), kb(sample->memoryTotalKb));
        m["disk"] = percent(sample->diskUsedKb, sample->diskTotalKb);
        m["diskText"] = tr("%1 de %2").arg(kb(sample->diskUsedKb), kb(sample->diskTotalKb));
        m["users"] = sample->users;
        const auto up = sample->uptimeSeconds;
        m["uptime"] = up >= 86400  ? tr("%1 d %2 h").arg(up / 86400).arg(up / 3600 % 24)
                      : up >= 3600 ? tr("%1 h %2 min").arg(up / 3600).arg(up / 60 % 60)
                                   : tr("%1 min").arg(up / 60);
        lastSample_ = sample;
        sampleClock_.start();
        monitor_ = m;
        emit monitorChanged();
    }
}

// --- Portas e túneis (TUN-02, TUN-04, TUN-09)
// --------------------------------------------------------------------

void TerminalSession::refreshPorts() {
    if (portsLoading_ || !link_.connected())
        return;
    portsLoading_ = true;
    emit portsChanged();
    runCommand(listeningPortsCommand(), [this](int status, const std::string& output) {
        portsLoading_ = false;
        portList_ = parseListeningPorts(output);
        ports_.clear();
        for (const auto& p : portList_)
            ports_ << QVariantMap{{"port", p.port},
                                  {"address", qs(p.address)},
                                  {"program", shown(p.program)},
                                  {"onlyLocal", p.address.rfind("127.", 0) == 0 || p.address == "::1"}};
        portsMessage_ = !portList_.empty() ? QString()
                        : status == 0      ? tr("Nenhuma porta aberta neste servidor.")
                                           : tr("Este servidor não informa as portas abertas.");
        emit portsChanged();
    });
}

void TerminalSession::openPortInBrowser(int index) {
    if (index < 0 || index >= static_cast<int>(portList_.size()))
        return;
    const auto& p = portList_[static_cast<std::size_t>(index)];
    TunnelSpec spec;
    spec.targetHost = tunnelTargetFor(p);
    spec.targetPort = p.port;
    for (auto& t : tunnels_) {
        if (t.spec.kind == TunnelKind::Local && t.spec.targetHost == spec.targetHost &&
            t.spec.targetPort == spec.targetPort && t.status.active) {
            QDesktopServices::openUrl(QUrl(
                QStringLiteral("%1://127.0.0.1:%2/").arg(qs(webSchemeFor(p.port))).arg(t.status.boundPort)));
            return;
        }
    }
    addTunnel(p.program.empty() ? tr("Porta %1").arg(p.port) : shown(p.program), spec, true);
}

void TerminalSession::createPortTunnel(int index) {
    if (index < 0 || index >= static_cast<int>(portList_.size()))
        return;
    const auto& p = portList_[static_cast<std::size_t>(index)];
    TunnelSpec spec;
    spec.targetHost = tunnelTargetFor(p);
    spec.targetPort = p.port;
    addTunnel(p.program.empty() ? tr("Porta %1").arg(p.port) : shown(p.program), spec);
}

void TerminalSession::addTunnel(const QString& name, const TunnelSpec& spec, bool openInBrowser) {
    TunnelRow row;
    row.name = name;
    row.spec = spec;
    row.spec.id = nextTunnel_++;
    row.status.id = row.spec.id;
    row.browser = openInBrowser;
    row.scheme = qs(webSchemeFor(spec.targetPort));
    tunnels_.push_back(row);
    link_.post([s = row.spec](SshConnection& c) { c.addTunnel(s); });
    emit tunnelsChanged();
}

void TerminalSession::startTunnels() {
    for (const auto& t : tunnels_)
        link_.post([s = t.spec](SshConnection& c) { c.addTunnel(s); });
}

void TerminalSession::stopTunnel(double id) {
    const auto wanted = static_cast<std::uint64_t>(id);
    link_.post([wanted](SshConnection& c) { c.removeTunnel(wanted); });
    std::erase_if(tunnels_, [&](const TunnelRow& t) { return t.spec.id == wanted; });
    emit tunnelsChanged();
}

void TerminalSession::onTunnel(const TunnelStatus& status) {
    for (auto& t : tunnels_) {
        if (t.spec.id != status.id)
            continue;
        const bool failedNow = !status.error.empty() && status.error != t.status.error;
        t.status = status;
        if (status.active && std::exchange(t.browser, false))
            QDesktopServices::openUrl(
                QUrl(QStringLiteral("%1://127.0.0.1:%2/").arg(t.scheme).arg(status.boundPort)));
        if (failedNow)
            emit tunnelFailed(SshLink::tunnelErrorText(t.spec, status.error));
        emit tunnelsChanged();
        return;
    }
}

QVariantList TerminalSession::tunnels() const {
    QVariantList out;
    for (const auto& t : tunnels_)
        out << QVariantMap{{"id", static_cast<double>(t.spec.id)},
                           {"name", t.name},
                           {"path", SshLink::tunnelPath(t.spec, link_.host(), t.status.boundPort)},
                           {"active", t.status.active},
                           {"port", t.status.boundPort},
                           {"connections", t.status.connections},
                           {"traffic", QLocale().formattedDataSize(
                                           static_cast<qint64>(t.status.bytesIn + t.status.bytesOut), 1)},
                           {"error", SshLink::tunnelErrorText(t.spec, t.status.error)}};
    return out;
}
