#include "SessionViewModel.h"

#include "CredentialVault.h"
#include "DiagnosticsSupport.h"
#include "clipboard/DibFormat.h"
#include "core/DiagnosticLog.h"
#include "core/Diagnostics.h"
#include "core/FreeRdpCompat.h"
#include "core/UserName.h"
#include "display/DisplayGeometry.h"
#include "transfer/PathSafety.h"

#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QMimeData>
#include <QPointer>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <cstring>
#include <utility>

using zenor::core::FailureCategory;
using zenor::core::SessionState;

namespace {

// QMimeData local -> conteúdo neutro (texto, HTML, RTF, imagem como DIB,
// arquivos como uri-list).
zenor::clipboard::ClipboardContent contentFromMimeData(const QMimeData* mime) {
    zenor::clipboard::ClipboardContent content;
    if (mime == nullptr)
        return content;
    if (mime->hasText())
        content.textUtf8 = mime->text().toStdString();
    if (mime->hasHtml())
        content.htmlUtf8 = mime->html().toStdString();
    for (const auto* rtf : {"text/rtf", "application/rtf", "text/richtext"}) {
        if (mime->hasFormat(QString::fromLatin1(rtf))) {
            content.rtf = mime->data(QString::fromLatin1(rtf)).toStdString();
            break;
        }
    }
    if (mime->hasImage()) {
        const auto image = qvariant_cast<QImage>(mime->imageData());
        if (!image.isNull()) {
            QByteArray bmp;
            QBuffer buffer(&bmp);
            buffer.open(QIODevice::WriteOnly);
            if (image.save(&buffer, "BMP")) {
                const std::vector<std::uint8_t> bytes(bmp.constBegin(), bmp.constEnd());
                content.dib = zenor::clipboard::bmpToDib(bytes);
            }
        }
    }
    if (mime->hasUrls()) {
        std::string uriList;
        for (const QUrl& url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            uriList += url.toString(QUrl::FullyEncoded).toStdString();
            uriList += "\r\n";
        }
        content.uriList = uriList;
    }
    return content;
}

QVariantMap certificateToMap(const zenor::security::CertificateInfo& info, bool changed) {
    QVariantMap m;
    m["host"] = QString::fromStdString(info.host);
    m["port"] = info.port;
    m["commonName"] = QString::fromStdString(info.commonName);
    m["subject"] = QString::fromStdString(info.subject);
    m["issuer"] = QString::fromStdString(info.issuer);
    QString fp;
    const auto raw = QString::fromStdString(info.fingerprintSha256).toUpper();
    for (int i = 0; i < raw.size(); i += 2)
        fp += (i > 0 ? QStringLiteral(":") : QString()) + raw.mid(i, 2);
    m["fingerprint"] = fp;
    m["validFrom"] = QString::fromStdString(info.validFrom);
    m["validTo"] = QString::fromStdString(info.validTo);
    QStringList names;
    for (const auto& n : info.dnsNames)
        names << QString::fromStdString(n);
    m["dnsNames"] = names;
    m["pem"] = QString::fromStdString(info.pem);
    m["untrustedIssuer"] = info.untrustedIssuer;
    m["hostnameMismatch"] = info.hostnameMismatch;
    m["forGateway"] = info.forGateway;
    m["changed"] = changed;
    m["previousFingerprint"] = QString::fromStdString(info.previousFingerprint).toUpper();
    return m;
}

} // namespace

SessionViewModel::SessionViewModel(QObject* parent) : QObject(parent) {
    reconnectTimer_.setSingleShot(true);
    connect(&reconnectTimer_, &QTimer::timeout, this, [this] {
        if (userClosed_)
            return;
        session_.stop(); // libera o contexto anterior
        if (!startSession())
            finishReconnect(false);
    });
}

SessionViewModel::~SessionViewModel() {
    userClosed_ = true;
    {
        const QMutexLocker lock(&promptMutex_);
        abandoned_ = true;
        promptWait_.wakeAll();
    }
    session_.stop();
    if (clipboardSource_)
        clipboardSource_->detach();
    clearPassword();
    auto& log = zenor::core::DiagnosticLog::instance();
    for (auto& secret : protectedSecrets_) {
        log.removeSecret(secret);
        std::fill(secret.begin(), secret.end(), '\0');
    }
}

void SessionViewModel::protectSecret(const QString& secret) {
    if (secret.isEmpty())
        return;
    const std::string bytes = secret.toStdString();
    if (std::find(protectedSecrets_.begin(), protectedSecrets_.end(), bytes) != protectedSecrets_.end())
        return;
    protectedSecrets_.push_back(bytes);
    zenor::core::DiagnosticLog::instance().addSecret(bytes);
}

void SessionViewModel::logEvent(const QString& text) const {
    auto& log = zenor::core::DiagnosticLog::instance();
    if (log.enabled())
        log.write("INFO", "sessao", QStringLiteral("%1: %2").arg(host(), text).toStdString());
}

