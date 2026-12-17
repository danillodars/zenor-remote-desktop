#include "RemoteFiles.h"

#include "TerminalSession.h"
#include "core/Paths.h"
#include "terminal/TerminalText.h"
#include "transfer/PathSafety.h"

#include <QCollator>
#include <QDesktopServices>
#include <QDir>
#include <QDrag>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLocale>
#include <QMetaObject>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPointer>
#include <QQuickItem>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <utility>

using namespace zenor::ssh;
using zenor::transfer::ConflictPolicy;
using zenor::transfer::TransferDirection;
using zenor::transfer::TransferState;

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kParallel = 6;
constexpr std::size_t kMaxExpanded = 500000;

QString shown(const std::string& s) {
    return QString::fromStdString(zenor::terminal::displayText(s, 1000));
}

QString cacheFolder(const QString& kind) {
    const QString dir =
        QString::fromStdString((zenor::core::cacheDirectory() / kind.toStdString()).string()) +
        QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    if (!QDir().mkpath(dir))
        return {};
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return dir;
}

// Abrir um arquivo do servidor nunca pode executá-lo.
bool runsWhenOpened(const QString& file) {
    const auto mime = QMimeDatabase().mimeTypeForFile(file);
    for (const char* type :
         {"application/x-desktop", "application/x-executable", "application/x-sharedlib",
          "application/vnd.appimage", "application/x-iso9660-appimage", "application/x-java-archive",
          "application/x-ms-dos-executable", "application/vnd.microsoft.portable-executable",
          "application/x-msi", "application/vnd.debian.binary-package", "application/x-rpm",
          "application/vnd.flatpak", "application/vnd.flatpak.ref"})
        if (mime.inherits(QString::fromLatin1(type)))
            return true;
    return false;
}

} // namespace

// --- Lista de transferências --------------------------------------------------------

RemoteTransfers::RemoteTransfers(QObject* parent) : QAbstractListModel(parent) {}

int RemoteTransfers::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

int RemoteTransfers::activeCount() const {
    return static_cast<int>(std::count_if(queue.items().begin(), queue.items().end(), [](const auto& i) {
        return i.state == TransferState::Active || i.state == TransferState::Queued;
    }));
}

int RemoteTransfers::failedCount() const {
    return static_cast<int>(std::count_if(queue.items().begin(), queue.items().end(),
                                          [](const auto& i) { return i.state == TransferState::Failed; }));
}

QHash<int, QByteArray> RemoteTransfers::roleNames() const {
    return {{IdRole, "transferId"},     {FileNameRole, "fileName"},   {UploadRole, "upload"},
            {ProgressRole, "progress"}, {StateRole, "transferState"}, {DetailRole, "detail"}};
}

QVariant RemoteTransfers::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= count())
        return {};
    const auto& item = queue.items()[static_cast<std::size_t>(index.row())];
    const auto found = extra.find(item.id);
    const bool skipped = found != extra.end() && found->second.skipped;
    switch (role) {
    case IdRole:
        return static_cast<double>(item.id);
    case FileNameRole:
        return shown(remoteFileName(item.direction == TransferDirection::Upload ? item.sourcePath
                                                                                : item.destinationPath));
    case UploadRole:
        return item.direction == TransferDirection::Upload;
    case ProgressRole:
        return item.state == TransferState::Completed ? 1.0 : item.progress();
    case StateRole:
        switch (item.state) {
        case TransferState::Queued:
            return QStringLiteral("queued");
        case TransferState::Active:
        case TransferState::Paused:
            return QStringLiteral("active");
        case TransferState::Completed:
            return QStringLiteral("completed");
        case TransferState::Failed:
            return QStringLiteral("failed");
        case TransferState::Canceled:
            return skipped ? QStringLiteral("skipped") : QStringLiteral("canceled");
        }
        return {};
    case DetailRole: {
        const QLocale locale;
        const auto size = [&](std::uint64_t v) {
            return locale.formattedDataSize(static_cast<qint64>(v), 1);
        };
        if (item.state == TransferState::Failed)
            return QString::fromStdString(item.error);
        if (item.state == TransferState::Active) {
            QString text = tr("%1 de %2").arg(size(item.doneBytes), size(item.totalBytes));
            if (found != extra.end() && found->second.speed > 0)
                text += QStringLiteral(" · ") +
                        tr("%1/s").arg(size(static_cast<std::uint64_t>(found->second.speed)));
            return text;
        }
        return size(item.totalBytes);
    }
    default:
        return {};
    }
}

std::uint64_t RemoteTransfers::add(TransferDirection direction, const std::string& from,
                                   const std::string& to, std::uint64_t size, Extra more) {
    const int row = count();
    beginInsertRows({}, row, row);
    const auto id = queue.enqueue(direction, from, to, size);
    extra[id] = std::move(more);
    endInsertRows();
    emit countsChanged();
    return id;
}

void RemoteTransfers::notify(std::uint64_t id) {
    const auto& items = queue.items();
    // Os números crescem na ordem da lista.
    const auto it = std::lower_bound(items.begin(), items.end(), id,
                                     [](const auto& item, std::uint64_t wanted) { return item.id < wanted; });
    if (it == items.end() || it->id != id)
        return;
    const auto i = index(static_cast<int>(it - items.begin()));
    emit dataChanged(i, i);
}

void RemoteTransfers::clearFinished() {
    beginResetModel();
    queue.clearFinished();
    std::erase_if(extra, [this](const auto& e) { return queue.find(e.first) == nullptr; });
    endResetModel();
    emit countsChanged();
}

// --- Ponte com a thread da conexão --------------------------------------------------------

struct RemoteFiles::Bridge {
    std::mutex mutex;
    RemoteFiles* owner = nullptr;
    std::map<std::uint64_t, std::chrono::steady_clock::time_point> lastProgress; // só na thread da conexão

