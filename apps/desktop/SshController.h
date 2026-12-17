#pragma once

#include "CredentialVault.h"
#include "GroupRunner.h"
#include "SshOptions.h"
#include "TerminalSession.h"
#include "TerminalSettings.h"
#include "TunnelManager.h"
#include "core/RecentConnections.h"
#include "ssh/Importers.h"
#include "ssh/KnownHosts.h"
#include "ssh/SavedItems.h"
#include "ssh/SshConfig.h"
#include "ssh/SshKeys.h"
#include "ssh/SshProfile.h"

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Conexões SSH para o QML (AppController.ssh; PRD SSH): conexões salvas e a
// que está em edição, abertura de sessões, chaves, servidores conhecidos,
// importação, macros, comandos salvos, túneis e execução em grupo.
class SshController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo AppController")

    Q_PROPERTY(TerminalSettings* settings READ settings CONSTANT)
    Q_PROPERTY(QQmlPropertyMap* options READ options CONSTANT)
    Q_PROPERTY(TunnelManager* tunnels READ tunnels CONSTANT)
    Q_PROPERTY(GroupRunner* runner READ runner CONSTANT)
    Q_PROPERTY(QString editing READ editing NOTIFY editingChanged) // nome da conexão salva aberta no editor
    // Há conexões SSH ou já houve: as ferramentas aparecem na tela inicial.
    Q_PROPERTY(bool used READ used NOTIFY connectionsChanged)
    // [{name, group, address, production}]
    Q_PROPERTY(QVariantList connections READ connections NOTIFY connectionsChanged)
    Q_PROPERTY(QStringList groups READ groups NOTIFY connectionsChanged)
    Q_PROPERTY(QVariantList commands READ commands NOTIFY commandsChanged)
    Q_PROPERTY(QVariantList macros READ macros NOTIFY macrosChanged)
    Q_PROPERTY(bool agentAvailable READ agentAvailable CONSTANT)
    Q_PROPERTY(bool puttygenAvailable READ puttygenAvailable CONSTANT)
    Q_PROPERTY(SshLink* testLink READ testLink NOTIFY testLinkChanged) // conferindo uma chave instalada

  public:
    SshController(CredentialVault* vault, zenor::core::RecentConnections* recent, bool publicMode,
                  QObject* parent = nullptr);
    ~SshController() override;

    [[nodiscard]] TerminalSettings* settings() { return &settings_; }
    [[nodiscard]] QQmlPropertyMap* options() { return &options_; }
    [[nodiscard]] TunnelManager* tunnels() { return tunnels_; }
    [[nodiscard]] GroupRunner* runner() { return runner_; }
    [[nodiscard]] QString editing() const { return editing_; }
    [[nodiscard]] bool used() const;
    [[nodiscard]] QVariantList connections() const;
    [[nodiscard]] QStringList groups() const;
    [[nodiscard]] QVariantList commands() const;
    [[nodiscard]] QVariantList macros() const;
    [[nodiscard]] bool agentAvailable() const;
    [[nodiscard]] bool puttygenAvailable() const;
    [[nodiscard]] SshLink* testLink() const { return testLink_; }

    // --- Para o AppController -------------------------------------------------
    [[nodiscard]] const std::vector<zenor::ssh::SshProfileStore::Saved>& saved() const { return saved_; }
    [[nodiscard]] bool isProduction(const zenor::ssh::SshProfile& profile) const;
    // O perfil pronto para conectar: ~/.ssh/config e servidores de salto
    // resolvidos. 'server' é o nome de uma conexão salva ou um endereço.
    [[nodiscard]] std::optional<SshLink::Setup> setupFor(const std::string& server) const;
    void reload();
    bool removeSaved(const std::string& name);
    bool restoreSaved(const zenor::ssh::SshProfile& profile);
    bool duplicateSaved(const std::string& name);
    bool renameSaved(const std::string& name, const std::string& newName);
    // Começa os túneis que abrem com o Zenor. Chamado pela janela principal,
    // que é quem mostra o que eles perguntarem.
    Q_INVOKABLE void started();

    // --- Abrir -----------------------------------------------------------------
    // O texto do campo da tela inicial é uma conexão SSH? (LST-02)
    Q_INVOKABLE bool isSsh(const QString& text) const;
    Q_INVOKABLE QString addressProblem(const QString& text) const;
    // Resolve o que abrir e diz se algo precisa de confirmação:
    // {ok, error, server, confirm, external, proxyCommand, ignored[]}.
    // 'external': veio de um link ou de outro programa (LST-07).
    Q_INVOKABLE QVariantMap prepare(const QString& text, bool external = false);
    Q_INVOKABLE QVariantMap prepareEditing(); // a conexão do editor
    // Abre o que o último prepare resolveu; nulo = nada preparado.
    Q_INVOKABLE TerminalSession* openPrepared(bool allowProxyCommand);
    Q_INVOKABLE TerminalSession* duplicate(TerminalSession* session);
    Q_INVOKABLE TerminalSession* openLocal();
    // Nomes das conexões do grupo e dos grupos dentro dele (ABA-08).
    Q_INVOKABLE QStringList groupMembers(const QString& group) const;
    Q_INVOKABLE void dispose(TerminalSession* session);
    // As abas abertas agora, para a próxima vez (ABA-09).
    Q_INVOKABLE void rememberTabs(const QStringList& connections);
    Q_INVOKABLE QStringList tabsToRestore() const;

    // --- Editor -----------------------------------------------------------------
    Q_INVOKABLE void newConnection(const QString& address = {});
    Q_INVOKABLE bool loadConnection(const QString& name);
    Q_INVOKABLE void loadAddress(const QString& address, const QString& username);
    Q_INVOKABLE QStringList problems() const; // do que está no editor
    Q_INVOKABLE QString save();               // o problema, ou vazio
    Q_INVOKABLE void autoSave();
    Q_INVOKABLE void setGroupProduction(const QString& group, bool production);
    Q_INVOKABLE bool groupProduction(const QString& group) const;
    Q_INVOKABLE QStringList charsets() const;

    // --- Comandos e macros ----------------------------------------------------------
    Q_INVOKABLE QVariantList
    commandFields(const QString& command) const; // [{name, value, options[], secret}]
    Q_INVOKABLE QString fillCommand(const QString& command, const QVariantMap& values) const;
    Q_INVOKABLE QString saveCommand(const QString& previous, const QVariantMap& values);
    Q_INVOKABLE void removeCommand(const QString& name);
    Q_INVOKABLE QString saveMacro(const QString& previous, const QVariantMap& values);
    Q_INVOKABLE void removeMacro(const QString& name);

    // --- Chaves -------------------------------------------------------------------------
    Q_INVOKABLE QVariantList keys() const; // [{file, name, type, fingerprint, comment, passphrase}]
    // Em segundo plano; a resposta vem em keyReady.
    Q_INVOKABLE void generateKey(const QString& name, int kind, const QString& passphrase,
                                 const QString& comment);
    Q_INVOKABLE void importKey(const QUrl& file, const QString& name, const QString& passphrase);
    Q_INVOKABLE bool keyNeedsPassphrase(const QUrl& file) const;
    Q_INVOKABLE QString publicKey(const QString& file) const;
    // CHV-03: instala a chave pública e confere que a entrada funciona.
    Q_INVOKABLE void installKey(TerminalSession* session, const QString& file);
    Q_INVOKABLE void cancelInstall();

    // --- Servidores conhecidos (CHV-06) -------------------------------------------------
    Q_INVOKABLE QVariantList knownHosts() const; // [{hosts, type, fingerprint, hashed, revoked, line}]
    Q_INVOKABLE bool removeKnownHost(const QString& line);

    // --- Importar e exportar (LST-05, LST-06) -----------------------------------------------
    // {error, items: [{name, group, address, kind, notes, exists}]}
    Q_INVOKABLE QVariantMap previewImport(const QUrl& file);
    Q_INVOKABLE QVariantMap previewSystem(const QString& source); // "openssh" | "putty"
    Q_INVOKABLE int importSelected(const QList<int>& rows);
    Q_INVOKABLE QString exportTo(const QUrl& file) const; // o problema, ou vazio

  signals:
    void connectionsChanged();
    void recentsChanged();
    void editingChanged();
    void commandsChanged();
    void macrosChanged();
    void keyReady(const QString& file, const QString& problem);
    // stage: installing | testing | done | failed
    void installProgress(const QString& stage, const QString& message);
    void testLinkChanged();
    void rdpImported();
    void sessionAttention(TerminalSession* session); // a notificação foi clicada

  private slots:
    void onNotificationAction(uint id, const QString& action);

  private:
    struct Prepared {
        SshLink::Setup setup;
        std::string recent; // endereço para o histórico
        QStringList ignored;
        std::string proxyCommand;
    };
    [[nodiscard]] std::optional<zenor::ssh::SshProfile> profileFor(const QString& text) const;
    [[nodiscard]] Prepared resolve(zenor::ssh::SshProfile profile) const;
    void applyConfig(zenor::ssh::SshProfile& profile, QStringList* ignored, std::string* proxyCommand) const;
    void resolveJumps(const std::vector<std::string>& names, std::vector<zenor::ssh::SshProfile>& out,
                      int depth) const;
    QVariantMap describePrepared(bool external);
    TerminalSession* open(Prepared prepared);
    void watch(TerminalSession* session, const std::string& address);
    void setEditing(const QString& name);
    void notifyFinished(TerminalSession* session, bool known, int status, qint64 durationMs);
    QVariantMap showImport(std::vector<zenor::ssh::ImportedConnection> found);
    void finishInstall(const QString& stage, const QString& message);

    CredentialVault* vault_;
    zenor::core::RecentConnections* recent_;
    bool publicMode_ = false;
    TerminalSettings settings_;
    SshOptions options_;
    zenor::ssh::SshProfileStore store_;
    std::vector<zenor::ssh::SshProfileStore::Saved> saved_;
    zenor::ssh::SshConfig config_;
    TunnelManager* tunnels_ = nullptr;
    GroupRunner* runner_ = nullptr;
    QString editing_;
    std::optional<Prepared> prepared_;
    std::vector<zenor::ssh::SavedCommand> commands_;
    std::vector<zenor::ssh::SavedMacro> macros_;
    std::vector<zenor::ssh::ImportedConnection> import_;
    std::map<uint, QPointer<TerminalSession>> notifications_;
    QPointer<SshLink> testLink_;
    QPointer<TerminalSession> installSession_;
};