void SessionViewModel::configure(Setup setup, CredentialVault* vault) {
    profile_ = std::move(setup.profile);
    environment_ = std::move(setup.environment);
    username_ = setup.username;
    domain_ = setup.domain;
    password_ = setup.password;
    protectSecret(password_);
    setup.password.fill(QChar('\0'));
    rememberCredentials_ = setup.rememberCredentials && !profile_.publicMode;
    monitorLayout_ = setup.monitorLayout;
    vault_ = vault;
    smartSizing_ = profile_.smartSizing;
    desktopSize_ = QSize(static_cast<int>(profile_.desktopWidth), static_cast<int>(profile_.desktopHeight));
    unavailable_ = zenor::rdp::FreeRdpSession::unavailableFeatures(profile_);
    clipboardSource_ = std::make_shared<RemoteClipboardSource>(&session_);
    if (setup.sshGateway) {
        sshGateway_ = new SshLink(this);
        sshGateway_->configure(std::move(*setup.sshGateway), vault);
        connect(sshGateway_, &SshLink::opened, this, [this] {
            zenor::ssh::TunnelSpec spec;
            spec.id = 1;
            spec.kind = zenor::ssh::TunnelKind::Dynamic;
            spec.socksUser = environment_.socksUser;
            spec.socksPassword = environment_.socksPassword;
            sshGateway_->post([spec](zenor::ssh::SshConnection& connection) { connection.addTunnel(spec); });
        });
        connect(sshGateway_, &SshLink::tunnelStatus, this, [this](const zenor::ssh::TunnelStatus& status) {
            if (!sshGatewayWaiting_ || userClosed_)
                return;
            if (!status.active) {
                if (!status.error.empty())
                    sshGatewayFailed(
                        tr("Não foi possível abrir o caminho pelo servidor SSH %1.").arg(sshGateway_->host()),
                        {});
                return;
            }
            sshGatewayWaiting_ = false;
            environment_.socksPort = status.boundPort;
            if (!startSession())
                sshGatewayFailed(tr("Não foi possível conectar a %1").arg(host()), {});
        });
        connect(sshGateway_, &SshLink::closed, this, [this](bool) {
            environment_.socksPort = 0;
            // Com a sessão em andamento, a queda chega por ela, e a
            // reconexão reabre este caminho antes.
            if (sshGatewayWaiting_ && !userClosed_)
                sshGatewayFailed(tr("Servidor SSH: %1").arg(sshGateway_->errorTitle()),
                                 sshGateway_->errorAdvice());
        });
        connect(this, &SessionViewModel::sessionEnded, sshGateway_, &SshLink::close);
    }

    zenor::core::ReconnectPolicy::Config rc;
    rc.initialDelay = std::chrono::milliseconds(1000);
    rc.maxDelay = std::chrono::milliseconds(5000);
    rc.multiplier = 1.5;
    rc.maxAttempts = profile_.autoReconnectMaxRetries == 0 ? 20 : profile_.autoReconnectMaxRetries;
    rc.jitterRatio = 0.1;
    reconnectPolicy_ = zenor::core::ReconnectPolicy(rc);

    // Pasta de transferência própria deste computador; só é compartilhada
    // depois do consentimento no primeiro arrastar (PRD CLP-06).
    if (profile_.fileDropEnabled) {
        const QString base =
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/transfer/");
        stagingDir_ =
            base + QString::fromStdString(zenor::transfer::sanitizeRemoteName(profile_.targetKey()));
        transfers_ = new TransferManager(stagingDir_, this);
    }
}

QString SessionViewModel::host() const {
    return QString::fromStdString(profile_.host);
}

QString SessionViewModel::title() const {
    const QString name = QString::fromStdString(profile_.name);
    return name.isEmpty() ? host() : name;
}

int SessionViewModel::reconnectMaxAttempts() const {
    return static_cast<int>(reconnectPolicy_.config().maxAttempts);
}

QRegion SessionViewModel::takeDirtyRegion() {
    const QMutexLocker lock(&imageMutex_);
    QRegion out = dirty_;
    dirty_ = QRegion();
    return out;
}

void SessionViewModel::setSmartSizing(bool enabled) {
    if (smartSizing_ == enabled)
        return;
    smartSizing_ = enabled;
    emit smartSizingChanged();
}

// O proxy SOCKS5 fica só em 127.0.0.1 e exige usuário e senha sorteados:
// outro programa deste computador não consegue usá-lo.
void SessionViewModel::openSshGateway() {
    const auto random = [] {
        QByteArray bytes(24, Qt::Uninitialized);
        QRandomGenerator::system()->generate(bytes.begin(), bytes.end());
        return bytes.toHex().toStdString();
    };
    environment_.socksUser = "zenor";
    environment_.socksPassword = random();
    protectSecret(QString::fromStdString(environment_.socksPassword));
    sshGatewayWaiting_ = true;
    state_ = reconnecting_ ? Reconnecting : Connecting;
    emit stateChanged();
    sshGateway_->open();
}

void SessionViewModel::sshGatewayFailed(const QString& message, const QString& advice) {
    sshGatewayWaiting_ = false;
    using zenor::ssh::SshFailure;
    const auto f = sshGateway_->failure();
    const bool passing = f == SshFailure::NetworkLost || f == SshFailure::ServerClosed ||
                         f == SshFailure::Timeout || f == SshFailure::Unreachable ||
                         f == SshFailure::PortClosed || f == SshFailure::Dns;
    if (reconnecting_ && passing && reconnectPolicy_.shouldRetry(reconnectAttempts_)) {
        reconnectReason_ = message;
        emit stateChanged();
        scheduleReconnect();
        return;
    }
    reconnecting_ = false;
    reconnectAttempts_ = 0;
    reconnectReason_.clear();
    state_ = Disconnected;
    const bool canceled = f == SshFailure::Canceled;
    setError(message, FailureCategory::GatewayError, zenor::ssh::sshFailureId(f));
    errorAdvice_ = advice;
    emit sessionEnded(!canceled);
    clearPassword();
    emit stateChanged();
}

