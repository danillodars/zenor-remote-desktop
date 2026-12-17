#pragma once

#include "RemoteClipboardMime.h"
#include "SshLink.h"
#include "TransferManager.h"
#include "core/ConnectionProfile.h"
#include "core/ReconnectPolicy.h"
#include "input/KeyboardTranslator.h"
#include "rdp/FreeRdpSession.h"
#include "security/CertificatePolicy.h"

#include <QDateTime>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWaitCondition>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Estado observável de uma sessão RDP para o QML. Faz a ponte entre os
// callbacks da thread de sessão e a thread da interface:
//  - quadros são copiados para uma QImage protegida por mutex, com as
//    regiões sujas acumuladas até a próxima pintura;
//  - prompts bloqueantes (certificado/credenciais) usam QWaitCondition e são
//    resolvidos pelo QML via resolveCertificate()/resolveCredentials(). O
//    pedido é um sinal emitido na thread da interface, e só depois de a
//    janela da sessão avisar que está montada (windowReady()): o servidor
//    pode responder antes de a janela existir, e um sinal sem ninguém
//    ouvindo deixaria a sessão esperando para sempre.
class CredentialVault;

class SessionViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("criado pelo AppController")

    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString host READ host CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)
    Q_PROPERTY(QString errorAdvice READ errorAdvice NOTIFY stateChanged)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY stateChanged)
    // Categoria da falha ("credentials-rejected", "port-closed"...), para a
    // interface levar à opção relacionada (PRD do redesenho, ERR-03).
    Q_PROPERTY(QString errorCategory READ errorCategory NOTIFY stateChanged)
    Q_PROPERTY(bool endedByServer READ endedByServer NOTIFY stateChanged)
    Q_PROPERTY(int reconnectAttempt READ reconnectAttempt NOTIFY stateChanged)
    Q_PROPERTY(int reconnectMaxAttempts READ reconnectMaxAttempts CONSTANT)
    // Causa da última falha durante a reconexão (PRD de robustez, ROB-04).
    Q_PROPERTY(QString reconnectReason READ reconnectReason NOTIFY stateChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY desktopResized)
    Q_PROPERTY(int desktopWidth READ desktopWidth NOTIFY desktopResized)
    Q_PROPERTY(int desktopHeight READ desktopHeight NOTIFY desktopResized)
    Q_PROPERTY(bool smartSizing READ smartSizing WRITE setSmartSizing NOTIFY smartSizingChanged)
    Q_PROPERTY(bool dynamicResolution READ dynamicResolution CONSTANT)
    Q_PROPERTY(bool displayControlActive READ displayControlActive NOTIFY resourcesChanged)
    Q_PROPERTY(bool fullscreenRequested READ fullscreenRequested CONSTANT)
    Q_PROPERTY(bool displayConnectionBar READ displayConnectionBar CONSTANT)
    Q_PROPERTY(bool pinConnectionBar READ pinConnectionBar CONSTANT)
    Q_PROPERTY(bool multiMonitor READ multiMonitor CONSTANT)
    Q_PROPERTY(bool singleMonInWindowedMode READ singleMonInWindowedMode CONSTANT)
    Q_PROPERTY(QVariantList monitorLayout READ monitorLayout CONSTANT)
    Q_PROPERTY(int keyboardHook READ keyboardHook CONSTANT)
    Q_PROPERTY(int networkQuality READ networkQuality NOTIFY networkChanged)
    Q_PROPERTY(QString networkDescription READ networkDescription NOTIFY networkChanged)
    Q_PROPERTY(QVariantList resources READ resources NOTIFY resourcesChanged)
    Q_PROPERTY(TransferManager* transfers READ transfers CONSTANT)
    // Servidor SSH por onde a conexão passa (PRD SSH, SSH-09), ou nulo.
    Q_PROPERTY(SshLink* sshGateway READ sshGateway CONSTANT)
    Q_PROPERTY(QString transferDirectory READ transferDirectory CONSTANT)
    Q_PROPERTY(bool fileDropEnabled READ fileDropEnabled CONSTANT)
    Q_PROPERTY(bool transferDriveReady READ transferDriveReady NOTIFY transferDriveChanged)
    Q_PROPERTY(int stagingFileCount READ stagingFileCount NOTIFY stateChanged)

  public:
    // Espelha core::SessionState para o QML.
    enum State { Idle, Connecting, Negotiating, Connected, Reconnecting, Disconnected };
    Q_ENUM(State)

    enum CertDecision { Reject = 0, AcceptOnce = 1, AcceptAndPin = 2 };
    Q_ENUM(CertDecision)

    explicit SessionViewModel(QObject* parent = nullptr);
    ~SessionViewModel() override;

    struct Setup {
        zenor::core::ConnectionProfile profile;
        zenor::rdp::SessionEnvironment environment;
        QString username; // usuário separado do domínio
        QString domain;
        QString password;
        bool rememberCredentials = false;         // gravar no cofre só depois do logon
        QVariantList monitorLayout;               // janelas por monitor (multimonitor)
        std::optional<SshLink::Setup> sshGateway; // conectar através de um servidor SSH
    };
    void configure(Setup setup, CredentialVault* vault);
    bool startSession();

    [[nodiscard]] int state() const { return state_; }
    [[nodiscard]] QString host() const;
    [[nodiscard]] QString title() const;
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }
    [[nodiscard]] QString errorAdvice() const { return errorAdvice_; }
    [[nodiscard]] QString errorDetail() const { return errorDetail_; }
    [[nodiscard]] QString errorCategory() const { return errorCategoryId_; }
    [[nodiscard]] bool endedByServer() const { return endedByServer_; }
    [[nodiscard]] int reconnectAttempt() const { return static_cast<int>(reconnectAttempts_); }
    [[nodiscard]] int reconnectMaxAttempts() const;
    [[nodiscard]] QString reconnectReason() const { return reconnectReason_; }
    [[nodiscard]] bool hasFrame() const { return hasFrame_; }
    [[nodiscard]] int desktopWidth() const { return desktopSize_.width(); }
    [[nodiscard]] int desktopHeight() const { return desktopSize_.height(); }
    [[nodiscard]] bool smartSizing() const { return smartSizing_; }
    void setSmartSizing(bool enabled);
    [[nodiscard]] bool dynamicResolution() const { return profile_.dynamicResolution; }
    [[nodiscard]] bool displayControlActive() const { return channels_.displayControl; }
    [[nodiscard]] bool fullscreenRequested() const {
        return profile_.screenMode == zenor::core::ScreenMode::Fullscreen || multiMonitor();
    }
    [[nodiscard]] bool displayConnectionBar() const { return profile_.displayConnectionBar; }
    [[nodiscard]] bool pinConnectionBar() const { return profile_.pinConnectionBar; }
    [[nodiscard]] bool multiMonitor() const { return monitorLayout_.size() > 1; }
    [[nodiscard]] bool singleMonInWindowedMode() const { return profile_.singleMonInWindowedMode; }
    [[nodiscard]] QVariantList monitorLayout() const { return monitorLayout_; }
    [[nodiscard]] int keyboardHook() const { return static_cast<int>(profile_.keyboardHook); }
    [[nodiscard]] int networkQuality() const { return networkQuality_; }
    [[nodiscard]] QString networkDescription() const { return networkDescription_; }
    [[nodiscard]] QVariantList resources() const;
    [[nodiscard]] TransferManager* transfers() { return transfers_; }
    [[nodiscard]] SshLink* sshGateway() const { return sshGateway_; }
    [[nodiscard]] QString transferDirectory() const { return stagingDir_; }
    [[nodiscard]] bool fileDropEnabled() const { return profile_.fileDropEnabled && !stagingDir_.isEmpty(); }
    [[nodiscard]] bool transferDriveReady() const { return transferDriveReady_; }
    [[nodiscard]] int stagingFileCount() const;

    // Acesso da SessionItem ao quadro atual (com trava).
    QMutex& imageMutex() { return imageMutex_; }
    const QImage& image() const { return image_; }
    // Regiões alteradas desde a última chamada (coordenadas do desktop remoto).
    QRegion takeDirtyRegion();

    zenor::rdp::FreeRdpSession& session() { return session_; }
    const zenor::core::ConnectionProfile& profile() const { return profile_; }

    // Teclado compartilhado pelas janelas da sessão (uma por monitor): o
    // estado das teclas é um só, para nada ficar preso ao trocar de janela.
    zenor::input::TranslationResult processKey(const zenor::input::PhysicalKey& key);
    void releaseKeyboard();

    // A janela da sessão está montada e pode mostrar diálogos: um aviso
    // pedido antes disso é entregue agora.
    Q_INVOKABLE void windowReady();
    Q_INVOKABLE void stopSession();
    Q_INVOKABLE void cancelReconnect();
    Q_INVOKABLE void resolveCertificate(int decision);
    Q_INVOKABLE void resolveCredentials(bool accepted, const QString& username, const QString& password,
                                        bool remember);
    // Depois de "As credenciais não funcionaram": tenta de novo com outras.
    Q_INVOKABLE void retryWithCredentials(const QString& username, const QString& password, bool remember);
    Q_INVOKABLE void setClipboardFromRemoteEnabled(bool enabled);
    // Tamanho da área visível (pixels lógicos) e razão de pixels da tela.
    Q_INVOKABLE void requestResize(int width, int height, double devicePixelRatio);
    // Sequência segura remota (Ctrl+Alt+Del) pelo botão da barra.
    Q_INVOKABLE void sendCtrlAltDel();
    // Arrastar e soltar: compartilha a pasta de transferência (depois do
    // consentimento) e copia os arquivos para ela.
    Q_INVOKABLE void enableTransferDrive();
    Q_INVOKABLE void openTransferDirectory();
    Q_INVOKABLE void clearTransferDirectory();
    // "Copiar detalhes" da tela de erro (ROB-06): o texto e a cópia.
    Q_INVOKABLE QString errorDetails() const;
    Q_INVOKABLE void copyErrorDetails() const;

  signals:
    void stateChanged();
    void desktopResized();
    void frameUpdated();
    void smartSizingChanged();
    void certificatePrompt(const QVariantMap& certificate);
    void credentialsPrompt(const QString& username, bool isGateway, bool isPin);
    void credentialsRejected(const QString& username);
    void sessionEnded(bool wasError);
    void pointerShapeChanged(const QImage& shape, const QPoint& hotspot);
    void pointerHidden();
    void pointerDefault();
    void networkChanged();
    void resourcesChanged();
    void transferDriveChanged();
    void transferDriveFailed(const QString& message);

  private:
    void handleState(zenor::core::SessionState state, zenor::core::FailureCategory category,
                     const std::string& detail);
    // Thread da sessão: pede um aviso à interface ("show" emite o sinal).
    void requestPrompt(std::function<void()> show);
    // Thread da interface: mostra já, ou quando a janela estiver pronta.
    void showPrompt(std::function<void()> show);
    void openSshGateway();
    void sshGatewayFailed(const QString& message, const QString& advice);
    void scheduleReconnect();
    void finishReconnect(bool success);
    void clearPassword();
    void hookClipboard();
    void updateNetwork(const zenor::rdp::NetworkStats& stats);
    [[nodiscard]] QString messageFor(zenor::core::FailureCategory category) const;
    [[nodiscard]] QString adviceFor(zenor::core::FailureCategory category) const;
    // Mostra o erro final e o registra no log de diagnóstico.
    void setError(const QString& message, zenor::core::FailureCategory category, const std::string& detail);
    // Senhas e PINs nunca chegam ao log de diagnóstico (DIA-02).
    void protectSecret(const QString& secret);
    void logEvent(const QString& text) const;

    zenor::rdp::FreeRdpSession session_;
    zenor::input::KeyboardTranslator keyboard_;
    zenor::core::ConnectionProfile profile_;
    zenor::rdp::SessionEnvironment environment_;
    zenor::security::CertificatePolicy certPolicy_;
    CredentialVault* vault_ = nullptr;
    TransferManager* transfers_ = nullptr;
    QString stagingDir_;
    SshLink* sshGateway_ = nullptr;
    bool sshGatewayWaiting_ = false; // a sessão RDP começa quando ele abrir
    bool transferDriveReady_ = false;
    std::shared_ptr<RemoteClipboardSource> clipboardSource_;

    QString username_;
    QString domain_;
    QString password_;
    bool rememberCredentials_ = false;

    QMutex imageMutex_;
    QImage image_;
    QRegion dirty_;
    std::atomic<bool> framePending_{false};
    QSize desktopSize_;
    // Último layout pedido ao servidor: não repetir o mesmo pedido enquanto ele
    // não responde (minimizar e restaurar, JAN-12).
    QSize lastLayoutRequest_;
    bool hasFrame_ = false;
    bool smartSizing_ = false;
    QVariantList monitorLayout_;

    int state_ = Idle;
    QString errorMessage_;
    QString errorAdvice_;
    QString errorDetail_;
    QString errorCategoryId_;
    QString errorCode_;
    QDateTime errorTime_;
    bool endedByServer_ = false;
    std::vector<std::string> protectedSecrets_;

    // Sincronização dos prompts bloqueantes (thread da sessão <-> GUI).
    QMutex promptMutex_;
    QWaitCondition promptWait_;
    bool promptResolved_ = false;
    bool abandoned_ = false;
    int certDecision_ = Reject;
    bool credAccepted_ = false;
    QString credUser_;
    QString credPassword_;
    bool credRemember_ = false;
    std::set<std::string> acceptedThisSession_; // "host:porta#fingerprint"
    // Só na thread da interface: a janela já pode mostrar avisos, e o aviso
    // que chegou antes dela (um só: a sessão espera a resposta de cada um).
    bool windowReady_ = false;
    std::function<void()> pendingPrompt_;

    bool clipboardFromRemote_ = true;
    bool clipboardHooked_ = false;

    zenor::rdp::ChannelStatus channels_;
    zenor::rdp::UnavailableFeatures unavailable_;
    int networkQuality_ = -1; // -1 desconhecida; 1 ruim .. 4 excelente
    QString networkDescription_;

    // Reconexão automática (PRD TEL-07). A senha permanece na memória do
    // view-model apenas enquanto a janela da sessão existe, para que
    // reconexões não exijam redigitação; é zerada no encerramento definitivo.
    zenor::core::ReconnectPolicy reconnectPolicy_;
    quint32 reconnectAttempts_ = 0;
    bool reconnecting_ = false;
    bool everConnected_ = false;
    // Quedas seguidas antes do primeiro quadro durante a reconexão (ROB-05).
    int earlyDrops_ = 0;
    zenor::core::FailureCategory lastFailure_ = zenor::core::FailureCategory::None;
    QString reconnectReason_;
    zenor::rdp::AppliedSettings applied_;
    bool userClosed_ = false;
    QTimer reconnectTimer_;
};