    void toOwner(std::function<void(RemoteFiles&)> task) {
        const std::lock_guard lock(mutex);
        if (owner == nullptr)
            return;
        QMetaObject::invokeMethod(
            owner, [o = owner, task = std::move(task)] { task(*o); }, Qt::QueuedConnection);
    }
};

RemoteFiles::RemoteFiles(TerminalSession* session, QObject* parent)
    : QAbstractListModel(parent), session_(session), bridge_(std::make_shared<Bridge>()),
      stopping_(std::make_shared<std::atomic<bool>>(false)) {
    bridge_->owner = this;
    editTimer_.setSingleShot(true);
    editTimer_.setInterval(400); // editores gravam em etapas
    connect(&editTimer_, &QTimer::timeout, this, &RemoteFiles::checkEdited);
    const auto changed = [this] { editTimer_.start(); };
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, changed);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, changed);
    connect(session_, &TerminalSession::directoryChanged, this, [this] {
        if (follow_ && available_ && !session_->directory().isEmpty())
            open(session_->directory());
    });
}

RemoteFiles::~RemoteFiles() {
    shutdown();
    const std::lock_guard lock(bridge_->mutex);
    bridge_->owner = nullptr;
}

void RemoteFiles::shutdown() {
    *stopping_ = true;
    for (auto& w : workers_)
        if (w.joinable())
            w.join();
    workers_.clear();
    discardEdited();
}

void RemoteFiles::connected() {
    const auto bridge = bridge_;
    FileTransferEngine::Callbacks callbacks;
    callbacks.progress = [bridge](std::uint64_t id, std::uint64_t done, std::uint64_t total) {
        const auto now = std::chrono::steady_clock::now();
        auto& last = bridge->lastProgress[id];
        if (now - last < std::chrono::milliseconds(100))
            return;
        last = now;
        bridge->toOwner([=](RemoteFiles& f) { f.onProgress(id, done, total); });
    };
    callbacks.finished = [bridge](const TransferResult& result) {
        bridge->lastProgress.erase(result.id);
        bridge->toOwner([result](RemoteFiles& f) { f.onFinished(result); });
    };
    session_->link()->post([callbacks](SshConnection& c) { c.setTransferCallbacks(callbacks); });

    bool waiting = false;
    for (const auto& item : transfers_.queue.items()) {
        auto& more = transfers_.extra[item.id];
        if (item.state == TransferState::Failed && std::exchange(more.interrupted, false))
            transfers_.queue.retry(item.id); // continua de onde parou
        waiting = waiting || item.state == TransferState::Queued;
    }
    if (session_->filesOnly() || session_->filesPanel() || !rawPath_.empty() || waiting)
        open(QString::fromStdString(rawPath_));
}

void RemoteFiles::disconnected() {
    available_ = false;
    loading_ = false;
    ++listing_;
    for (const auto& item : transfers_.queue.items()) {
        if (item.state != TransferState::Active)
            continue;
        transfers_.extra[item.id].interrupted = true;
        transfers_.queue.markFailed(
            item.id, tr("A conexão caiu. Continua de onde parou ao reconectar.").toStdString());
        transfers_.notify(item.id);
    }
    emit transfers_.countsChanged();
    emit stateChanged();
}

void RemoteFiles::run(Task task) {
    const auto bridge = bridge_;
    session_->link()->post([bridge, task = std::move(task)](SshConnection& c) {
        c.withSftp([bridge, task, &c](SftpClient* client) {
            if (client != nullptr) {
                task(*client, c);
                return;
            }
            bridge->toOwner([](RemoteFiles& f) {
                f.available_ = false;
                f.loading_ = false;
                f.setMessage(tr("Este servidor não oferece transferência de arquivos (SFTP)."));
            });
        });
    });
}

void RemoteFiles::setMessage(const QString& message) {
    message_ = message;
    emit stateChanged();
}

// --- Navegação ----------------------------------------------------------------------------------

void RemoteFiles::open(const QString& path) {
    if (!session_->link()->connected())
        return;
    const auto id = ++listing_;
    loading_ = true;
    setMessage({});
    std::string wanted = path.trimmed().toStdString();
    if (wanted == shown(rawPath_).toStdString()) // a pasta atual, com os bytes exatos
        wanted = rawPath_;
    if (wanted.empty() || wanted == "~")
        wanted = ".";
    else if (wanted.rfind("~/", 0) == 0)
        wanted = home_.empty() ? wanted.substr(2) : joinRemotePath(home_, wanted.substr(2));
    const auto bridge = bridge_;
    run([bridge, id, wanted](SftpClient& sftp, SshConnection&) {
        const auto failed = [bridge, id, wanted](const SftpReply& reply) {
            bridge->toOwner([=](RemoteFiles& f) {
                f.available_ = true;
                if (f.listing_ != id)
                    return;
                f.loading_ = false;
                f.setMessage(tr("Não foi possível abrir %1: %2").arg(shown(wanted), statusText(reply)));
            });
        };
        sftp.realpath(wanted, [=, &sftp](const SftpReply& real) {
            if (!real.ok() || real.names.empty()) {
                failed(real);
                return;
            }
            const std::string full = real.names.front().name;
            sftp.list(full, [=](const SftpReply& result, std::vector<SftpEntry> entries) {
                if (!result.ok()) {
                    failed(result);
                    return;
                }
                bridge->toOwner([=](RemoteFiles& f) {
                    const bool first = !f.available_;
                    f.available_ = true;
                    if (wanted == ".")
                        f.home_ = full;
                    if (f.listing_ == id) {
                        f.loading_ = false;
                        f.rawPath_ = full;
                        f.path_ = shown(full);
                        f.show(entries);
                    }
                    emit f.stateChanged();
                    if (first)
                        f.pump();
                });
            });
        });
    });
}

void RemoteFiles::goUp() {
    if (rawPath_.empty() || rawPath_ == "/")
        return;
    pendingSelect_ = shown(remoteFileName(rawPath_));
    open(QString::fromStdString(remoteParent(rawPath_)));
}