bool SessionViewModel::startSession() {
    if (sshGateway_ != nullptr && environment_.socksPort == 0) {
        openSshGateway();
        return true;
    }
    lastLayoutRequest_ = {}; // nova conexão: o servidor não conhece o pedido
    const auto attempt = zenor::core::DiagnosticLog::instance().beginAttempt();
    logEvent(reconnecting_ ? QStringLiteral("tentativa %1 (reconexão %2 de %3), porta %4")
                                 .arg(attempt)
                                 .arg(reconnectAttempts_)
                                 .arg(reconnectMaxAttempts())
                                 .arg(profile_.port)
                           : QStringLiteral("tentativa %1, porta %2").arg(attempt).arg(profile_.port));
    session_.setCredentials(username_.toStdString(), domain_.toStdString(), password_.toStdString());
    session_.setEnvironment(environment_);

    zenor::rdp::SessionCallbacks callbacks;

    callbacks.onFrame = [this](const zenor::rdp::FrameView& frame) {
        {
            const QMutexLocker lock(&imageMutex_);
            const auto w = static_cast<int>(frame.width);
            const auto h = static_cast<int>(frame.height);
            if (image_.width() != w || image_.height() != h) {
                image_ = QImage(w, h, QImage::Format_RGB32);
                image_.fill(Qt::black);
                dirty_ = QRegion(image_.rect());
            }
            for (const auto& r : frame.dirty) {
                const QRect rect = QRect(r.x, r.y, r.width, r.height).intersected(image_.rect());
                if (rect.isEmpty())
                    continue;
                for (int row = rect.top(); row <= rect.bottom(); ++row) {
                    const auto* src = frame.data + static_cast<std::size_t>(row) * frame.stride +
                                      static_cast<std::size_t>(rect.x()) * 4;
                    auto* dst = image_.scanLine(row) + static_cast<std::size_t>(rect.x()) * 4;
                    std::memcpy(dst, src, static_cast<std::size_t>(rect.width()) * 4);
                }
                dirty_ += rect;
            }
        }
        // Um único aviso pendente por vez: a GUI pinta tudo o que acumulou.
        if (!framePending_.exchange(true)) {
            QMetaObject::invokeMethod(
                this,
                [this] {
                    framePending_ = false;
                    if (!hasFrame_) {
                        hasFrame_ = true;
                        emit desktopResized();
                    }
                    emit frameUpdated();
                },
                Qt::QueuedConnection);
        }
    };

    callbacks.onStateChanged = [this](SessionState s, FailureCategory c, const std::string& detail) {
        QMetaObject::invokeMethod(
            this, [this, s, c, detail] { handleState(s, c, detail); }, Qt::QueuedConnection);
    };

    callbacks.onDesktopResized = [this](std::uint32_t w, std::uint32_t h) {
        QMetaObject::invokeMethod(
            this,
            [this, w, h] {
                desktopSize_ = QSize(static_cast<int>(w), static_cast<int>(h));
                lastLayoutRequest_ = {};
                emit desktopResized();
            },
            Qt::QueuedConnection);
    };

    callbacks.onVerifyCertificate = [this](const zenor::security::CertificateInfo& info,
                                           zenor::security::CertificateVerdict verdict) {
        using zenor::security::CertificateDecision;
        const std::string key = info.host + ":" + std::to_string(info.port) + "#" + info.fingerprintSha256;
        // Reconexão: o certificado aceito nesta sessão não pergunta de novo.
        if (acceptedThisSession_.count(key) != 0)
            return CertificateDecision::AcceptOnce;
        const auto pinned = certPolicy_.evaluate(info);
        if (pinned == zenor::security::CertificateVerdict::Trusted)
            return CertificateDecision::AcceptOnce;
        const bool changed = verdict == zenor::security::CertificateVerdict::Mismatch ||
                             pinned == zenor::security::CertificateVerdict::Mismatch;

        // Nível de autenticação do servidor (semântica do MSTSC, PRD SEG-07):
        // 0 conecta sem avisar, 1 não conecta, 2 e 3 perguntam. Troca de
        // certificado já confiado sempre alerta (0) ou recusa (1).
        const auto level = profile_.authenticationLevel;
        if (level == 1)
            return CertificateDecision::Reject;
        if (!changed && level == 0) {
            acceptedThisSession_.insert(key);
            return CertificateDecision::AcceptOnce;
        }

        QMutexLocker lock(&promptMutex_);
        if (abandoned_)
            return CertificateDecision::Reject;
        promptResolved_ = false;
        requestPrompt(
            [this, certificate = certificateToMap(info, changed)] { emit certificatePrompt(certificate); });
        while (!promptResolved_ && !abandoned_)
            promptWait_.wait(&promptMutex_);
        if (abandoned_)
            return CertificateDecision::Reject;

        const auto decision = static_cast<CertificateDecision>(certDecision_);
        if (decision != CertificateDecision::Reject)
            acceptedThisSession_.insert(key);
        certPolicy_.apply(info, decision);
        return decision;
    };

    callbacks.onAuthenticate = [this](zenor::rdp::AuthRequest& request) {
        QMutexLocker lock(&promptMutex_);
        if (abandoned_)
            return false;
        promptResolved_ = false;
        requestPrompt(
            [this,
             user = QString::fromStdString(zenor::core::displayUserName(request.username, request.domain)),
             gateway = request.purpose == zenor::rdp::AuthPurpose::Gateway,
             pin = request.purpose == zenor::rdp::AuthPurpose::SmartcardPin] {
                emit credentialsPrompt(user, gateway, pin);
            });
        while (!promptResolved_ && !abandoned_)
            promptWait_.wait(&promptMutex_);
        if (abandoned_ || !credAccepted_)
            return false;
        const auto id = zenor::core::splitUserName(credUser_.toStdString(), request.domain);
        request.username = id.user;
        request.domain = id.domain;
        request.password = credPassword_.toStdString();
        if (request.purpose == zenor::rdp::AuthPurpose::Computer) {
            // Guardadas para a reconexão e, com "Lembrar-me", para o cofre
            // depois do logon (aplicadas na thread da GUI).
            const QString user = credUser_;
            const QString pass = credPassword_;
            const bool remember = credRemember_;
            QMetaObject::invokeMethod(
                this,
                [this, user, pass, remember] {
                    const auto parts = zenor::core::splitUserName(user.toStdString(), domain_.toStdString());
                    username_ = QString::fromStdString(parts.user);
                    domain_ = QString::fromStdString(parts.domain);
                    password_ = pass;
                    rememberCredentials_ = rememberCredentials_ || (remember && !profile_.publicMode);
                },
                Qt::QueuedConnection);
        }
        credPassword_.fill(QChar('\0'));
        credPassword_.clear();
        return true;
    };

    callbacks.onRemoteClipboardFormats = [this](const zenor::clipboard::RemoteClipboardFormats& formats) {
        QMetaObject::invokeMethod(
            this,
            [this, formats] {
                if (!clipboardFromRemote_ || formats.empty())
                    return;
                if (QClipboard* clipboard = QGuiApplication::clipboard())
                    clipboard->setMimeData(new RemoteMimeData(clipboardSource_, formats));
            },
            Qt::QueuedConnection);
    };

    callbacks.onPointer = [this](zenor::rdp::PointerKind kind, const zenor::rdp::PointerShape* shape) {
        if (kind == zenor::rdp::PointerKind::Shape && shape != nullptr) {
            QImage image(shape->bgra.data(), static_cast<int>(shape->width), static_cast<int>(shape->height),
                         static_cast<int>(shape->width) * 4, QImage::Format_ARGB32);
            const QImage copy = image.copy(); // o buffer de origem some após o retorno
            const QPoint hotspot(static_cast<int>(shape->hotspotX), static_cast<int>(shape->hotspotY));
            QMetaObject::invokeMethod(
                this, [this, copy, hotspot] { emit pointerShapeChanged(copy, hotspot); },
                Qt::QueuedConnection);
        } else if (kind == zenor::rdp::PointerKind::Hidden) {
            QMetaObject::invokeMethod(this, [this] { emit pointerHidden(); }, Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(this, [this] { emit pointerDefault(); }, Qt::QueuedConnection);
        }
    };

    callbacks.onNetworkStats = [this](const zenor::rdp::NetworkStats& stats) {
        QMetaObject::invokeMethod(this, [this, stats] { updateNetwork(stats); }, Qt::QueuedConnection);
    };

    callbacks.onChannelStatus = [this](const zenor::rdp::ChannelStatus& status) {
        QMetaObject::invokeMethod(
            this,
            [this, status] {
                channels_ = status;
                emit resourcesChanged();
            },
            Qt::QueuedConnection);
    };

    callbacks.onDriveRegistered = [this](const std::string& name, bool ok) {
        QMetaObject::invokeMethod(
            this,
            [this, name, ok] {
                if (name != "Zenor")
                    return;
                transferDriveReady_ = ok;
                emit transferDriveChanged();
                if (!ok)
                    emit transferDriveFailed(
                        tr("O computador remoto não aceitou a pasta de transferência. O redirecionamento de "
                           "unidades pode estar bloqueado por política."));
            },
            Qt::QueuedConnection);
    };

    hookClipboard();
    if (!session_.start(profile_, std::move(callbacks)))
        return false;
    // O que a sessão decidiu além do perfil: contornos de defeitos do
    // FreeRDP aparecem em "Recursos desta sessão" (CMP-02).
    applied_ = session_.appliedSettings();
    for (const auto& id : applied_.workarounds)
        logEvent(QStringLiteral("contorno aplicado: %1").arg(QString::fromStdString(id)));
    emit resourcesChanged();
    return true;
}

void SessionViewModel::hookClipboard() {
    if (!profile_.redirectClipboard || clipboardHooked_)
        return;
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (clipboard == nullptr)
        return;
    clipboardHooked_ = true;
    connect(clipboard, &QClipboard::dataChanged, this, [this, clipboard] {
        // Conteúdo que nós mesmos pusemos (vindo do remoto): não devolver.
        if (clipboard->ownsClipboard() &&
            qobject_cast<const RemoteMimeData*>(clipboard->mimeData()) != nullptr)
            return;
        const auto content = contentFromMimeData(clipboard->mimeData());
        if (!content.empty())
            session_.setLocalClipboard(content);
    });
    // O que já estava copiado antes de conectar também vale.
    const auto initial = contentFromMimeData(clipboard->mimeData());
    if (!initial.empty())
        session_.setLocalClipboard(initial);
}

void SessionViewModel::handleState(SessionState s, FailureCategory c, const std::string& detail) {
    switch (s) {
    case SessionState::Idle:
        state_ = Idle;
        break;
    case SessionState::Connecting:
        state_ = reconnecting_ ? Reconnecting : Connecting;
        break;
    case SessionState::Negotiating:
        state_ = reconnecting_ ? Reconnecting : Negotiating;
        break;
    case SessionState::Connected:
        state_ = Connected;
        break;
    case SessionState::Reconnecting:
        state_ = Reconnecting;
        break;
    case SessionState::Disconnected:
        state_ = Disconnected;
        break;
    }

    if (s != SessionState::Disconnected)
        logEvent(QStringLiteral("estado %1").arg(static_cast<int>(s)));

    if (s == SessionState::Connected) {
        // Só com o primeiro quadro (ROB-01): a sessão funciona.
        everConnected_ = true;
        earlyDrops_ = 0;
        if (reconnecting_)
            finishReconnect(true);
        reconnectReason_.clear();
        errorMessage_.clear();
        errorAdvice_.clear();
        errorDetail_.clear();
        // "Lembrar-me": só depois de o logon dar certo (PRD SEG-02).
        if (rememberCredentials_ && vault_ != nullptr && vault_->available() && !password_.isEmpty()) {
            const std::string user =
                zenor::core::displayUserName(username_.toStdString(), domain_.toStdString());
            vault_->store(profile_.targetKey(), user, password_.toStdString(),
                          [self = QPointer<SessionViewModel>(this)](bool ok) {
                              if (!ok && self)
                                  self->logEvent(QStringLiteral("o cofre de senhas não gravou a senha"));
                          });
            rememberCredentials_ = false;
        }
    }

    if (s == SessionState::Disconnected) {
        if (userClosed_) {
            emit sessionEnded(false);
            clearPassword();
            emit stateChanged();
            return;
        }

        const QString endedAs = QString::fromLatin1(zenor::core::failureCategoryId(c));
        logEvent(QStringLiteral("encerrada: %1 (%2)").arg(endedAs, QString::fromStdString(detail)));

        // Reconexão automática: só para uma sessão que já funcionou (ROB-02),
        // por queda no meio dela ou nova falha durante as tentativas, sem
        // repetir senha recusada. Duas quedas seguidas antes do primeiro
        // quadro encerram as tentativas (ROB-05).
        if (reconnecting_ && c == FailureCategory::DroppedAfterLogon)
            ++earlyDrops_;
        else if (reconnecting_)
            earlyDrops_ = 0;
        const bool retryable =
            zenor::core::isTransient(c) || (reconnecting_ && zenor::core::isRetryableDuringReconnect(c));
        if ((everConnected_ || reconnecting_) && profile_.autoReconnect && retryable && earlyDrops_ < 2 &&
            zenor::core::retryWithSameCredentialsIsSafe(c) &&
            reconnectPolicy_.shouldRetry(reconnectAttempts_)) {
            reconnecting_ = true;
            lastFailure_ = c == FailureCategory::None ? FailureCategory::NetworkLost : c;
            // Na queda comum, o fato ("a conexão caiu"); nas outras, o que fazer.
            const QString advice =
                lastFailure_ == FailureCategory::NetworkLost ? QString() : adviceFor(lastFailure_);
            reconnectReason_ = advice.isEmpty() ? messageFor(lastFailure_) : advice;
            state_ = Reconnecting;
            emit stateChanged();
            scheduleReconnect();
            return;
        }
        const bool wasReconnecting = reconnecting_;
        if (reconnecting_) {
            reconnecting_ = false;
            reconnectAttempts_ = 0;
            c = c == FailureCategory::None ? FailureCategory::NetworkLost : c;
        }
        earlyDrops_ = 0;
        reconnectReason_.clear();

        const bool normal = zenor::core::isNormalEnd(c);
        endedByServer_ = !normal && c != FailureCategory::NetworkLost && everConnected_;
        if (normal) {
            errorMessage_ = c == FailureCategory::UserLogoff ? tr("Você fez logoff da sessão remota.")
                            : c == FailureCategory::UserDisconnect
                                ? tr("Você se desconectou da sessão remota.")
                                : QString();
            errorAdvice_.clear();
            errorDetail_.clear();
        } else {
            // Esgotadas as tentativas, o erro traz a causa da última falha
            // (ROB-04); quedas logo depois do logon têm mensagem própria.
            const QString message = wasReconnecting && c != FailureCategory::DroppedAfterLogon
                                        ? tr("Não foi possível reconectar a %1").arg(host())
                                        : messageFor(c);
            setError(message, c, detail);
        }
        if (c == FailureCategory::CredentialsRejected && !everConnected_) {
            // Como o MSTSC: "As credenciais não funcionaram" e novo pedido.
            emit stateChanged();
            showPrompt([this, user = QString::fromStdString(zenor::core::displayUserName(
                                  username_.toStdString(), domain_.toStdString()))] {
                emit credentialsRejected(user);
            });
            return;
        }
        emit sessionEnded(!normal);
        clearPassword();
    }
    emit stateChanged();
}

void SessionViewModel::scheduleReconnect() {
    ++reconnectAttempts_;
    const double jitter = QRandomGenerator::global()->generateDouble();
    const auto delay = reconnectPolicy_.delayFor(reconnectAttempts_, jitter);
    reconnectTimer_.start(static_cast<int>(delay.count()));
}

void SessionViewModel::finishReconnect(bool success) {
    reconnecting_ = false;
    reconnectAttempts_ = 0;
    earlyDrops_ = 0;
    reconnectReason_.clear();
    if (!success) {
        state_ = Disconnected;
        const auto cause =
            lastFailure_ == FailureCategory::None ? FailureCategory::NetworkLost : lastFailure_;
        setError(tr("Não foi possível reconectar a %1").arg(host()), cause, "");
        emit sessionEnded(true);
        emit stateChanged();
    }
}

void SessionViewModel::setError(const QString& message, FailureCategory c, const std::string& detail) {
    errorMessage_ = message;
    errorAdvice_ = adviceFor(c);
    errorCategoryId_ = QString::fromLatin1(zenor::core::failureCategoryId(c));
    errorCode_ = QString::fromStdString(detail);
    errorDetail_ =
        errorCode_.isEmpty() ? errorCategoryId_ : QStringLiteral("%1 (%2)").arg(errorCategoryId_, errorCode_);
    errorTime_ = QDateTime::currentDateTime();
    const QString summary = QStringLiteral("%1 — %2 — %3").arg(host(), errorMessage_, errorDetail_);
    zenor::core::DiagnosticLog::instance().setLastError(summary.toStdString());
    logEvent(QStringLiteral("erro mostrado: %1 (%2)").arg(errorMessage_, errorDetail_));
}

QString SessionViewModel::errorDetails() const {
    QStringList lines;
    lines << tr("Zenor Remote Desktop: detalhes do erro");
    lines << tr("Computador: %1:%2").arg(host()).arg(profile_.port);
    lines
        << tr("Hora: %1")
               .arg((errorTime_.isValid() ? errorTime_ : QDateTime::currentDateTime()).toString(Qt::ISODate));
    lines << tr("Erro: %1").arg(errorMessage_);
    if (!errorAdvice_.isEmpty())
        lines << tr("O que fazer: %1").arg(errorAdvice_);
    if (!errorCategoryId_.isEmpty())
        lines << tr("Categoria: %1").arg(errorCategoryId_);
    if (!errorCode_.isEmpty())
        lines << tr("Código: %1").arg(errorCode_);
    for (const auto& id : applied_.workarounds)
        lines << tr("Contorno aplicado: %1").arg(QString::fromStdString(id));
    lines << QString();
    lines << desktop::versionSummary();
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void SessionViewModel::copyErrorDetails() const {
    if (QClipboard* clipboard = QGuiApplication::clipboard())
        clipboard->setText(errorDetails());
}

void SessionViewModel::cancelReconnect() {
    stopSession();
}

void SessionViewModel::clearPassword() {
    password_.fill(QChar('\0'));
    password_.clear();
}

void SessionViewModel::requestPrompt(std::function<void()> show) {
    // Nunca um sinal emitido direto daqui: emitido antes de a janela da
    // sessão se ligar a este objeto, ele não chega a ninguém, e a sessão
    // fica esperando uma resposta que não vem.
    QMetaObject::invokeMethod(
        this,
        [this, show = std::move(show)]() mutable {
            {
                const QMutexLocker lock(&promptMutex_);
                if (abandoned_)
                    return; // a janela fechou antes; a sessão já foi liberada da espera
            }
            showPrompt(std::move(show));
        },
        Qt::QueuedConnection);
}

void SessionViewModel::showPrompt(std::function<void()> show) {
    if (windowReady_)
        show();
    else
        pendingPrompt_ = std::move(show);
}

void SessionViewModel::windowReady() {
    windowReady_ = true;
    if (const auto show = std::exchange(pendingPrompt_, nullptr))
        show();
}

void SessionViewModel::stopSession() {
    userClosed_ = true;
    reconnectTimer_.stop();
    pendingPrompt_ = nullptr;
    {
        const QMutexLocker lock(&promptMutex_);
        abandoned_ = true;
        promptWait_.wakeAll();
    }
    session_.stop();
    if (sshGateway_ != nullptr)
        sshGateway_->close();
    if (clipboardSource_)
        clipboardSource_->detach();
    clearPassword();
}

zenor::input::TranslationResult SessionViewModel::processKey(const zenor::input::PhysicalKey& key) {
    auto result = keyboard_.process(key);
    for (const auto& ev : result.events) {
        if (ev.kind == zenor::input::RemoteKeyEvent::Kind::Pause)
            session_.sendPause();
        else
            session_.sendKey(ev.code.code, ev.code.extended, ev.down);
    }
    return result;
}

void SessionViewModel::releaseKeyboard() {
    for (const auto& ev : keyboard_.releaseAll())
        session_.sendKey(ev.code.code, ev.code.extended, ev.down);
    session_.releaseAllKeys(); // rede de segurança do adaptador
}

void SessionViewModel::sendCtrlAltDel() {
    // Scancodes: Ctrl 0x1D, Alt 0x38, Del estendido 0x53.
    session_.sendKey(0x1D, false, true);
    session_.sendKey(0x38, false, true);
    session_.sendKey(0x53, true, true);
    session_.sendKey(0x53, true, false);
    session_.sendKey(0x38, false, false);
    session_.sendKey(0x1D, false, false);
}

void SessionViewModel::resolveCertificate(int decision) {
    const QMutexLocker lock(&promptMutex_);
    certDecision_ = decision;
    promptResolved_ = true;
    promptWait_.wakeAll();
}

void SessionViewModel::resolveCredentials(bool accepted, const QString& username, const QString& password,
                                          bool remember) {
    const QMutexLocker lock(&promptMutex_);
    credAccepted_ = accepted;
    credUser_ = username;
    credPassword_ = password;
    protectSecret(password);
    credRemember_ = remember;
    promptResolved_ = true;
    promptWait_.wakeAll();
}

void SessionViewModel::retryWithCredentials(const QString& username, const QString& password, bool remember) {
    const auto id = zenor::core::splitUserName(username.toStdString(), profile_.domain);
    username_ = QString::fromStdString(id.user);
    domain_ = QString::fromStdString(id.domain);
    password_ = password;
    protectSecret(password_);
    rememberCredentials_ = remember && !profile_.publicMode;
    errorMessage_.clear();
    errorAdvice_.clear();
    errorDetail_.clear();
    session_.stop();
    state_ = Connecting;
    emit stateChanged();
    if (!startSession()) {
        state_ = Disconnected;
        errorMessage_ = tr("Não foi possível conectar a %1").arg(host());
        emit sessionEnded(true);
        emit stateChanged();
    }
}

void SessionViewModel::setClipboardFromRemoteEnabled(bool enabled) {
    clipboardFromRemote_ = enabled;
}

void SessionViewModel::requestResize(int width, int height, double devicePixelRatio) {
    if (!profile_.dynamicResolution || smartSizing_ || multiMonitor() || width <= 0 || height <= 0)
        return;
    const auto size = zenor::display::clampDisplayControlSize(std::llround(width * devicePixelRatio),
                                                              std::llround(height * devicePixelRatio));
    const QSize wanted(static_cast<int>(size.width), static_cast<int>(size.height));
    if (wanted == desktopSize_ || wanted == lastLayoutRequest_)
        return;
    lastLayoutRequest_ = wanted;
    logEvent(QStringLiteral("resolução pedida: %1x%2").arg(wanted.width()).arg(wanted.height()));
    zenor::rdp::SessionMonitor monitor;
    monitor.geometry = {0, 0, static_cast<std::int32_t>(size.width), static_cast<std::int32_t>(size.height)};
    monitor.primary = true;
    monitor.desktopScale = zenor::display::desktopScaleFactorFor(devicePixelRatio);
    monitor.deviceScale = zenor::display::deviceScaleFactorFor(monitor.desktopScale);
    session_.requestMonitorLayout({monitor});
}

void SessionViewModel::enableTransferDrive() {
    if (transferDriveReady_ || stagingDir_.isEmpty())
        return;
    QDir().mkpath(stagingDir_);
    session_.registerDrive({"Zenor", stagingDir_.toStdString()});
}

void SessionViewModel::openTransferDirectory() {
    if (!stagingDir_.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(stagingDir_));
}

void SessionViewModel::clearTransferDirectory() {
    if (stagingDir_.isEmpty())
        return;
    QDir dir(stagingDir_);
    for (const auto& entry : dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden)) {
        if (entry.isDir() && !entry.isSymLink())
            QDir(entry.absoluteFilePath()).removeRecursively();
        else
            QFile::remove(entry.absoluteFilePath());
    }
    emit stateChanged();
}

int SessionViewModel::stagingFileCount() const {
    if (stagingDir_.isEmpty())
        return 0;
    return static_cast<int>(QDir(stagingDir_).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).size());
}

