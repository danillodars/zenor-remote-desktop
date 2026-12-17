#include "SshLink.h"

#include "DiagnosticsSupport.h"
#include "core/DiagnosticLog.h"
#include "terminal/TerminalText.h"

#include <QMetaObject>
#include <QPointer>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <optional>

using namespace zenor::ssh;

// A thread da conexão nunca toca no SshLink: pede à GUI pela ponte e espera
// aqui. Uma conexão nova tem uma ponte nova; a antiga só responde "não".
struct SshLink::Bridge {
    std::mutex mutex;
    std::condition_variable wake;
    SshLink* owner = nullptr; // nulo depois que a conexão foi largada
    bool waiting = false;
    std::optional<HostKeyAnswer> hostKey;
    std::optional<AuthAnswer> auth;

    void toOwner(std::function<void(SshLink&)> task) {
        const std::lock_guard lock(mutex);
        if (owner == nullptr)
            return;
        QMetaObject::invokeMethod(
            owner, [owner = owner, task = std::move(task)] { task(*owner); }, Qt::QueuedConnection);
    }
    void abandon() {
        const std::lock_guard lock(mutex);
        owner = nullptr;
        wake.notify_all();
    }
};

namespace {

bool asksPassword(const AuthQuestion& q) {
    if (q.kind == AuthQuestion::Kind::Password || q.kind == AuthQuestion::Kind::KeyPassphrase)
        return true;
    // Muitos servidores pedem a senha comum por perguntas (PAM). Um código
    // de uso único nunca vem do cofre nem vai para ele.
    return q.kind == AuthQuestion::Kind::Interactive && q.prompts.size() == 1 && !q.prompts.front().echo &&
           zenor::terminal::looksLikePasswordPrompt(q.prompts.front().text);
}

QString clean(const std::string& text) {
    return QString::fromStdString(zenor::terminal::displayText(text, 500));
}

} // namespace

SshLink::SshLink(QObject* parent) : QObject(parent) {}

SshLink::~SshLink() {
    if (bridge_)
        bridge_->abandon();
    if (connection_)
        connection_->stop();
    auto& log = zenor::core::DiagnosticLog::instance();
    for (auto& s : protected_) {
        log.removeSecret(s);
        wipeSecret(s);
    }
    for (auto& p : pending_)
        wipeSecret(p.secret);
}

void SshLink::configure(Setup setup, CredentialVault* vault) {
    setup_ = std::move(setup);
    vault_ = vault;
}

QString SshLink::serverLabel(const std::string& user, const std::string& host, quint16 port) {
    return QString::fromStdString(formatSshAddress(user, host, port == 22 ? 0 : port));
}

QString SshLink::host() const {
    return serverLabel({}, setup_.profile.host, setup_.profile.port);
}

void SshLink::setState(int state) {
    if (state_ == state)
        return;
    state_ = state;
    emit stateChanged();
}