void RemoteFiles::refresh() {
    open(QString::fromStdString(rawPath_));
}

void RemoteFiles::reveal(const QString& path) {
    QString full = path;
    if (!full.startsWith(QLatin1Char('/')) && !full.startsWith(QLatin1Char('~')) &&
        !session_->directory().isEmpty())
        full = session_->directory() + QLatin1Char('/') + full;
    const auto bridge = bridge_;
    const std::string raw = full.startsWith(QLatin1String("~/")) && !home_.empty()
                                ? joinRemotePath(home_, full.mid(2).toStdString())
                                : full.toStdString();
    run([bridge, raw](SftpClient& sftp, SshConnection&) {
        sftp.stat(raw, [bridge, raw](const SftpReply& r) {
            bridge->toOwner([=](RemoteFiles& f) {
                if (r.ok() && r.attributes.isDirectory()) {
                    f.open(QString::fromStdString(raw));
                    return;
                }
                if (!r.ok()) {
                    emit f.operationFailed(
                        tr("Não foi possível abrir %1: %2").arg(shown(raw), statusText(r)));
                    return;
                }
                f.pendingSelect_ = shown(remoteFileName(raw));
                f.open(QString::fromStdString(remoteParent(raw)));
            });
        });
    });
}

void RemoteFiles::activate(int row) {
    const auto* e = entry(row);
    if (e == nullptr)
        return;
    if (e->attributes.isDirectory()) {
        open(QString::fromStdString(pathOf(*e)));
        return;
    }
    if (e->attributes.isSymlink()) {
        const auto bridge = bridge_;
        run([bridge, raw = pathOf(*e), name = e->name](SftpClient& sftp, SshConnection&) {
            sftp.stat(raw, [=](const SftpReply& r) {
                bridge->toOwner([=](RemoteFiles& f) {
                    if (!r.ok()) {
                        emit f.operationFailed(
                            tr("Não foi possível abrir %1: %2").arg(shown(raw), statusText(r)));
                        return;
                    }
                    if (r.attributes.isDirectory()) {
                        f.open(QString::fromStdString(raw));
                        return;
                    }
                    SftpEntry target{name, {}, {}, r.attributes};
                    const QString dir = cacheFolder(QStringLiteral("edit"));
                    const std::string local = zenor::transfer::safeLocalName(name);
                    if (dir.isEmpty() || local.empty())
                        return;
                    RemoteTransfers::Extra more;
                    more.policy = ConflictPolicy::Overwrite;
                    more.editPath = QString::fromStdString(raw);
                    f.enqueueDownload(target, raw, dir.toStdString() + "/" + local, more);
                });
            });
        });
        return;
    }
    edit(row);
}

void RemoteFiles::show(std::vector<SftpEntry> entries) {
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    std::vector<std::pair<QString, SftpEntry>> keyed;
    keyed.reserve(entries.size());
    for (auto& e : entries) {
        QString key = QString::fromStdString(e.name);
        keyed.emplace_back(std::move(key), std::move(e));
    }
    std::stable_sort(keyed.begin(), keyed.end(), [&](const auto& a, const auto& b) {
        const bool da = a.second.attributes.isDirectory();
        const bool db = b.second.attributes.isDirectory();
        return da != db ? da : order.compare(a.first, b.first) < 0;
    });
    entries_.clear();
    for (auto& k : keyed)
        entries_.push_back(std::move(k.second));
    rebuildVisible();
    emit pathChanged();
    const QString wanted = std::exchange(pendingSelect_, {});
    if (wanted.isEmpty())
        return;
    for (int row = 0; row < count(); ++row) {
        if (shown(entry(row)->name) == wanted) {
            emit selectRequested(row);
            return;
        }
    }
}

void RemoteFiles::rebuildVisible() {
    beginResetModel();
    visible_.clear();
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (showHidden_ || entries_[i].name.empty() || entries_[i].name[0] != '.')
            visible_.push_back(i);
    endResetModel();
}

void RemoteFiles::setShowHidden(bool show) {
    if (showHidden_ == show)
        return;
    showHidden_ = show;
    rebuildVisible();
    emit showHiddenChanged();
    emit pathChanged();
}

void RemoteFiles::setFollowTerminal(bool follow) {
    if (follow_ == follow)
        return;
    follow_ = follow;
    emit followChanged();
    if (follow && !session_->directory().isEmpty())
        open(session_->directory());
}

const SftpEntry* RemoteFiles::entry(int row) const {
    if (row < 0 || row >= count())
        return nullptr;
    return &entries_[visible_[static_cast<std::size_t>(row)]];
}

std::string RemoteFiles::pathOf(const SftpEntry& e) const {
    return joinRemotePath(rawPath_, e.name);
}

QString RemoteFiles::fullPath(int row) const {
    const auto* e = entry(row);
    return e == nullptr ? QString() : shown(pathOf(*e));
}

int RemoteFiles::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> RemoteFiles::roleNames() const {
    return {{NameRole, "name"},
            {DirectoryRole, "directory"},
            {LinkRole, "link"},
            {SizeTextRole, "sizeText"},
            {DateTextRole, "dateText"},
            {OwnerRole, "owner"},
            {PermissionsRole, "permissions"},
            {ModeRole, "mode"},
            {HiddenRole, "hidden"}};
}