void SessionViewModel::updateNetwork(const zenor::rdp::NetworkStats& stats) {
    const auto rtt = stats.averageRttMs;
    const auto bw = stats.bandwidthKbps;
    int quality = -1;
    if (rtt > 0 || bw > 0) {
        // Faixas como as da barra de conexão do MSTSC (4 barras).
        const bool bwKnown = bw > 0;
        if (rtt <= 40 && (!bwKnown || bw >= 10000))
            quality = 4;
        else if (rtt <= 100 && (!bwKnown || bw >= 2000))
            quality = 3;
        else if (rtt <= 250 && (!bwKnown || bw >= 256))
            quality = 2;
        else
            quality = 1;
    }
    networkQuality_ = quality;
    static const char* const kNames[] = {"", QT_TR_NOOP("Ruim"), QT_TR_NOOP("Razoável"), QT_TR_NOOP("Boa"),
                                         QT_TR_NOOP("Excelente")};
    if (quality < 0) {
        networkDescription_ = tr("Qualidade da conexão: ainda não medida");
    } else {
        networkDescription_ = tr("Qualidade da conexão: %1").arg(tr(kNames[quality]));
        if (rtt > 0)
            networkDescription_ += tr(" · latência %1 ms").arg(rtt);
        if (bw > 0)
            networkDescription_ += tr(" · %1 Mbps").arg(QString::number(bw / 1000.0, 'f', 1));
    }
    emit networkChanged();
}

