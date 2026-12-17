#pragma once

#include "SshLink.h"
#include "TerminalSettings.h"
#include "ssh/Toolbox.h"
#include "terminal/Terminal.h"
#include "terminal/TerminalText.h"

#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class RemoteFiles;

// O que a pessoa digitou, antes de virar bytes: cada terminal codifica do
// seu jeito (modo das setas, colagem protegida), e uma macro guarda a tecla,
// não os bytes (PRD SSH, ABA-06, ABA-07).
struct TerminalInput {
    enum class Kind { Text, Key, Raw, Paste };
    Kind kind = Kind::Text;
    std::string text; // Text, Raw e Paste (já limpo)
    zenor::terminal::Key key = zenor::terminal::Key::Enter;
    int number = 0; // F1 a F12
    std::uint8_t modifiers = 0;
};

// Uma aba do terminal: a conexão, o emulador, os arquivos, o monitor e os
// túneis dela (PRD SSH, 7.1 a 7.8). A saída é interpretada na thread da
// conexão; aqui chegam só avisos, agrupados.
class TerminalSession : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("criado pelo SshController")

    Q_PROPERTY(SshLink* link READ link CONSTANT)
    Q_PROPERTY(RemoteFiles* files READ files CONSTANT)
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY titleChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged) // a que o servidor mandou
    Q_PROPERTY(QString server READ server NOTIFY titleChanged)
    Q_PROPERTY(QString connectionName READ connectionName CONSTANT)
    Q_PROPERTY(QString color READ color CONSTANT)
    Q_PROPERTY(bool production READ production NOTIFY productionChanged)
    Q_PROPERTY(bool legacyAlgorithms READ legacyAlgorithms CONSTANT)
    Q_PROPERTY(bool filesOnly READ filesOnly CONSTANT)
    Q_PROPERTY(bool filesPanel READ filesPanel CONSTANT)
    Q_PROPERTY(bool local READ local CONSTANT) // terminal deste computador (TER-16)
    // connecting | active | lost | ended
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(bool active READ active NOTIFY statusChanged)
    Q_PROPERTY(int exitStatus READ exitStatus NOTIFY statusChanged)
    Q_PROPERTY(int reconnectIn READ reconnectIn NOTIFY reconnectChanged) // segundos; -1 = não vai
    Q_PROPERTY(bool attention READ attention NOTIFY attentionChanged)    // texto novo ou sinal sonoro
    Q_PROPERTY(bool focused READ focused WRITE setFocused NOTIFY attentionChanged)
    Q_PROPERTY(bool participating READ participating WRITE setParticipating NOTIFY participatingChanged)
    Q_PROPERTY(bool logging READ logging NOTIFY loggingChanged)
    Q_PROPERTY(QString logFile READ logFile NOTIFY loggingChanged)
    Q_PROPERTY(QString directory READ directory NOTIFY directoryChanged)
    Q_PROPERTY(bool shellIntegration READ shellIntegration NOTIFY shellIntegrationChanged)
    Q_PROPERTY(bool persistent READ persistent NOTIFY persistentChanged)
    Q_PROPERTY(QString persistentNotice READ persistentNotice NOTIFY persistentChanged)
    Q_PROPERTY(QString x11Notice READ x11Notice NOTIFY statusChanged)
    Q_PROPERTY(bool monitorEnabled READ monitorEnabled WRITE setMonitorEnabled NOTIFY monitorChanged)
    Q_PROPERTY(QVariantMap monitor READ monitor NOTIFY monitorChanged)
    Q_PROPERTY(QVariantList ports READ ports NOTIFY portsChanged)
    Q_PROPERTY(bool portsLoading READ portsLoading NOTIFY portsChanged)
    Q_PROPERTY(QString portsMessage READ portsMessage NOTIFY portsChanged)
    Q_PROPERTY(QVariantList tunnels READ tunnels NOTIFY tunnelsChanged)

  public:
    struct Options {
        SshLink::Setup setup;
        bool production = false;
        bool local = false;
        // Túneis salvos que começam com a sessão (TUN-02).
        std::vector<std::pair<QString, zenor::ssh::TunnelSpec>> tunnels;
    };

    TerminalSession(Options options, TerminalSettings* settings, CredentialVault* vault,
                    QObject* parent = nullptr);
    ~TerminalSession() override;

    [[nodiscard]] SshLink* link() { return &link_; }
    [[nodiscard]] RemoteFiles* files() const { return files_; }
    [[nodiscard]] TerminalSettings* settings() const { return settings_; }
    [[nodiscard]] zenor::terminal::Terminal& terminal() { return *core_->terminal; }
    [[nodiscard]] const zenor::ssh::SshProfile& profile() const { return link_.profile(); }

    [[nodiscard]] QString name() const;
    void setName(const QString& name);
    [[nodiscard]] QString title() const { return title_; }
    [[nodiscard]] QString server() const;
    [[nodiscard]] QString connectionName() const;
    [[nodiscard]] QString color() const { return QString::fromStdString(profile().color); }
    [[nodiscard]] bool production() const { return production_; }
    [[nodiscard]] bool legacyAlgorithms() const { return profile().legacyAlgorithms; }
    [[nodiscard]] bool filesOnly() const { return profile().filesOnly; }
    [[nodiscard]] bool filesPanel() const { return profile().filesPanel; }
    [[nodiscard]] bool local() const { return local_; }
    [[nodiscard]] QString status() const;
    [[nodiscard]] QString statusText() const;
    [[nodiscard]] bool active() const;
    [[nodiscard]] int exitStatus() const { return exitStatus_; }
    [[nodiscard]] int reconnectIn() const { return reconnectIn_; }
    [[nodiscard]] bool attention() const { return attention_; }
    [[nodiscard]] bool focused() const { return focused_; }
    void setFocused(bool focused);
    [[nodiscard]] bool participating() const { return participating_; }
    void setParticipating(bool on);
    [[nodiscard]] bool logging() const;
    [[nodiscard]] QString logFile() const { return logFile_; }
    [[nodiscard]] QString directory() const { return directory_; }
    [[nodiscard]] bool shellIntegration() const { return shellIntegration_; }
    [[nodiscard]] bool persistent() const { return !persistentId_.empty() && tmuxAvailable_; }
    [[nodiscard]] QString persistentNotice() const { return persistentNotice_; }
    [[nodiscard]] QString x11Notice() const { return x11Notice_; }
    [[nodiscard]] bool monitorEnabled() const { return monitorEnabled_; }
    void setMonitorEnabled(bool on);
    [[nodiscard]] QVariantMap monitor() const { return monitor_; }
    [[nodiscard]] QVariantList ports() const { return ports_; }
    [[nodiscard]] bool portsLoading() const { return portsLoading_; }
    [[nodiscard]] QString portsMessage() const { return portsMessage_; }
    [[nodiscard]] QVariantList tunnels() const;

    // --- Conexão -----------------------------------------------------------
    Q_INVOKABLE void start();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void cancelReconnect();
    // endOnServer: encerra a sessão mantida no tmux do servidor (SSH-19).
    Q_INVOKABLE void close(bool endOnServer);
    // Sessões deixadas no servidor: {id ou vazio = começar uma nova}.
    Q_INVOKABLE void choosePersistent(const QString& id);
    void resizeTerminal(int cols, int rows);

    // --- Entrada ------------------------------------------------------------
    // Pela janela: passa pelo roteador (vários terminais, macro).
    void userInput(const TerminalInput& input);
    // Direto neste terminal.
    void applyInput(const TerminalInput& input);
    using Router = std::function<void(TerminalSession*, const TerminalInput&)>;
    void setRouter(Router router) { router_ = std::move(router); }
    // Colar (TER-06): limpa e pede confirmação quando é preciso; a resposta
    // é confirmPaste.
    void requestPaste(const QString& text);
    // Quem mais vai receber: {servers, names, production} (ABA-06).
    void setPasteScope(std::function<QVariantMap()> scope) { pasteScope_ = std::move(scope); }
    Q_INVOKABLE void pasteClipboard();
    Q_INVOKABLE void confirmPaste(bool accepted);
    // Insere sem executar (ABA-11).
    Q_INVOKABLE void insertText(const QString& text);
    [[nodiscard]] bool atPasswordPrompt() const;

    // --- Terminal -------------------------------------------------------------
    Q_INVOKABLE void clearScrollback();
    Q_INVOKABLE void resetTerminal();
    Q_INVOKABLE bool startLogging(const QString& directory = {});
    Q_INVOKABLE void stopLogging();
    Q_INVOKABLE QString saveText(const QUrl& file); // erro, ou vazio
    Q_INVOKABLE void offerShellIntegration();       // descobre o shell; shellIntegrationOffered
    Q_INVOKABLE void enableShellIntegration(const QString& shell);

    // --- Servidor ----------------------------------------------------------------
    Q_INVOKABLE void refreshPorts();
    Q_INVOKABLE void openPortInBrowser(int index);
    Q_INVOKABLE void createPortTunnel(int index);
    Q_INVOKABLE void stopTunnel(double id);
    void addTunnel(const QString& name, const zenor::ssh::TunnelSpec& spec, bool openInBrowser = false);

    // Executa um comando fixo num canal próprio; a saída vem inteira.
    using CommandDone = std::function<void(int status, const std::string& output)>;
    void runCommand(const std::string& command, CommandDone done, std::size_t maxBytes = 1 << 20);

  signals:
    void titleChanged();
    void productionChanged();
    void statusChanged();
    void reconnectChanged();
    void attentionChanged();
    void participatingChanged();
    void loggingChanged();
    void directoryChanged();
    void shellIntegrationChanged();
    void shellIntegrationOffered(const QString& shell, const QString& command);
    void persistentChanged();
    void persistentChoices(const QVariantList& sessions); // [{id, started, command}]
    void monitorChanged();
    void portsChanged();
    void tunnelsChanged();
    void tunnelFailed(const QString& message);
    // Há algo novo a desenhar (agrupado).
    void outputChanged();
    void pasteConfirmation(const QVariantMap& info); // {text, lines, servers, names, production, changed}
    void commandFinished(bool known, int status, qint64 durationMs);
    void closedForGood();

  private:
    // O que a thread da conexão usa. Sobrevive a este objeto.
    struct Core {
        std::unique_ptr<zenor::terminal::Terminal> terminal;
        std::unique_ptr<zenor::terminal::CharsetConverter> charset; // só na thread da conexão
        std::mutex mutex;                                           // dono e arquivo de gravação
        TerminalSession* owner = nullptr;
        std::unique_ptr<QFile> log;
        zenor::terminal::PlainTextFilter logFilter;
        std::atomic<bool> outputPending{false};

        void toOwner(std::function<void(TerminalSession&)> task);
        // Alimenta o emulador; devolve o que responder ao servidor.
        std::string feed(std::string_view data);
    };

    void onOpened();
    void onClosed(bool wasError);
    void openShell();
    void shellClosed(int status);
    void send(std::string bytes);
    void sendPaste(const std::string& text);
    void sendDelayedLine();
    void note(const QString& text); // uma linha do Zenor no terminal
    void applyEvents(const zenor::terminal::TerminalEvents& events);
    void startMonitor();
    void stopMonitor();
    void onMonitorData(const std::string& data);
    void startTunnels();
    void onTunnel(const zenor::ssh::TunnelStatus& status);
    void scheduleReconnect();
    void startLocal();

    SshLink link_;
    TerminalSettings* settings_;
    RemoteFiles* files_ = nullptr;
    std::shared_ptr<Core> core_;
    Router router_;
    std::function<QVariantMap()> pasteScope_;

    QString name_;
    QString title_;
    bool production_ = false;
    bool local_ = false;
    bool everOpened_ = false;
    bool shellOpen_ = false;
    bool shellEnded_ = false; // o programa do servidor terminou (não foi queda)
    bool closing_ = false;
    int exitStatus_ = 0;
    zenor::ssh::SshConnection::ChannelId shell_ = 0;
    quint64 epoch_ = 0; // cada conexão; respostas das anteriores são ignoradas
    int cols_ = 80;
    int rows_ = 24;

    bool attention_ = false;
    bool focused_ = false;
    bool participating_ = true;

    std::optional<zenor::ssh::PasteText> pendingPaste_;
    std::deque<std::string> delayedLines_;
    QTimer delayTimer_;

    QString logFile_;
    QString directory_;
    bool shellIntegration_ = false;

    std::string persistentId_;
    bool tmuxAvailable_ = false;
    bool persistentStarted_ = false;
    bool persistentNew_ = false;
    QString persistentNotice_;
    QString x11Notice_;

    QTimer reconnectTimer_;
    int reconnectIn_ = -1;
    int reconnectAttempts_ = 0;

    bool monitorEnabled_ = false;
    zenor::ssh::SshConnection::ChannelId monitorChannel_ = 0;
    bool monitorRunning_ = false;
    std::string monitorBuffer_;
    std::optional<zenor::ssh::MonitorSample> lastSample_;
    QElapsedTimer sampleClock_;
    QVariantMap monitor_;

    QVariantList ports_;
    std::vector<zenor::ssh::ListeningPort> portList_;
    bool portsLoading_ = false;
    QString portsMessage_;

    struct TunnelRow {
        QString name;
        zenor::ssh::TunnelSpec spec;
        zenor::ssh::TunnelStatus status;
        bool saved = false; // volta ao reconectar
        bool browser = false;
        QString scheme;
    };
    std::vector<TunnelRow> tunnels_;
    quint64 nextTunnel_ = 1;

    // Terminal local (TER-16).
    struct LocalShell;
    std::unique_ptr<LocalShell> localShell_;
};