QVariant RemoteFiles::data(const QModelIndex& index, int role) const {
    const auto* e = entry(index.row());
    if (e == nullptr)
        return {};
    const auto& a = e->attributes;
    switch (role) {
    case NameRole:
        return shown(e->name);
    case DirectoryRole:
        return a.isDirectory();
    case LinkRole:
        return a.isSymlink();
    case SizeTextRole:
        return a.isDirectory() || !a.hasSize ? QString()
                                             : QLocale().formattedDataSize(static_cast<qint64>(a.size), 1);
    case DateTextRole:
        return a.hasTimes ? QLocale().toString(QDateTime::fromSecsSinceEpoch(a.mtime), QLocale::ShortFormat)
                          : QString();
    case OwnerRole:
        if (!e->owner.empty())
            return shown(e->group.empty() ? e->owner : e->owner + ":" + e->group);
        return a.hasOwner ? QStringLiteral("%1:%2").arg(a.uid).arg(a.gid) : QString();
    case PermissionsRole:
        return a.hasPermissions ? QString::fromStdString(permissionsText(a.permissions)) : QString();
    case ModeRole:
        return a.hasPermissions ? QString::number(a.permissions & 07777U, 8) : QString();
    case HiddenRole:
        return !e->name.empty() && e->name[0] == '.';
    default:
        return {};
    }
}

QVariantMap RemoteFiles::get(int row) const {
    QVariantMap m;
    const auto roles = roleNames();
    if (entry(row) != nullptr)
        for (auto it = roles.cbegin(); it != roles.cend(); ++it)
            m.insert(QString::fromLatin1(it.value()), data(index(row), it.key()));
    return m;
}

// --- Operações (ARQ-02) ------------------------------------------------------------------------------

QString RemoteFiles::statusText(const SftpReply& r) {
    switch (r.status) {
    case SftpStatus::NoSuchFile:
        return tr("não existe");
    case SftpStatus::PermissionDenied:
        return tr("sem permissão");
    case SftpStatus::ConnectionLost:
    case SftpStatus::NoConnection:
        return tr("a conexão caiu");
    default:
        return r.message.empty() || r.message == "Failure" ? tr("o servidor recusou a operação")
                                                           : shown(r.message);
    }
}

bool RemoteFiles::validName(const QString& name) {
    if (!name.isEmpty() && !name.contains(QLatin1Char('/')) && name != QLatin1String(".") &&
        name != QLatin1String("..") && !name.contains(QChar(0)))
        return true;
    emit operationFailed(tr("Esse nome não pode ser usado."));
    return false;
}

void RemoteFiles::makeFolder(const QString& name) {
    if (!validName(name))
        return;
    const auto bridge = bridge_;
    run([bridge, path = joinRemotePath(rawPath_, name.toStdString()), name](SftpClient& sftp,
                                                                            SshConnection&) {
        sftp.mkdir(path, [bridge, name](const SftpReply& r) {
            bridge->toOwner([=](RemoteFiles& f) {
                if (!r.ok())
                    emit f.operationFailed(tr("Não foi possível criar %1: %2").arg(name, statusText(r)));
                f.pendingSelect_ = name;
                f.refresh();
            });
        });
    });
}

void RemoteFiles::makeFile(const QString& name) {
    if (!validName(name))
        return;
    const auto bridge = bridge_;
    run([bridge, path = joinRemotePath(rawPath_, name.toStdString()), name](SftpClient& sftp,
                                                                            SshConnection&) {
        sftp.open(path, SftpClient::Write | SftpClient::Create | SftpClient::Exclusive, {},
                  [bridge, name, &sftp](const SftpReply& r) {
                      if (r.ok())
                          sftp.close(r.handle, [](const SftpReply&) {});
                      bridge->toOwner([=](RemoteFiles& f) {
                          if (!r.ok())
                              emit f.operationFailed(
                                  tr("Não foi possível criar %1: %2").arg(name, statusText(r)));
                          f.pendingSelect_ = name;
                          f.refresh();
                      });
                  });
    });
}

void RemoteFiles::rename(int row, const QString& name) {
    const auto* e = entry(row);
    if (e == nullptr || !validName(name) || shown(e->name) == name)
        return;
    const auto bridge = bridge_;
    const std::string from = pathOf(*e);
    const std::string to = joinRemotePath(rawPath_, name.toStdString());
    run([bridge, from, to, name](SftpClient& sftp, SshConnection&) {
        const auto finished = [bridge, name](const QString& problem) {
            bridge->toOwner([=](RemoteFiles& f) {
                if (!problem.isEmpty())
                    emit f.operationFailed(tr("Não foi possível renomear para %1: %2").arg(name, problem));
                f.pendingSelect_ = name;
                f.refresh();
            });
        };
        // A renomeação do OpenSSH substitui o destino em silêncio.
        sftp.lstat(to, [=, &sftp](const SftpReply& existing) {
            if (existing.ok()) {
                finished(tr("já existe um item com esse nome"));
                return;
            }
            sftp.rename(from, to,
                        [finished](const SftpReply& r) { finished(r.ok() ? QString() : statusText(r)); });
        });
    });
}

void RemoteFiles::remove(const QList<int>& rows) {
    const auto bridge = bridge_;
    const auto left = std::make_shared<int>(0);
    const auto problems = std::make_shared<QStringList>();
    std::vector<std::pair<std::string, bool>> targets;
    for (const int row : rows)
        if (const auto* e = entry(row))
            targets.emplace_back(pathOf(*e), e->attributes.isDirectory());
    if (targets.empty())
        return;
    *left = static_cast<int>(targets.size());
    run([=](SftpClient& sftp, SshConnection&) {
        for (const auto& [path, directory] : targets) {
            const auto done = [bridge, left, problems,
                               name = shown(remoteFileName(path))](const SftpReply& r) {
                if (!r.ok())
                    *problems << tr("%1: %2").arg(name, statusText(r));
                if (--*left > 0)
                    return;
                bridge->toOwner([list = *problems](RemoteFiles& f) {
                    if (!list.isEmpty())
                        emit f.operationFailed(
                            tr("Não foi possível apagar tudo. %1").arg(list.mid(0, 5).join("; ")));
                    f.refresh();
                });
            };
            if (directory)
                sftp.removeTree(path, done);
            else
                sftp.remove(path, done);
        }
    });
}