QVariantList SessionViewModel::resources() const {
    QVariantList out;
    const auto add = [&](const QString& name, const QString& status) {
        QVariantMap m;
        m["name"] = name;
        m["status"] = status; // active | pending | requested | unavailable
        out << m;
    };
    const auto& p = profile_;
    if (p.redirectClipboard)
        add(tr("Área de transferência"),
            channels_.clipboard ? QStringLiteral("active") : QStringLiteral("pending"));
    if (p.audioMode == zenor::core::AudioMode::PlayLocal)
        add(tr("Áudio remoto"),
            channels_.audioPlayback ? QStringLiteral("active") : QStringLiteral("pending"));
    if (p.audioCapture)
        add(tr("Microfone"), channels_.audioCapture ? QStringLiteral("active") : QStringLiteral("pending"));
    const bool devices = !environment_.drives.empty() || environment_.driveHotplug || p.redirectPrinters ||
                         p.redirectSmartcards || (p.redirectComPorts && !unavailable_.serialPorts);
    if (devices)
        add(tr("Unidades, impressoras, cartões e portas"),
            channels_.deviceRedirection ? QStringLiteral("requested") : QStringLiteral("pending"));
    if (p.dynamicResolution)
        add(tr("Resolução dinâmica"),
            channels_.displayControl ? QStringLiteral("active") : QStringLiteral("pending"));
    add(tr("Gráficos acelerados (RDPGFX)"),
        channels_.graphicsPipeline ? QStringLiteral("active") : QStringLiteral("pending"));
    if (unavailable_.webAuthn)
        add(tr("WebAuthn (chaves de segurança)"), QStringLiteral("unavailable"));
    if (unavailable_.cameras)
        add(tr("Câmeras"), QStringLiteral("unavailable"));
    if (unavailable_.usb)
        add(tr("Dispositivos USB"), QStringLiteral("unavailable"));
    if (unavailable_.serialPorts)
        add(tr("Portas seriais"), QStringLiteral("unavailable"));
    // Desligados para contornar um defeito do FreeRDP instalado (CMP-02).
    const auto version = zenor::rdp::FreeRdpSession::libraryVersion();
    for (const auto& id : applied_.workarounds) {
        for (const auto& w : zenor::core::freeRdpWorkarounds()) {
            if (w.id != id)
                continue;
            QVariantMap m;
            m["name"] = desktop::compatFeatureName(w.feature);
            m["status"] = QStringLiteral("workaround");
            m["reason"] =
                tr("desligado pela versão %1 do FreeRDP").arg(QString::fromStdString(version.toString()));
            m["detail"] = desktop::compatReason(w);
            out << m;
        }
    }
    return out;
}

