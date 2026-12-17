#pragma once

#include "ssh/FileTransfer.h"
#include "ssh/SftpClient.h"
#include "ssh/SshConnection.h"
#include "transfer/TransferQueue.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class TerminalSession;

// Transferências de uma sessão (PRD SSH, ARQ-04), na ordem dos pedidos.
class RemoteTransfers : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo RemoteFiles")

    Q_PROPERTY(int count READ count NOTIFY countsChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY countsChanged)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY countsChanged)

  public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        FileNameRole,
        UploadRole,
        ProgressRole,
        StateRole,  // queued | active | completed | failed | canceled | skipped
        DetailRole, // "1,2 MB de 5 MB · 3 MB/s", ou o erro
    };

    explicit RemoteTransfers(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    [[nodiscard]] int count() const { return static_cast<int>(queue.items().size()); }
    [[nodiscard]] int activeCount() const; // na fila ou andando
    [[nodiscard]] int failedCount() const;

    struct Extra {
        zenor::transfer::ConflictPolicy policy = zenor::transfer::ConflictPolicy::Ask;
        bool checkUnchanged = false;
        std::uint64_t expectedSize = 0;
        std::uint32_t expectedMtime = 0;
        bool skipped = false;
        bool interrupted = false; // a conexão caiu: continua ao reconectar
        double speed = 0;         // bytes por segundo
        std::uint64_t markBytes = 0;
        qint64 markTime = 0;
        QString editPath; // arquivo remoto aberto no editor
        bool dragOut = false;
    };
    zenor::transfer::TransferQueue queue;
    std::map<std::uint64_t, Extra> extra;

    std::uint64_t add(zenor::transfer::TransferDirection direction, const std::string& from,
                      const std::string& to, std::uint64_t size, Extra more);
    void notify(std::uint64_t id);
    void clearFinished();

  signals:
    void countsChanged();
};