void RemoteFiles::changeMode(int row, const QString& octal) {
    const auto* e = entry(row);
    bool ok = false;
    const uint mode = octal.trimmed().toUInt(&ok, 8);
    if (e == nullptr)
        return;
    if (!ok || mode > 07777U || octal.trimmed().size() > 4) {
        emit operationFailed(tr("Use três ou quatro números de 0 a 7, como 644 ou 755."));
        return;
    }
    SftpAttributes a;
    a.hasPermissions = true;
    a.permissions = mode;
    const auto bridge = bridge_;
    run([bridge, a, path = pathOf(*e), name = shown(e->name)](SftpClient& sftp, SshConnection&) {
        sftp.setstat(path, a, [bridge, name](const SftpReply& r) {
            bridge->toOwner([=](RemoteFiles& f) {
                if (!r.ok())
                    emit f.operationFailed(
                        tr("Não foi possível mudar as permissões de %1: %2").arg(name, statusText(r)));
                f.pendingSelect_ = name;
                f.refresh();
            });
        });
    });
}

// --- Envio e recebimento (ARQ-03, ARQ-04)
// --------------------------------------------------------------------

void RemoteFiles::upload(const QList<QUrl>& files) {
    std::vector<std::string> sources;
    for (const QUrl& u : files)
        if (u.isLocalFile())
            sources.push_back(u.toLocalFile().toStdString());
    if (sources.empty() || rawPath_.empty())
        return;
    expandUpload(std::move(sources), rawPath_);
}

// Percorre as pastas locais fora da interface; links dentro delas não são
// seguidos, para não enviar o que a pessoa não escolheu.
void RemoteFiles::expandUpload(std::vector<std::string> sources, const std::string& destination) {
    struct Found {
        std::vector<std::string> folders;
        struct File {
            std::string local;
            std::string remote;
            std::uint64_t size = 0;
        };
        std::vector<File> files;
        int skipped = 0;
    };
    ++expanding_;
    const auto bridge = bridge_;
    workers_.emplace_back([bridge, stop = stopping_, sources = std::move(sources), destination] {
        const auto found = std::make_shared<Found>();
        std::error_code ec;
        const auto addFile = [&](const fs::path& file, const std::string& remote) {
            const auto size = fs::file_size(file, ec);
            if (ec)
                ++found->skipped;
            else
                found->files.push_back({file.string(), remote, size});
        };
        for (const auto& source : sources) {
            fs::path root(source);
            if (root.filename().empty()) // "pasta/"
                root = root.parent_path();
            const std::string base = joinRemotePath(destination, root.filename().string());
            if (fs::is_regular_file(root, ec)) {
                addFile(root, base);
                continue;
            }
            if (!fs::is_directory(root, ec)) {
                ++found->skipped;
                continue;
            }
            found->folders.push_back(base);
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (*stop || found->files.size() + found->folders.size() > kMaxExpanded)
                    break;
                const std::string remote = base + "/" + it->path().lexically_relative(root).string();
                const auto status = it->symlink_status(ec);
                if (fs::is_directory(status))
                    found->folders.push_back(remote);
                else if (fs::is_regular_file(status))
                    addFile(it->path(), remote);
                else
                    ++found->skipped;
            }
        }
        bridge->toOwner([found, bridge](RemoteFiles& f) {
            const auto enqueue = [found](RemoteFiles& files) {
                --files.expanding_;
                for (const auto& file : found->files)
                    files.transfers_.add(TransferDirection::Upload, file.local, file.remote, file.size, {});
                if (found->skipped > 0)
                    emit files.notice(
                        tr("Itens que não são arquivos comuns ficaram de fora: %1").arg(found->skipped));
                files.pump();
                if (found->files.empty())
                    files.refresh();
            };
            if (found->folders.empty()) {
                enqueue(f);
                return;
            }
            f.run([found, bridge, enqueue](SftpClient& sftp, SshConnection&) {
                const auto left = std::make_shared<std::size_t>(found->folders.size());
                for (const auto& folder : found->folders)
                    sftp.makePath(folder, [bridge, left, enqueue](const SftpReply&) {
                        if (--*left == 0) // uma pasta que falhou aparece no erro dos arquivos dela
                            bridge->toOwner(enqueue);
                    });
            });
        });
    });
}

void RemoteFiles::enqueueDownload(const SftpEntry& e, const std::string& remote, const std::string& local,
                                  RemoteTransfers::Extra extra) {
    transfers_.add(TransferDirection::Download, remote, local, e.attributes.size, std::move(extra));
    pump();
}

void RemoteFiles::download(const QList<int>& rows, const QUrl& folder) {
    const std::string dir = folder.toLocalFile().toStdString();
    if (dir.empty())
        return;
    for (const int row : rows) {
        const auto* e = entry(row);
        const std::string name = e != nullptr ? zenor::transfer::safeLocalName(e->name) : std::string();
        if (name.empty())
            continue;
        expandDownload(*e, pathOf(*e), (fs::path(dir) / name).string(), false,
                       [this](const QStringList& problems) {
                           if (!problems.isEmpty())
                               emit operationFailed(problems.mid(0, 5).join(QLatin1Char('\n')));
                       });
    }
}