void SshLink::open() {
    if (bridge_)
        bridge_->abandon();
    if (connection_)
        connection_->stop();
    setPrompt({});
    closed_ = {};
    rejectedReason_.clear();
    bridge_ = std::make_shared<Bridge>();
    bridge_->owner = this;
    connection_ = std::make_unique<SshConnection>();
    const auto bridge = bridge_;

    SshCallbacks c;
    c.onState = [bridge](SshState s) {
        if (s == SshState::Closed || s == SshState::Idle)
            return; // o fim vem por onClosed, com o motivo
        bridge->toOwner([s](SshLink& l) {
            const int state = static_cast<int>(s);
            if (state == Connected)
                l.savePending();
            l.setState(state);
            if (state == Connected)
                emit l.opened();
        });
    };
    c.onHostKey = [bridge](const HostKeyQuestion& q) {
        std::unique_lock lock(bridge->mutex);
        if (bridge->owner == nullptr)
            return HostKeyAnswer::Reject;
        bridge->hostKey.reset();
        QMetaObject::invokeMethod(
            bridge->owner, [owner = bridge->owner, q] { owner->showHostKey(q); }, Qt::QueuedConnection);
        bridge->wake.wait(lock, [&] { return bridge->owner == nullptr || bridge->hostKey; });
        return bridge->hostKey.value_or(HostKeyAnswer::Reject);
    };
    c.onAuth = [bridge](const AuthQuestion& q) {
        std::unique_lock lock(bridge->mutex);
        if (bridge->owner == nullptr)
            return AuthAnswer{};
        bridge->auth.reset();
        QMetaObject::invokeMethod(
            bridge->owner, [owner = bridge->owner, q] { owner->handleAuth(q); }, Qt::QueuedConnection);
        bridge->wake.wait(lock, [&] { return bridge->owner == nullptr || bridge->auth; });
        AuthAnswer answer = bridge->auth.value_or(AuthAnswer{});
        if (bridge->auth)
            for (auto& v : bridge->auth->values)
                wipeSecret(v);
        bridge->auth.reset();
        return answer;
    };
    c.onClosed = [bridge](const SshClosed& closed) {
        bridge->toOwner([closed](SshLink& l) {
            l.closed_ = closed;
            l.setPrompt({});
            for (auto& p : l.pending_) // senha não aceita: nunca vai ao cofre
                wipeSecret(p.secret);
            l.pending_.clear();
            if (closed.failure != SshFailure::None && closed.failure != SshFailure::Canceled)
                zenor::core::DiagnosticLog::instance().setLastError(l.errorTitle().toStdString());
            l.setState(Closed);
            emit l.closed(closed.failure != SshFailure::None && closed.failure != SshFailure::Canceled);
        });
    };
    c.onTunnel = [bridge](const TunnelStatus& status) {
        bridge->toOwner([status](SshLink& l) { emit l.tunnelStatus(status); });
    };

    zenor::core::DiagnosticLog::instance().beginAttempt();
    setState(Connecting);
    SshConnectOptions options;
    options.profile = setup_.profile;
    options.jumps = setup_.jumps;
    connection_->start(std::move(options), std::move(c));
}

void SshLink::close() {
    if (state_ == Idle || state_ == Closed)
        return;
    if (bridge_)
        bridge_->abandon();
    if (connection_)
        connection_->stop();
    setPrompt({});
    closed_ = {SshFailure::Canceled, {}, {}};
    setState(Closed);
    emit closed(false);
}

void SshLink::post(std::function<void(SshConnection&)> task) {
    if (connection_ && state_ == Connected)
        connection_->post(std::move(task));
}

// --- Perguntas ------------------------------------------------------------------

void SshLink::setPrompt(const QVariantMap& prompt) {
    if (prompt.isEmpty() && prompt_.isEmpty())
        return;
    prompt_ = prompt;
    emit promptChanged();
}

void SshLink::showHostKey(const HostKeyQuestion& q) {
    if (setup_.batch) {
        rejectedReason_ = q.changed ? QStringLiteral("host-key-changed") : QStringLiteral("host-key-unknown");
        answerHostKey(Reject);
        return;
    }
    QStringList known;
    for (const auto& f : q.knownFingerprints)
        known << QString::fromStdString(f);
    setPrompt({{"kind", QStringLiteral("hostKey")},
               {"server", serverLabel({}, q.host, q.port)},
               {"jump", q.jump},
               {"keyType", QString::fromStdString(q.keyType)},
               {"fingerprint", QString::fromStdString(q.fingerprint)},
               {"changed", q.changed},
               {"known", known}});
}

void SshLink::answerHostKey(int choice) {
    if (!bridge_)
        return;
    setPrompt({});
    const std::lock_guard lock(bridge_->mutex);
    bridge_->hostKey = choice == Save && !setup_.publicMode ? HostKeyAnswer::Save
                       : choice == Once || choice == Save   ? HostKeyAnswer::Once
                                                            : HostKeyAnswer::Reject;
    bridge_->wake.notify_all();
}