// Textos do guia de linguagem (docs/guia-de-linguagem.md; PRD do redesenho,
// ERR-02): o título diz o que aconteceu, em uma linha; o conselho diz o que
// fazer, em até duas frases, sem códigos nem siglas sem explicação. O código
// técnico fica em errorDetail ("Detalhes" na tela de erro).
QString SessionViewModel::messageFor(FailureCategory c) const {
    switch (c) {
    case FailureCategory::NetworkLost:
        return tr("A conexão com %1 caiu.").arg(host());
    case FailureCategory::AdminDisconnect:
    case FailureCategory::AdminLogoff:
    case FailureCategory::IdleTimeout:
    case FailureCategory::LogonTimeout:
    case FailureCategory::ReplacedByOtherConnection:
    case FailureCategory::ServerOutOfMemory:
    case FailureCategory::ServerDisconnected:
        return tr("A sessão remota foi desconectada.");
    case FailureCategory::CredentialsRejected:
        return tr("Usuário ou senha incorretos.");
    case FailureCategory::CertificateRejected:
        return tr("A conexão com %1 foi cancelada: a identidade do computador não foi confirmada.")
            .arg(host());
    case FailureCategory::DroppedAfterLogon:
        return tr("O computador remoto encerrou a conexão logo depois do logon.");
    default:
        return tr("Não foi possível conectar a %1").arg(host());
    }
}