// Um arquivo, ou a pasta inteira. Links dentro de uma pasta não são
// seguidos (ARQ-06), e todo nome passa por safeLocalName.
void RemoteFiles::expandDownload(const SftpEntry& e, const std::string& remote, const std::string& local,
                                 bool dragOut, ExpandDone done) {
    if (!e.attributes.isDirectory()) {
        RemoteTransfers::Extra more;
        more.dragOut = dragOut;
        if (dragOut)
            more.policy = ConflictPolicy::Overwrite;
        enqueueDownload(e, remote, local, more);
        done({});
        return;
    }
    struct Walk {
        struct File {
            SftpEntry entry;
            std::string remote;
            std::string local;
        };
        std::vector<std::string> folders;
        std::vector<File> files;
        QStringList problems;
        int links = 0;
        int pending = 0;
        std::function<void(const std::string&, const std::string&)> enter;
    };
    ++expanding_;
    const auto bridge = bridge_;
    const auto walk = std::make_shared<Walk>();
    run([=](SftpClient& sftp, SshConnection&) {
        const auto finish = [=] {
            walk->enter = nullptr; // desfaz o ciclo
            bridge->toOwner([=](RemoteFiles& f) {
                --f.expanding_;
                QStringList problems = walk->problems;
                for (const auto& folder : walk->folders) {
                    const QString dir = QString::fromStdString(folder);
                    if (!QDir().mkpath(dir)) {
                        problems << tr("Não foi possível criar a pasta %1.").arg(dir);
                        break;
                    }
                }
                for (const auto& file : walk->files) {
                    RemoteTransfers::Extra more;
                    more.dragOut = dragOut;
                    if (dragOut)
                        more.policy = ConflictPolicy::Overwrite;
                    f.transfers_.add(TransferDirection::Download, file.remote, file.local,
                                     file.entry.attributes.size, more);
                }
                if (walk->links > 0)
                    emit f.notice(tr("Links da pasta não foram baixados: %1").arg(walk->links));
                done(problems);
                f.pump();
            });
        };
        walk->enter = [=, &sftp](const std::string& from, const std::string& to) {
            walk->folders.push_back(to);
            ++walk->pending;
            sftp.list(from, [=](const SftpReply& r, const std::vector<SftpEntry>& entries) {
                if (!r.ok())
                    walk->problems << tr("Não foi possível abrir %1: %2").arg(shown(from), statusText(r));
                for (const auto& child : entries) {
                    const std::string name = zenor::transfer::safeLocalName(child.name);
                    if (name.empty() || walk->files.size() + walk->folders.size() > kMaxExpanded)
                        continue;
                    const std::string next = joinRemotePath(from, child.name);
                    if (child.attributes.isDirectory() && walk->enter)
                        walk->enter(next, to + "/" + name);
                    else if (child.attributes.isRegular())
                        walk->files.push_back({child, next, to + "/" + name});
                    else
                        ++walk->links;
                }
                if (--walk->pending == 0)
                    finish();
            });
        };
        const auto start = walk->enter;
        start(remote, local);
    });
}

void RemoteFiles::pump() {
    if (available_) {
        while (const auto id = transfers_.queue.nextToActivate(kParallel)) {
            const auto* item = transfers_.queue.find(*id);
            auto& more = transfers_.extra[*id];
            more.speed = 0;
            more.markTime = 0;
            TransferRequest r;
            r.id = *id;
            r.direction = item->direction;
            const bool up = item->direction == TransferDirection::Upload;
            r.localPath = up ? item->sourcePath : item->destinationPath;
            r.remotePath = up ? item->destinationPath : item->sourcePath;
            r.conflict = more.policy;
            r.checkUnchanged = more.checkUnchanged;
            r.expectedSize = more.expectedSize;
            r.expectedMtime = more.expectedMtime;
            transfers_.notify(*id);
            run([r](SftpClient&, SshConnection& c) {
                if (auto* engine = c.transfers())
                    engine->start(r);
            });
        }
    }
    emit transfers_.countsChanged();
    const bool active = busy() || expanding_ > 0;
    if (wasBusy_ && !active)
        emit idle();
    wasBusy_ = active;
}

void RemoteFiles::onProgress(std::uint64_t id, std::uint64_t done, std::uint64_t) {
    auto& more = transfers_.extra[id];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (more.markTime == 0) {
        more.markTime = now;
        more.markBytes = done;
    } else if (now - more.markTime >= 1000) {
        more.speed = static_cast<double>(done - std::min(done, more.markBytes)) * 1000.0 /
                     static_cast<double>(now - more.markTime);
        more.markTime = now;
        more.markBytes = done;
    }
    transfers_.queue.updateProgress(id, done);
    transfers_.notify(id);
}

QString RemoteFiles::transferError(const TransferResult& r) {
    static const std::map<std::string, const char*> texts = {
        {"permission", QT_TR_NOOP("Sem permissão para gravar ou ler no servidor.")},
        {"no-space", QT_TR_NOOP("Falta espaço em disco.")},
        {"missing", QT_TR_NOOP("O arquivo não existe mais.")},
        {"local-read", QT_TR_NOOP("Não foi possível ler o arquivo neste computador.")},
        {"local-write", QT_TR_NOOP("Não foi possível gravar neste computador.")},
        {"is-directory", QT_TR_NOOP("Já existe uma pasta com esse nome no destino.")},
        {"not-regular", QT_TR_NOOP("Não é um arquivo comum.")},
        {"changed", QT_TR_NOOP("O arquivo mudou durante a transferência.")},
        {"verify", QT_TR_NOOP("O tamanho final não confere. Tente de novo.")},
        {"connection", QT_TR_NOOP("A conexão caiu.")},
    };
    const auto it = texts.find(r.error);
    if (it != texts.end())
        return tr(it->second);
    return r.detail.empty() ? tr("O servidor recusou a operação.") : shown(r.detail);
}