void SshLink::handleAuth(const AuthQuestion& q) {
    authQuestion_ = q;
    if (setup_.keyOnly && !q.jump && q.kind != AuthQuestion::Kind::KeyPassphrase) {
        cancelPrompt();
        return;
    }
    if (vault_ == nullptr || setup_.publicMode || q.retry || !asksPassword(q) || vault_->unavailable() ||
        (setup_.profile.promptForPassword && q.kind != AuthQuestion::Kind::KeyPassphrase && !q.jump)) {
        showAuth(q);
        return;
    }
    const std::weak_ptr<Bridge> bridge = bridge_;
    vault_->lookup(q.target,
                   [this, guard = QPointer<SshLink>(this), bridge, q](CredentialVault::Credential found) {
                       if (!guard || bridge.lock() != bridge_ || state_ == Closed)
                           return;
                       if (!found) {
                           showAuth(q);
                           return;
                       }
                       protect(found->secret);
                       const std::lock_guard lock(bridge_->mutex);
                       bridge_->auth = AuthAnswer{true, {found->secret}};
                       bridge_->wake.notify_all();
                   });
}

void SshLink::showAuth(const AuthQuestion& q) {
    if (setup_.batch) {
        rejectedReason_ = QStringLiteral("needs-password");
        cancelPrompt();
        return;
    }
    QVariantList fields;
    QString kind;
    switch (q.kind) {
    case AuthQuestion::Kind::UserName:
        kind = QStringLiteral("user");
        fields << QVariantMap{{"label", tr("Usuário")}, {"echo", true}};
        break;
    case AuthQuestion::Kind::Password:
        kind = QStringLiteral("password");
        fields << QVariantMap{{"label", tr("Senha")}, {"echo", false}};
        break;
    case AuthQuestion::Kind::KeyPassphrase:
        kind = QStringLiteral("passphrase");
        fields << QVariantMap{{"label", tr("Frase de proteção da chave")}, {"echo", false}};
        break;
    case AuthQuestion::Kind::Interactive:
        kind = QStringLiteral("interactive");
        for (const auto& p : q.prompts)
            fields << QVariantMap{{"label", clean(p.text)}, {"echo", p.echo}};
        break;
    }
    setPrompt(
        {{"kind", kind},
         {"server", serverLabel({}, q.host, q.port)},
         {"user", QString::fromStdString(q.user)},
         {"jump", q.jump},
         {"retry", q.retry},
         {"keyFile", QString::fromStdString(q.keyFile)},
         {"title", clean(q.title)},
         {"instruction", clean(q.instruction)},
         {"fields", fields},
         {"canRemember", asksPassword(q) && !setup_.publicMode && vault_ != nullptr && vault_->available()}});
}

void SshLink::answerAuth(const QStringList& values, bool remember) {
    if (!bridge_)
        return;
    setPrompt({});
    AuthAnswer answer;
    answer.accepted = true;
    for (const auto& v : values)
        answer.values.push_back(v.toStdString());
    if (authQuestion_.kind == AuthQuestion::Kind::UserName) {
        if (!values.isEmpty() && !authQuestion_.jump)
            setup_.profile.username = answer.values.front();
    } else {
        for (std::size_t i = 0; i < answer.values.size(); ++i)
            if (i >= authQuestion_.prompts.size() || !authQuestion_.prompts[i].echo)
                protect(answer.values[i]);
        std::erase_if(pending_, [&](const Pending& p) { return p.target == authQuestion_.target; });
        if (remember && asksPassword(authQuestion_) && !setup_.publicMode && !answer.values.empty())
            pending_.push_back({authQuestion_.target, authQuestion_.user, answer.values.front()});
    }
    const std::lock_guard lock(bridge_->mutex);
    bridge_->auth = std::move(answer);
    bridge_->wake.notify_all();
}

void SshLink::cancelPrompt() {
    if (!bridge_)
        return;
    setPrompt({});
    const std::lock_guard lock(bridge_->mutex);
    bridge_->hostKey = HostKeyAnswer::Reject;
    bridge_->auth = AuthAnswer{};
    bridge_->wake.notify_all();
}