// Pasta do servidor, operações de arquivo, edição e transferências (PRD SSH,
// 7.4), pela conexão da aba.
class RemoteFiles : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo TerminalSession")

    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(bool available READ available NOTIFY stateChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged) // erro ou motivo
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY showHiddenChanged)
    Q_PROPERTY(bool followTerminal READ followTerminal WRITE setFollowTerminal NOTIFY followChanged)
    Q_PROPERTY(int count READ count NOTIFY pathChanged)
    Q_PROPERTY(RemoteTransfers* transfers READ transfers CONSTANT)

  public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        DirectoryRole,
        LinkRole,
        SizeTextRole,
        DateTextRole,
        OwnerRole,
        PermissionsRole, // "rwxr-xr-x"
        ModeRole,        // "755"
        HiddenRole,
    };

    RemoteFiles(TerminalSession* session, QObject* parent);
    ~RemoteFiles() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] QString path() const { return path_; }
    [[nodiscard]] bool available() const { return available_; }
    [[nodiscard]] bool loading() const { return loading_; }
    [[nodiscard]] QString message() const { return message_; }
    [[nodiscard]] bool showHidden() const { return showHidden_; }
    void setShowHidden(bool show);
    [[nodiscard]] bool followTerminal() const { return follow_; }
    void setFollowTerminal(bool follow);
    [[nodiscard]] int count() const { return static_cast<int>(visible_.size()); }
    [[nodiscard]] RemoteTransfers* transfers() { return &transfers_; }
    [[nodiscard]] bool busy() const { return transfers_.activeCount() > 0; }

    // Da sessão.
    void connected();
    void disconnected();
    void shutdown();

    // --- Navegação --------------------------------------------------------------
    Q_INVOKABLE void open(const QString& path); // vazio = pasta pessoal
    Q_INVOKABLE void goUp();
    Q_INVOKABLE void refresh();
    // Abre a pasta do caminho e seleciona o arquivo (TER-12).
    Q_INVOKABLE void reveal(const QString& path);
    Q_INVOKABLE void activate(int row); // entra na pasta, ou edita o arquivo
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE QString fullPath(int row) const;

    // --- Operações ---------------------------------------------------------------
    Q_INVOKABLE void makeFolder(const QString& name);
    Q_INVOKABLE void makeFile(const QString& name);
    Q_INVOKABLE void rename(int row, const QString& name);
    Q_INVOKABLE void remove(const QList<int>& rows);
    Q_INVOKABLE void changeMode(int row, const QString& octal);

    // --- Transferências --------------------------------------------------------------
    Q_INVOKABLE void upload(const QList<QUrl>& files);
    Q_INVOKABLE void download(const QList<int>& rows, const QUrl& folder);
    Q_INVOKABLE void cancelTransfer(double id);
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE void retryTransfer(double id);
    Q_INVOKABLE void retryFailed();
    Q_INVOKABLE void clearFinished();
    // Resposta ao 'conflict': 1 renomear, 2 substituir, 3 pular.
    Q_INVOKABLE void resolveConflict(int policy, bool forAll);
    // Edição local de um arquivo remoto (ARQ-05).
    Q_INVOKABLE void edit(int row);
    // Arrastar para o gerenciador de arquivos do sistema (ARQ-03).
    Q_INVOKABLE void startDrag(const QList<int>& rows, QObject* source);

  signals:
    void pathChanged();
    void stateChanged();
    void showHiddenChanged();
    void followChanged();
    void selectRequested(int row);
    void operationFailed(const QString& message);
    void notice(const QString& message);
    // {id, name, upload, changed, production}: espera resolveConflict.
    void conflict(const QVariantMap& info);
    void idle(); // a fila esvaziou

  private:
    struct Bridge;
    friend class RemoteFilesMime;

    using Task = std::function<void(zenor::ssh::SftpClient&, zenor::ssh::SshConnection&)>;
    // Na thread da conexão, com o SFTP aberto.
    void run(Task task);
    void setMessage(const QString& message);
    void show(std::vector<zenor::ssh::SftpEntry> entries);
    void rebuildVisible();
    [[nodiscard]] const zenor::ssh::SftpEntry* entry(int row) const;
    [[nodiscard]] std::string pathOf(const zenor::ssh::SftpEntry& entry) const;
    [[nodiscard]] bool validName(const QString& name);
    void enqueueDownload(const zenor::ssh::SftpEntry& entry, const std::string& remote,
                         const std::string& local, RemoteTransfers::Extra extra);
    void discardEdited();

    void pump();
    void onProgress(std::uint64_t id, std::uint64_t done, std::uint64_t total);
    void onFinished(const zenor::ssh::TransferResult& result);
    void askConflict();
    void expandUpload(std::vector<std::string> sources, const std::string& destination);
    using ExpandDone = std::function<void(QStringList problems)>;
    void expandDownload(const zenor::ssh::SftpEntry& entry, const std::string& remote,
                        const std::string& local, bool dragOut, ExpandDone done);

    void watchEdited(const QString& local, const QString& remote, std::uint64_t size, std::uint32_t mtime);
    void checkEdited();
    [[nodiscard]] static QString statusText(const zenor::ssh::SftpReply& reply);
    [[nodiscard]] static QString transferError(const zenor::ssh::TransferResult& result);

    TerminalSession* session_;
    std::shared_ptr<Bridge> bridge_;
    std::string rawPath_; // os bytes do servidor; 'path_' é para mostrar
    QString path_;
    std::string home_;
    QString pendingSelect_;
    QString message_;
    bool available_ = false;
    bool loading_ = false;
    bool showHidden_ = false;
    bool follow_ = false;
    quint64 listing_ = 0; // só a última listagem pedida vale
    std::vector<zenor::ssh::SftpEntry> entries_;
    std::vector<std::size_t> visible_;

    RemoteTransfers transfers_;
    std::deque<std::pair<zenor::ssh::TransferResult, QString>> conflicts_;
    int expanding_ = 0;
    bool wasBusy_ = false;

    struct Edited {
        QString remote;
        std::uint64_t size = 0;
        std::uint32_t mtime = 0;
        std::uint64_t uploading = 0;
        bool again = false; // salvo outra vez durante o envio
    };
    std::map<QString, Edited> edited_;
    QFileSystemWatcher watcher_;
    QTimer editTimer_;
    std::map<QString, std::pair<qint64, qint64>> editStamp_; // tamanho e data já enviados
    std::vector<std::thread> workers_;
    std::shared_ptr<std::atomic<bool>> stopping_;
};