void RemoteFiles::onFinished(const TransferResult& r) {
    const auto* item = transfers_.queue.find(r.id);
    if (item == nullptr)
        return;
    auto& more = transfers_.extra[r.id];
    const bool upload = item->direction == TransferDirection::Upload;
    const QString local = QString::fromStdString(upload ? item->sourcePath : item->destinationPath);
    const auto edited = upload ? edited_.find(local) : edited_.end();
    const bool ofEditor = edited != edited_.end() && edited->second.uploading == r.id;

    switch (r.outcome) {
    case TransferOutcome::Completed:
        transfers_.queue.markCompleted(r.id);
        if (!upload && !more.editPath.isEmpty()) {
            watchEdited(QString::fromStdString(r.finalPath.empty() ? local.toStdString() : r.finalPath),
                        more.editPath, r.size, r.mtime);
        } else if (ofEditor) {
            edited->second.size = r.size;
            edited->second.mtime = r.mtime;
            edited->second.uploading = 0;
            emit notice(tr("%1 foi salvo no servidor.").arg(QFileInfo(local).fileName()));
            if (std::exchange(edited->second.again, false))
                editTimer_.start();
        }
        // A pasta aberta ganhou um arquivo: relê, uma vez por leva.
        if (upload && transfers_.activeCount() == 0)
            refresh();
        break;
    case TransferOutcome::Failed:
        if (r.error == "connection")
            more.interrupted = true;
        transfers_.queue.markFailed(r.id, transferError(r).toStdString());
        if (ofEditor) {
            edited->second.uploading = 0;
            editStamp_.erase(local);
            emit operationFailed(tr("%1 não foi salvo no servidor: %2 Sua versão está em %3.")
                                     .arg(QFileInfo(local).fileName(), transferError(r), local));
        }
        break;
    case TransferOutcome::Skipped:
        more.skipped = true;
        transfers_.queue.cancel(r.id);
        if (ofEditor)
            edited->second.uploading = 0;
        break;
    case TransferOutcome::Canceled:
        transfers_.queue.cancel(r.id);
        if (ofEditor)
            edited->second.uploading = 0;
        break;
    case TransferOutcome::Conflict:
        conflicts_.emplace_back(r, local);
        if (conflicts_.size() == 1)
            askConflict();
        break;
    }
    transfers_.notify(r.id);
    pump();
}

void RemoteFiles::askConflict() {
    if (conflicts_.empty())
        return;
    const auto& [r, local] = conflicts_.front();
    const auto* item = transfers_.queue.find(r.id);
    if (item == nullptr || item->state != TransferState::Active) { // cancelado na espera
        conflicts_.pop_front();
        askConflict();
        return;
    }
    const bool upload = item->direction == TransferDirection::Upload;
    emit conflict({{"id", static_cast<double>(r.id)},
                   {"name", shown(remoteFileName(item->destinationPath))},
                   {"folder", shown(remoteParent(item->destinationPath))},
                   {"upload", upload},
                   {"changed", r.conflictChanged},
                   {"production", upload && session_->production()},
                   {"waiting", static_cast<int>(conflicts_.size()) - 1}});
}

void RemoteFiles::resolveConflict(int policy, bool forAll) {
    if (conflicts_.empty())
        return;
    const auto chosen = static_cast<ConflictPolicy>(std::clamp(policy, 1, 3));
    const auto apply = [this, chosen](std::uint64_t id) {
        auto& more = transfers_.extra[id];
        more.policy = chosen;
        more.checkUnchanged = false;
        if (chosen == ConflictPolicy::Skip) {
            more.skipped = true;
            if (const auto* item = transfers_.queue.find(id))
                if (const auto it = edited_.find(QString::fromStdString(item->sourcePath));
                    it != edited_.end())
                    it->second.uploading = 0;
            transfers_.queue.cancel(id);
        } else if (transfers_.queue.cancel(id)) {
            transfers_.queue.retry(id); // volta para a fila, com a decisão
        }
        transfers_.notify(id);
    };
    if (forAll) {
        for (const auto& c : std::exchange(conflicts_, {}))
            apply(c.first.id);
        for (const auto& item : transfers_.queue.items()) {
            auto& more = transfers_.extra[item.id];
            if (item.state == TransferState::Queued && more.policy == ConflictPolicy::Ask &&
                !more.checkUnchanged)
                more.policy = chosen;
        }
    } else {
        const auto id = conflicts_.front().first.id;
        conflicts_.pop_front();
        apply(id);
        askConflict();
    }
    pump();
}

void RemoteFiles::cancelTransfer(double id) {
    const auto wanted = static_cast<std::uint64_t>(id);
    run([wanted](SftpClient&, SshConnection& c) {
        if (auto* engine = c.transfers())
            engine->cancel(wanted);
    });
    transfers_.extra[wanted].interrupted = false;
    transfers_.queue.cancel(wanted);
    transfers_.notify(wanted);
    pump();
}

void RemoteFiles::cancelAll() {
    std::vector<std::uint64_t> ids;
    for (const auto& item : transfers_.queue.items())
        if (item.state == TransferState::Queued || item.state == TransferState::Active)
            ids.push_back(item.id);
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) // os da fila antes, para nada novo começar
        transfers_.queue.cancel(*it);
    run([ids](SftpClient&, SshConnection& c) {
        if (auto* engine = c.transfers())
            for (const auto id : ids)
                engine->cancel(id);
    });
    conflicts_.clear();
    for (const auto id : ids)
        transfers_.notify(id);
    pump();
}

void RemoteFiles::retryTransfer(double id) {
    const auto wanted = static_cast<std::uint64_t>(id);
    transfers_.extra[wanted].skipped = false;
    if (transfers_.queue.retry(wanted))
        transfers_.notify(wanted);
    pump();
}

void RemoteFiles::retryFailed() {
    std::vector<std::uint64_t> ids;
    for (const auto& item : transfers_.queue.items())
        if (item.state == TransferState::Failed)
            ids.push_back(item.id);
    for (const auto id : ids) {
        transfers_.queue.retry(id);
        transfers_.notify(id);
    }
    pump();
}

void RemoteFiles::clearFinished() {
    transfers_.clearFinished();
}

// --- Edição no programa do sistema (ARQ-05)
// --------------------------------------------------------------------

void RemoteFiles::edit(int row) {
    const auto* e = entry(row);
    if (e == nullptr || e->attributes.isDirectory())
        return;
    const std::string remote = pathOf(*e);
    for (const auto& [local, known] : edited_) {
        if (known.remote.toStdString() == remote) { // já aberto: a mesma cópia
            QDesktopServices::openUrl(QUrl::fromLocalFile(local));
            return;
        }
    }
    const QString dir = cacheFolder(QStringLiteral("edit"));
    const std::string name = zenor::transfer::safeLocalName(e->name);
    if (dir.isEmpty() || name.empty()) {
        emit operationFailed(tr("Não foi possível gravar neste computador."));
        return;
    }
    RemoteTransfers::Extra more;
    more.policy = ConflictPolicy::Overwrite;
    more.editPath = QString::fromStdString(remote);
    enqueueDownload(*e, remote, dir.toStdString() + "/" + name, more);
}

