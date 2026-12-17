#pragma once

#include "Appearance.h"
#include "ConnectionListModel.h"
#include "ConnectionOptions.h"
#include "CredentialVault.h"
#include "ProfilesModel.h"
#include "SessionViewModel.h"
#include "SshController.h"
#include "core/CommandLine.h"
#include "core/RdpTrust.h"
#include "core/RecentConnections.h"

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Fachada da aplicação para o QML: opções da conexão (com o .rdp de
// origem), favoritos, histórico, linha de comando, cofre, aviso de
// confiança de arquivos .rdp e criação de sessões.
class AppController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QQmlPropertyMap* options READ options CONSTANT)
    Q_PROPERTY(ProfilesModel* profiles READ profiles CONSTANT)
    Q_PROPERTY(QStringList recentComputers READ recentComputers NOTIFY recentChanged)
    // Também os usados por SSH, como "ssh://maria@servidor01".
    Q_PROPERTY(QStringList recentAddresses READ recentAddresses NOTIFY recentChanged)
    Q_PROPERTY(SshController* ssh READ ssh CONSTANT) // PRD SSH
    // Endereço SSH da linha de comando ou de um link: {address, external}
    Q_PROPERTY(QVariantMap startupSsh READ startupSsh CONSTANT)
    Q_PROPERTY(
        bool credentialVaultAvailable READ credentialVaultAvailable NOTIFY credentialVaultAvailableChanged)
    Q_PROPERTY(bool hasSavedCredentials READ hasSavedCredentials NOTIFY savedCredentialsChanged)
    Q_PROPERTY(QString savedCredentialUser READ savedCredentialUser NOTIFY savedCredentialsChanged)
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY currentFileChanged)
    Q_PROPERTY(QString startupAction READ startupAction CONSTANT)
    Q_PROPERTY(QStringList startupMessages READ startupMessages CONSTANT)
    Q_PROPERTY(bool publicMode READ publicMode CONSTANT)
    Q_PROPERTY(bool wayland READ wayland CONSTANT)
    Q_PROPERTY(bool confirmDisconnect READ confirmDisconnect WRITE setConfirmDisconnect NOTIFY
                   confirmDisconnectChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString homepage READ homepage CONSTANT)
    Q_PROPERTY(QVariantList monitors READ monitors CONSTANT)
    Q_PROPERTY(QVariantList resolutionPresets READ resolutionPresets CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // Diagnóstico (PRD de robustez, DIA-01, DIA-03, DIA-04, CMP-06).
    Q_PROPERTY(QString freerdpVersion READ freerdpVersion CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString sessionType READ sessionType CONSTANT)
    Q_PROPERTY(bool freerdpTested READ freerdpTested CONSTANT)
    Q_PROPERTY(QString freerdpTestedRange READ freerdpTestedRange CONSTANT)
    Q_PROPERTY(QString freerdpWorkarounds READ freerdpWorkarounds CONSTANT)
    Q_PROPERTY(
        int diagnosticLogMode READ diagnosticLogMode WRITE setDiagnosticLogMode NOTIFY diagnosticLogChanged)
    Q_PROPERTY(bool diagnosticLogActive READ diagnosticLogActive NOTIFY diagnosticLogChanged)
    Q_PROPERTY(bool diagnosticLogFromCommandLine READ diagnosticLogFromCommandLine CONSTANT)
    Q_PROPERTY(QString logDirectory READ logDirectory CONSTANT)
    // PRD do redesenho.
    Q_PROPERTY(ConnectionListModel* connections READ connections CONSTANT)
    Q_PROPERTY(QString editingFavorite READ editingFavorite NOTIFY editingFavoriteChanged)
    Q_PROPERTY(int themeMode READ themeMode WRITE setThemeMode NOTIFY appearanceChanged)
    Q_PROPERTY(bool darkTheme READ darkTheme NOTIFY appearanceChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(bool languageChangePending READ languageChangePending NOTIFY languageChanged)
    Q_PROPERTY(bool fullscreenHintShown READ fullscreenHintShown WRITE setFullscreenHintShown NOTIFY
                   fullscreenHintShownChanged)
    Q_PROPERTY(QString transferBaseDirectory READ transferBaseDirectory CONSTANT)

  public:
    // Quando gravar o log de diagnóstico (DIA-01).
    enum DiagnosticLogMode { LogOff = 0, LogNextConnection = 1, LogAlways = 2 };
    Q_ENUM(DiagnosticLogMode)
    enum ThemeMode { ThemeSystem = 0, ThemeLight = 1, ThemeDark = 2 };
    Q_ENUM(ThemeMode)

    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    // Linha de comando já interpretada; definir antes de carregar o QML.
    static void setPendingCommandLine(const zenor::core::CommandLineOptions& options);

    [[nodiscard]] QQmlPropertyMap* options() { return &options_; }
    [[nodiscard]] ProfilesModel* profiles() { return &profilesModel_; }
    [[nodiscard]] QStringList recentComputers() const;
    [[nodiscard]] QStringList recentAddresses() const;
    [[nodiscard]] SshController* ssh() const { return ssh_.get(); }
    [[nodiscard]] QVariantMap startupSsh() const { return startupSsh_; }
    [[nodiscard]] bool credentialVaultAvailable() const { return vault_.available(); }
    [[nodiscard]] bool hasSavedCredentials() const { return hasSavedCredentials_; }
    [[nodiscard]] QString savedCredentialUser() const { return savedCredentialUser_; }
    [[nodiscard]] QString currentFile() const { return currentFile_; }
    [[nodiscard]] QString startupAction() const { return startupAction_; }
    [[nodiscard]] QStringList startupMessages() const { return startupMessages_; }
    [[nodiscard]] bool publicMode() const { return publicMode_; }
    [[nodiscard]] bool wayland() const;
    [[nodiscard]] bool confirmDisconnect() const;
    void setConfirmDisconnect(bool confirm);
    [[nodiscard]] QString version() const;
    [[nodiscard]] QString homepage() const;
    [[nodiscard]] QVariantList monitors() const;
    [[nodiscard]] QVariantList resolutionPresets() const;
    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] QString freerdpVersion() const;
    [[nodiscard]] QString qtVersion() const;
    [[nodiscard]] QString sessionType() const;
    [[nodiscard]] bool freerdpTested() const;
    [[nodiscard]] QString freerdpTestedRange() const;
    [[nodiscard]] QString freerdpWorkarounds() const;
    [[nodiscard]] int diagnosticLogMode() const { return diagnosticLogMode_; }
    void setDiagnosticLogMode(int mode);
    [[nodiscard]] bool diagnosticLogActive() const;
    [[nodiscard]] bool diagnosticLogFromCommandLine() const { return cliDiagnosticLog_; }
    [[nodiscard]] QString logDirectory() const;
    [[nodiscard]] ConnectionListModel* connections() { return &connectionsModel_; }
    [[nodiscard]] QString editingFavorite() const { return editingFavorite_; }
    [[nodiscard]] int themeMode() const { return themeMode_; }
    void setThemeMode(int mode);
    [[nodiscard]] bool darkTheme() const;
    [[nodiscard]] QString language() const;
    void setLanguage(const QString& language);
    [[nodiscard]] bool languageChangePending() const;
    // Idioma em uso nesta execução ("pt_BR" ou "en_US"), decidido em main.cpp.
    static void setActiveLanguage(const QString& language);
    [[nodiscard]] bool fullscreenHintShown() const;
    void setFullscreenHintShown(bool shown);
    [[nodiscard]] QString transferBaseDirectory() const;

    // --- Diagnóstico (DIA-04) ---------------------------------------------
    Q_INVOKABLE void openLogDirectory();
    Q_INVOKABLE QString diagnosticReport() const;
    // Copia o texto que o usuário conferiu (o relatório mostrado).
    Q_INVOKABLE void copyToClipboard(const QString& text);

    // --- Arquivos e favoritos (PRD RDP-01, RDP-04, RDP-07, RDP-08, RDP-09)
    // Tela inicial (PRD do redesenho, INI-02 a INI-05): linhas de
    // 'connections'.
    Q_INVOKABLE void loadConnection(int row);
    Q_INVOKABLE QString removeConnection(int row); // devolve o nome, para o "Desfazer"
    Q_INVOKABLE bool undoRemove();
    Q_INVOKABLE void setFavorite(int row, bool favorite);
    Q_INVOKABLE bool duplicateConnection(int row);
    Q_INVOKABLE bool renameConnection(int row, const QString& name);
    // Grava as mudanças da favorita em edição (salvar automático, EDI-06).
    Q_INVOKABLE void autoSave();

    // Validação junto do campo (EDI-07): vazio = sem problema.
    Q_INVOKABLE QString addressProblem(const QString& address) const;
    Q_INVOKABLE QString usernameProblem(const QString& username) const;
    // Caps Lock: 1 ligado, 0 desligado, -1 o ambiente não informa (Wayland).
    Q_INVOKABLE int capsLockState() const;

    // Preferências (PRF-01).
    // As que já se conhecem; refreshSavedPasswords() consulta o cofre e
    // emite savedPasswordsChanged() se algo mudou.
    Q_INVOKABLE QVariantList savedPasswords() const;
    Q_INVOKABLE void refreshSavedPasswords();
    Q_INVOKABLE void forgetSavedPassword(const QString& target);
    Q_INVOKABLE void openTransferBaseDirectory();

    Q_INVOKABLE void newConnection();
    Q_INVOKABLE void loadFavorite(int row);
    // "Abrir...": {ok, error, warnings[], unrecognized[]}
    Q_INVOKABLE QVariantMap openRdpFile(const QUrl& file);
    // "Salvar": {ok, needsPath, signatureRemoved, error}
    Q_INVOKABLE QVariantMap saveRdpFile();
    // "Salvar como...": grava em UTF-16LE com BOM, como o MSTSC.
    Q_INVOKABLE QVariantMap saveRdpFileAs(const QUrl& file);
    Q_INVOKABLE void saveFavorite();
    Q_INVOKABLE void removeFavorite(const QString& name);

    // --- Histórico e credenciais (PRD CON-03, SEG-02, SEG-03)
    Q_INVOKABLE QString usernameForRecent(const QString& address) const;
    Q_INVOKABLE void refreshSavedCredentials();
    Q_INVOKABLE void saveCredentials(const QString& username, const QString& password);
    Q_INVOKABLE void forgetSavedCredentials();

    // --- Conexão
    // Valida e diz o que falta: {ok, message, remoteAppNeedsRail, needsReview, review{...}}
    Q_INVOKABLE QVariantMap prepareConnection();
    // Resultado do aviso de confiança (PRD SEG-06).
    Q_INVOKABLE void applyReview(int allowedResources, bool allowNoServerAuth, bool allowLegacySecurity,
                                 bool remember);
    // Abrir a área de trabalho em vez do RemoteApp sem RAIL (PRD ENT-05).
    Q_INVOKABLE void openDesktopInsteadOfRemoteApp();
    // Há credencial salva para usar sem perguntar? A resposta vem em
    // credentialsReady, na hora se não é preciso consultar o cofre; se o
    // cofre demora (chaveiro bloqueado), credentialsWaiting avisa antes. Um
    // pedido novo substitui o anterior.
    // 'askOtherUser': "Conectar como outro usuário" (sem senha salva, usuário em branco).
    Q_INVOKABLE void requestCredentials(bool askOtherUser = false);
    // Com a credencial lida para o último credentialsReady.
    Q_INVOKABLE SessionViewModel* connectWithSavedCredentials();
    Q_INVOKABLE SessionViewModel* connectSession(const QString& username, const QString& password,
                                                 bool remember);
    Q_INVOKABLE void disposeSession(SessionViewModel* session);

    // --- Auxiliares para os diálogos
    Q_INVOKABLE static QString toLocalPath(const QUrl& url);
    Q_INVOKABLE QString homePath() const;
    // {kind: folder|home|root|missing|all|later, label}
    Q_INVOKABLE QVariantMap classifyDrive(const QString& entry) const;
    Q_INVOKABLE QVariantList mountedVolumes() const;

  signals:
    void recentChanged();
    void savedCredentialsChanged();
    void savedPasswordsChanged();
    void credentialVaultAvailableChanged();
    void credentialsReady(const QVariantMap& info); // {useSaved, username, computer}
    void credentialsWaiting();
    void credentialsAbandoned(); // o usuário trocou de computador na espera
    void saveCredentialsFailed();
    void currentFileChanged();
    void confirmDisconnectChanged();
    void lastErrorChanged();
    void diagnosticLogChanged();
    void editingFavoriteChanged();
    void appearanceChanged();
    void languageChanged();
    void fullscreenHintShownChanged();

  private:
    void loadDefaults();
    void applyCommandLine(const zenor::core::CommandLineOptions& cli);
    void setCurrentFile(const QString& path);
    void setLastError(const QString& message);
    void applyDiagnosticLog();
    QVariantMap writeDocument(const QString& path, zenor::core::RdpFileEncoding encoding);
    [[nodiscard]] std::string currentTarget() const;
    void rebuildConnections();
    void setEditingFavorite(const QString& name);
    [[nodiscard]] bool hasSavedPassword(const std::string& target) const;
    // Computadores que podem ter senha salva: favoritas e recentes, sem repetir.
    [[nodiscard]] std::vector<std::pair<std::string, QString>> knownTargets() const;
    void onVaultChanged();
    void watchOutcome(SessionViewModel* vm, const QString& address);

    // Última conexão removida, para o "Desfazer" (INI-05).
    struct Removed {
        bool favorite = false;
        zenor::core::ProfileStore::Saved saved;
        zenor::core::RecentConnections::Entry recent;
        std::size_t recentIndex = 0;
        bool valid = false;
        bool ssh = false;
        zenor::ssh::SshProfile sshProfile;
    };

    ConnectionOptions options_;
    ProfilesModel profilesModel_;
    ConnectionListModel connectionsModel_;
    Appearance appearance_;
    Removed removed_;
    QString editingFavorite_;
    int themeMode_ = ThemeSystem;
    CredentialVault vault_;
    std::uint64_t credentialRequest_ = 0;           // o pedido que ainda vale
    CredentialVault::Credential connectCredential_; // lida para conectar
    std::string connectTarget_;                     // computador dela
    zenor::core::RecentConnections recent_;
    zenor::core::RdpTrustStore trust_;
    bool hasSavedCredentials_ = false;
    QString savedCredentialUser_;
    QString currentFile_;
    QString startupAction_;
    QStringList startupMessages_;
    bool publicMode_ = false;
    bool cliRestrictedAdmin_ = false;
    bool cliRemoteGuard_ = false;
    bool cliDiagnosticLog_ = false;
    int diagnosticLogMode_ = LogOff;
    QString lastError_;
    QVariantMap startupSsh_;
    // Por último: some antes do cofre e do histórico, que ele usa.
    std::unique_ptr<SshController> ssh_;
};
