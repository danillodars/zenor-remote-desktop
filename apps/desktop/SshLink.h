#pragma once

#include "CredentialVault.h"
#include "ssh/SshConnection.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <vector>

// Uma conexão SSH vista pela interface (PRD SSH, 7.1): traz os
// acontecimentos da thread da conexão para a da GUI, mostra as perguntas
// (identidade do servidor, senha, frase da chave) e consulta o cofre. Serve
// às abas do terminal, aos túneis, à execução em grupo e às conexões RDP
// que passam por um servidor SSH.
//
// A pergunta fica em 'prompt' até ser respondida; a thread da conexão
// espera. Fechar ou destruir responde "não".
class SshLink : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("criado pelo SshController")

    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString host READ host CONSTANT)
    Q_PROPERTY(bool hasPrompt READ hasPrompt NOTIFY promptChanged)
    // hostKey: {kind, server, jump, keyType, fingerprint, changed, known[]}
    // auth: {kind, server, user, jump, retry, keyFile, title, instruction,
    //        fields: [{label, echo}], canRemember}
    Q_PROPERTY(QVariantMap prompt READ prompt NOTIFY promptChanged)
    Q_PROPERTY(QString errorId READ errorId NOTIFY stateChanged)
    Q_PROPERTY(QString errorTitle READ errorTitle NOTIFY stateChanged)
    Q_PROPERTY(QString errorAdvice READ errorAdvice NOTIFY stateChanged)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY stateChanged)

  public:
    enum State { Idle = 0, Connecting, Verifying, Authenticating, Connected, Closed };
    Q_ENUM(State)
    enum HostKeyChoice { Reject = 0, Once = 1, Save = 2 };
    Q_ENUM(HostKeyChoice)

    struct Setup {
        zenor::ssh::SshProfile profile;
        std::vector<zenor::ssh::SshProfile> jumps;
        bool publicMode = false;
        // Sem perguntas (execução em grupo): identidade desconhecida ou
        // trocada é falha, e a senha só vem do cofre.
        bool batch = false;
        // Só chave: uma pergunta de senha é falha (conferir a chave recém
        // instalada, CHV-03). A frase da chave pode ser perguntada.
        bool keyOnly = false;
    };

    explicit SshLink(QObject* parent = nullptr);
    ~SshLink() override;

    void configure(Setup setup, CredentialVault* vault);
    void open(); // também reconecta
    void close();

    [[nodiscard]] int state() const { return state_; }
    [[nodiscard]] bool connected() const { return state_ == Connected; }
    [[nodiscard]] const zenor::ssh::SshProfile& profile() const { return setup_.profile; }
    [[nodiscard]] QString host() const;
    // Executa na thread da conexão.
    void post(std::function<void(zenor::ssh::SshConnection&)> task);

    [[nodiscard]] bool hasPrompt() const { return !prompt_.isEmpty(); }
    [[nodiscard]] QVariantMap prompt() const { return prompt_; }
    Q_INVOKABLE void answerHostKey(int choice);
    Q_INVOKABLE void answerAuth(const QStringList& values, bool remember);
    Q_INVOKABLE void cancelPrompt();

    [[nodiscard]] zenor::ssh::SshFailure failure() const { return closed_.failure; }
    [[nodiscard]] QString errorId() const;
    [[nodiscard]] QString errorTitle() const;
    [[nodiscard]] QString errorAdvice() const;
    [[nodiscard]] QString errorDetail() const;
    // Texto para a área de transferência, sem segredos.
    Q_INVOKABLE QString errorReport() const;

    // "servidor01" ou "servidor01:2222"; com usuário quando dado.
    [[nodiscard]] static QString serverLabel(const std::string& user, const std::string& host, quint16 port);
    [[nodiscard]] static QString failureTitle(zenor::ssh::SshFailure failure, const QString& server);
    [[nodiscard]] static QString failureAdvice(zenor::ssh::SshFailure failure);

    // "Este computador, porta 5433 → servidor01 → banco:5432" (TUN-01).
    [[nodiscard]] static QString tunnelPath(const zenor::ssh::TunnelSpec& spec, const QString& server,
                                            quint16 boundPort = 0);
    [[nodiscard]] static QString tunnelErrorText(const zenor::ssh::TunnelSpec& spec,
                                                 const std::string& error);

  signals:
    void stateChanged();
    void promptChanged();
    void opened();              // conectada e autenticada
    void closed(bool wasError); // terminou (queda, erro ou fim)
    void tunnelStatus(const zenor::ssh::TunnelStatus& status);

  private:
    // Ponte com a thread da conexão; sobrevive a este objeto.
    struct Bridge;

    void setState(int state);
    void handleAuth(const zenor::ssh::AuthQuestion& question);
    void showAuth(const zenor::ssh::AuthQuestion& question);
    void showHostKey(const zenor::ssh::HostKeyQuestion& question);
    void setPrompt(const QVariantMap& prompt);
    void protect(const std::string& secret);
    void savePending();

    Setup setup_;
    CredentialVault* vault_ = nullptr;
    std::unique_ptr<zenor::ssh::SshConnection> connection_;
    std::shared_ptr<Bridge> bridge_;
    int state_ = Idle;
    QVariantMap prompt_;
    zenor::ssh::AuthQuestion authQuestion_;
    zenor::ssh::SshClosed closed_;
    // Credenciais a guardar no cofre depois que a conexão for aceita.
    struct Pending {
        std::string target;
        std::string user;
        std::string secret;
    };
    std::vector<Pending> pending_;
    std::vector<std::string> protected_;
    QString rejectedReason_; // o que a execução sem perguntas recusou
};