void RemoteFiles::watchEdited(const QString& local, const QString& remote, std::uint64_t size,
                              std::uint32_t mtime) {
    QFile::setPermissions(local, QFile::ReadOwner | QFile::WriteOwner);
    if (runsWhenOpened(local)) {
        QFile::remove(local);
        emit operationFailed(
            tr("%1 é um programa ou pacote, e o Zenor não abre programas vindos do servidor. Use "
               "Baixar se precisar dele.")
                .arg(QFileInfo(local).fileName()));
        return;
    }
    const QFileInfo info(local);
    Edited e;
    e.remote = remote;
    e.size = size;
    e.mtime = mtime;
    edited_[local] = e;
    editStamp_[local] = {info.size(), info.lastModified().toMSecsSinceEpoch()};
    watcher_.addPath(local);
    watcher_.addPath(info.path()); // muitos editores trocam o arquivo por outro
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(local)))
        emit operationFailed(tr("Nenhum programa deste computador abre esse tipo de arquivo. Use Baixar."));
}

void RemoteFiles::checkEdited() {
    for (auto& [local, e] : edited_) {
        const QFileInfo info(local);
        if (!info.exists())
            continue; // no meio da troca do editor
        if (!watcher_.files().contains(local))
            watcher_.addPath(local);
        const std::pair<qint64, qint64> now{info.size(), info.lastModified().toMSecsSinceEpoch()};
        const auto known = editStamp_.find(local);
        if (known != editStamp_.end() && known->second == now)
            continue;
        if (e.uploading != 0) {
            e.again = true;
            continue;
        }
        editStamp_[local] = now;
        RemoteTransfers::Extra more;
        more.checkUnchanged = true;
        more.expectedSize = e.size;
        more.expectedMtime = e.mtime;
        e.uploading = transfers_.add(TransferDirection::Upload, local.toStdString(), e.remote.toStdString(),
                                     static_cast<std::uint64_t>(info.size()), more);
        if (!available_)
            emit notice(tr("%1 será enviado ao reconectar.").arg(info.fileName()));
    }
    pump();
}

// As cópias já salvas no servidor somem com a sessão; uma que não foi
// enviada fica, para a pessoa não perder o que escreveu.
void RemoteFiles::discardEdited() {
    if (!watcher_.files().isEmpty())
        watcher_.removePaths(watcher_.files());
    if (!watcher_.directories().isEmpty())
        watcher_.removePaths(watcher_.directories());
    for (const auto& [local, e] : edited_) {
        const QFileInfo info(local);
        const auto known = editStamp_.find(local);
        const bool sent =
            e.uploading == 0 && known != editStamp_.end() &&
            known->second == std::pair<qint64, qint64>{info.size(), info.lastModified().toMSecsSinceEpoch()};
        if (sent)
            QDir(info.path()).removeRecursively();
    }
    edited_.clear();
}

// --- Arrastar para fora (ARQ-03)
// -----------------------------------------------------------------------------------

// Os arquivos só são baixados quando o destino pede, ao soltar.
class RemoteFilesMime : public QMimeData {
  public:
    RemoteFilesMime(RemoteFiles* files, std::vector<std::pair<SftpEntry, std::string>> entries)
        : files_(files), entries_(std::move(entries)) {}

    [[nodiscard]] QStringList formats() const override {
        return {QStringLiteral("text/uri-list"), QStringLiteral("application/x-zenor-remote")};
    }
    [[nodiscard]] bool hasFormat(const QString& type) const override { return formats().contains(type); }

  protected:
    [[nodiscard]] QVariant retrieveData(const QString& type, QMetaType) const override {
        if (type != QLatin1String("text/uri-list") || !files_)
            return {};
        if (urls_.isEmpty())
            fetch();
        return urls_;
    }

  private:
    void fetch() const {
        const QString dir = cacheFolder(QStringLiteral("drag"));
        if (dir.isEmpty() || busy_)
            return;
        busy_ = true;
        QVariantList urls;
        QEventLoop loop;
        auto* f = files_.data();
        for (const auto& [entry, remote] : entries_) {
            const std::string name = zenor::transfer::safeLocalName(entry.name);
            if (name.empty())
                continue;
            const std::string local = dir.toStdString() + "/" + name;
            f->expandDownload(entry, remote, local, true, [](const QStringList&) {});
            urls << QUrl::fromLocalFile(QString::fromStdString(local));
        }
        const auto finished = [f] {
            if (f->expanding_ > 0)
                return false;
            for (const auto& item : f->transfers_.queue.items())
                if (f->transfers_.extra[item.id].dragOut &&
                    (item.state == TransferState::Active || item.state == TransferState::Queued))
                    return false;
            return true;
        };
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (!files_ || finished())
                loop.quit();
        });
        poll.start(50);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
        busy_ = false;
        if (files_)
            urls_ = urls;
    }

    QPointer<RemoteFiles> files_;
    std::vector<std::pair<SftpEntry, std::string>> entries_;
    mutable QVariantList urls_;
    mutable bool busy_ = false;
};

void RemoteFiles::startDrag(const QList<int>& rows, QObject* source) {
    std::vector<std::pair<SftpEntry, std::string>> entries;
    for (const int row : rows)
        if (const auto* e = entry(row))
            entries.emplace_back(*e, pathOf(*e));
    if (entries.empty())
        return;
    auto* drag = new QDrag(source);
    drag->setMimeData(new RemoteFilesMime(this, std::move(entries)));
    drag->exec(Qt::CopyAction);
}