void SshLink::protect(const std::string& secret) {
    if (secret.empty() || std::find(protected_.begin(), protected_.end(), secret) != protected_.end())
        return;
    protected_.push_back(secret);
    zenor::core::DiagnosticLog::instance().addSecret(secret);
}

void SshLink::savePending() {
    for (auto& p : pending_) {
        if (vault_ != nullptr)
            vault_->store(p.target, p.user, p.secret);
        wipeSecret(p.secret);
    }
    pending_.clear();
}

// --- Erros (SSH-12) ----------------------------------------------------------------

QString SshLink::errorId() const {
    if (state_ != Closed || closed_.failure == SshFailure::None || closed_.failure == SshFailure::Canceled)
        return rejectedReason_;
    return rejectedReason_.isEmpty() ? QString::fromLatin1(sshFailureId(closed_.failure)) : rejectedReason_;
}

QString SshLink::failureTitle(SshFailure failure, const QString& server) {
    switch (failure) {
    case SshFailure::None:
        return tr("A sessão terminou.");
    case SshFailure::Dns:
        return tr("O endereço %1 não foi encontrado.").arg(server);
    case SshFailure::Unreachable:
        return tr("Não foi possível chegar a %1.").arg(server);
    case SshFailure::PortClosed:
        return tr("%1 recusou a conexão.").arg(server);
    case SshFailure::Timeout:
        return tr("%1 não respondeu a tempo.").arg(server);
    case SshFailure::Proxy:
        return tr("O proxy não abriu a conexão com %1.").arg(server);
    case SshFailure::Protocol:
        return tr("%1 não respondeu como um servidor SSH.").arg(server);
    case SshFailure::Algorithms:
        return tr("%1 só aceita métodos de criptografia que o Zenor não usa.").arg(server);
    case SshFailure::HostKeyRejected:
        return tr("A identidade de %1 não foi aceita.").arg(server);
    case SshFailure::HostKeyRevoked:
        return tr("A identidade de %1 foi revogada.").arg(server);
    case SshFailure::AuthRejected:
        return tr("%1 recusou a senha ou a chave.").arg(server);
    case SshFailure::NoAuthMethods:
        return tr("%1 não aceita nenhuma das formas de entrada disponíveis.").arg(server);
    case SshFailure::Canceled:
        return tr("A conexão foi cancelada.");
    case SshFailure::NetworkLost:
        return tr("A conexão com %1 caiu.").arg(server);
    case SshFailure::ServerClosed:
        return tr("%1 encerrou a conexão.").arg(server);
    case SshFailure::Internal:
        break;
    }
    return tr("Não foi possível conectar a %1.").arg(server);
}

QString SshLink::failureAdvice(SshFailure failure) {
    switch (failure) {
    case SshFailure::Dns:
        return tr("Confira se o nome está escrito certo. Se for um servidor da empresa, a VPN precisa estar "
                  "ligada.");
    case SshFailure::Unreachable:
        return tr("Confira a rede, a VPN e se o servidor está ligado.");
    case SshFailure::PortClosed:
        return tr("O serviço SSH pode estar parado ou em outra porta. Confira a porta na conexão.");
    case SshFailure::Timeout:
        return tr("O servidor pode estar desligado, ou um firewall bloqueia a porta.");
    case SshFailure::Proxy:
        return tr("Confira o endereço e a porta do proxy em Segurança e rede.");
    case SshFailure::Protocol:
        return tr("A porta pode ser de outro serviço. O SSH costuma usar a porta 22.");
    case SshFailure::Algorithms:
        return tr("É comum em equipamentos de rede antigos. Se você confia nele, ligue \"Aceitar algoritmos "
                  "antigos\" em Segurança e rede, só nesta conexão.");
    case SshFailure::HostKeyRejected:
        return tr("Nenhuma senha foi enviada. Confirme a impressão digital com quem administra o servidor.");
    case SshFailure::HostKeyRevoked:
        return tr("Ela está marcada como revogada neste computador e não pode ser aceita. Fale com quem "
                  "administra o servidor.");
    case SshFailure::AuthRejected:
        return tr("Confira o usuário e a senha. Se o servidor só aceita chaves, escolha a chave em Básico.");
    case SshFailure::NoAuthMethods:
        return tr(
            "O servidor pode aceitar só chaves. Crie ou escolha uma chave e peça para autorizá-la nele.");
    case SshFailure::NetworkLost:
        return tr("O texto continua aqui. Reconectar abre uma sessão nova no servidor.");
    case SshFailure::ServerClosed:
        return tr("O servidor pode ter sido reiniciado, ou limita o número de conexões.");
    default:
        return {};
    }
}