QString SessionViewModel::adviceFor(FailureCategory c) const {
    switch (c) {
    case FailureCategory::DnsResolution:
        return tr("O nome do computador não foi encontrado. Confira se está escrito certo ou peça ao suporte "
                  "o endereço completo.");
    case FailureCategory::HostUnreachable:
        return tr("O computador não respondeu. Confira se ele está ligado e se você está na rede certa "
                  "(ou na VPN).");
    case FailureCategory::PortClosed:
        return tr("O computador está na rede, mas não aceitou a conexão. Confira a porta e se a Área de "
                  "Trabalho Remota está ativada no Windows.");
    case FailureCategory::Timeout:
        return tr("O computador demorou demais para responder. Confira a VPN, o firewall e a sua conexão com "
                  "a internet.");
    case FailureCategory::TlsHandshake:
        return tr("Não foi possível abrir uma conexão segura com o computador. Peça ao suporte para conferir "
                  "a segurança da Área de Trabalho Remota no Windows.");
    case FailureCategory::CertificateRejected:
        return tr("Antes de tentar de novo, confirme com o responsável pelo computador se a identidade dele "
                  "mudou.");
    case FailureCategory::NlaFailed:
        return tr("O Windows recusou a verificação do usuário feita antes do logon. Confira o usuário e o "
                  "domínio; se continuar, peça ao suporte para conferir a conta.");
    case FailureCategory::CredentialsRejected:
        return tr("Confira o usuário (por exemplo, EMPRESA\\maria) e a senha, e tente de novo.");
    case FailureCategory::AccessDenied:
        return tr("Sua conta entrou, mas não tem permissão de acesso remoto neste computador. Peça ao "
                  "suporte para liberar.");
    case FailureCategory::AccountRestriction:
        return tr("Sua conta está bloqueada, expirada ou fora do horário permitido. Fale com o suporte.");
    case FailureCategory::GatewayError:
        return tr("O servidor intermediário (gateway) recusou a conexão. Confira o endereço dele em "
                  "Segurança e rede e a sua senha.");
    case FailureCategory::ServerDisconnected:
        return tr("O computador remoto encerrou a conexão. Tente de novo; se continuar, fale com o suporte.");
    case FailureCategory::NetworkLost:
        return tr("A rede caiu. Confira a sua conexão e tente de novo.");
    case FailureCategory::DroppedAfterLogon:
        return tr("Tente de novo com \"Guardar imagens da tela\" desmarcado (Editar conexão > Desempenho; no "
                  "Windows, \"Cache de bitmaps persistente\"). Se continuar, grave o log de diagnóstico "
                  "(Preferências) e envie o relatório ao suporte.");
    case FailureCategory::ProtocolError:
        return tr("A comunicação com o computador remoto falhou. Tente de novo; se continuar, grave o log de "
                  "diagnóstico (Preferências) e envie o relatório ao suporte.");
    case FailureCategory::AdminDisconnect:
        return tr("O administrador desconectou a sua sessão remota.");
    case FailureCategory::AdminLogoff:
        return tr("O administrador encerrou (fez logoff de) a sua sessão remota.");
    case FailureCategory::IdleTimeout:
        return tr("A sessão ficou parada além do tempo permitido. Conecte de novo para continuar.");
    case FailureCategory::LogonTimeout:
        return tr("O logon demorou além do tempo permitido. Conecte de novo.");
    case FailureCategory::ReplacedByOtherConnection:
        return tr("Outra pessoa entrou no computador remoto, ou você entrou nele a partir de outro "
                  "computador.");
    case FailureCategory::ServerOutOfMemory:
        return tr("O computador remoto ficou sem memória e encerrou a sessão.");
    case FailureCategory::ServerDenied:
        return tr("O computador remoto recusou a conexão. Fale com o suporte.");
    case FailureCategory::FreshCredentialsRequired:
        return tr("O computador remoto pede que a senha seja digitada de novo. Conecte outra vez e digite a "
                  "senha.");
    case FailureCategory::LicenseError:
        return tr("O servidor está sem licença de acesso remoto disponível. Fale com o suporte.");
    case FailureCategory::LegacySecurityRequired:
        return tr("Este computador só aceita um tipo antigo de conexão, sem criptografia moderna. Se confiar "
                  "na rede, ligue \"Permitir a segurança antiga\" em Editar conexão > Segurança e rede.");
    case FailureCategory::HybridRequired:
        return tr("Este computador exige a senha antes de abrir a sessão. Ligue \"Pedir a senha antes de "
                  "abrir a sessão (NLA)\" em Editar conexão > Segurança e rede.");
    default:
        return {};
    }
}