QString SshLink::errorTitle() const {
    if (rejectedReason_ == QLatin1String("host-key-changed"))
        return tr("A identidade de %1 mudou.").arg(host());
    if (rejectedReason_ == QLatin1String("host-key-unknown"))
        return tr("A identidade de %1 ainda não é conhecida.").arg(host());
    if (rejectedReason_ == QLatin1String("needs-password"))
        return tr("%1 pede uma senha que não está salva.").arg(host());
    if (state_ != Closed)
        return {};
    if (!closed_.jumpHost.empty())
        return tr("Servidor de salto: %1")
            .arg(failureTitle(closed_.failure, QString::fromStdString(closed_.jumpHost)));
    return failureTitle(closed_.failure, host());
}

QString SshLink::errorAdvice() const {
    if (!rejectedReason_.isEmpty())
        return tr("Conecte uma vez pelo terminal para conferir.");
    return state_ == Closed ? failureAdvice(closed_.failure) : QString();
}

QString SshLink::errorDetail() const {
    return clean(closed_.detail);
}

QString SshLink::tunnelPath(const TunnelSpec& spec, const QString& server, quint16 boundPort) {
    const int port = boundPort != 0 ? boundPort : spec.listenPort;
    const QString portText = port != 0 ? tr("porta %1").arg(port) : tr("uma porta livre");
    const bool exposed =
        spec.bindAddress != "127.0.0.1" && spec.bindAddress != "::1" && spec.bindAddress != "localhost";
    const QString target = serverLabel({}, spec.targetHost, 0) + QStringLiteral(":%1").arg(spec.targetPort);
    switch (spec.kind) {
    case TunnelKind::Remote:
        return tr("%1, %2 → este computador → %3").arg(server, portText, target);
    case TunnelKind::Dynamic:
        return (exposed ? tr("Rede deste computador, %1 → %2 → qualquer endereço (proxy SOCKS5)")
                        : tr("Este computador, %1 → %2 → qualquer endereço (proxy SOCKS5)"))
            .arg(portText, server);
    case TunnelKind::Local:
        break;
    }
    return (exposed ? tr("Rede deste computador, %1 → %2 → %3") : tr("Este computador, %1 → %2 → %3"))
        .arg(portText, server, target);
}

QString SshLink::tunnelErrorText(const TunnelSpec& spec, const std::string& error) {
    if (error.empty())
        return {};
    if (error == "in-use")
        return tr("A porta %1 já está em uso neste computador.").arg(spec.listenPort);
    if (error == "permission")
        return tr("Este computador não permite usar a porta %1. Escolha uma acima de 1024.")
            .arg(spec.listenPort);
    if (error == "address")
        return tr("O endereço %1 não existe neste computador.").arg(QString::fromStdString(spec.bindAddress));
    if (error == "refused-remote")
        return tr("O servidor não deixou abrir a porta %1 nele.").arg(spec.listenPort);
    if (error == "refused")
        return tr("O servidor não conseguiu chegar a %1:%2.")
            .arg(QString::fromStdString(spec.targetHost))
            .arg(spec.targetPort);
    return clean(error);
}

QString SshLink::errorReport() const {
    return QStringLiteral("%1\n%2\n%3\n%4")
        .arg(errorTitle(), errorId(), errorDetail(), desktop::versionSummary());
}
