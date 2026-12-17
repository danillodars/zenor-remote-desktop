#include "TransferManager.h"

#include "transfer/PathSafety.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSet>

using zenor::transfer::TransferState;

namespace {
QString stateName(TransferState state) {
    switch (state) {
    case TransferState::Queued:
        return QStringLiteral("queued");
    case TransferState::Active:
        return QStringLiteral("active");
    case TransferState::Paused:
        return QStringLiteral("paused");
    case TransferState::Completed:
        return QStringLiteral("completed");
    case TransferState::Failed:
        return QStringLiteral("failed");
    case TransferState::Canceled:
        return QStringLiteral("canceled");
    }
    return {};
}
} // namespace

TransferManager::TransferManager(QString destinationDirectory, QObject* parent)
    : QAbstractListModel(parent), destinationDir_(std::move(destinationDirectory)) {
    QDir().mkpath(destinationDir_);
}

TransferManager::~TransferManager() {
    cancelRequested_.store(~0ULL); // sinaliza cancelamento para qualquer cópia ativa
    if (worker_.joinable())
        worker_.join();
}

int TransferManager::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : totalCount();
}

QVariant TransferManager::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= totalCount())
        return {};
    const auto& item = queue_.items()[static_cast<std::size_t>(index.row())];
    switch (role) {
    case IdRole:
        return static_cast<double>(item.id);
    case FileNameRole:
        return QFileInfo(QString::fromStdString(item.sourcePath)).fileName();
    case DestinationRole:
        return QString::fromStdString(item.destinationPath);
    case ProgressRole:
        return item.progress();
    case StateRole:
        return stateName(item.state);
    case ErrorRole:
        return QString::fromStdString(item.error);
    default:
        return {};
    }
}

QHash<int, QByteArray> TransferManager::roleNames() const {
    return {
        {IdRole, "transferId"},     {FileNameRole, "fileName"}, {DestinationRole, "destination"},
        {ProgressRole, "progress"}, {StateRole, "state"},       {ErrorRole, "error"},
    };
}

int TransferManager::activeCount() const {
    int count = 0;
    for (const auto& item : queue_.items())
        if (item.state == TransferState::Active || item.state == TransferState::Queued)
            ++count;
    return count;
}

void TransferManager::enqueueFiles(const QList<QUrl>& sources) {
    QStringList skipped;
    // Destinos já prometidos a itens da fila, que ainda não estão no disco
    // (inclusive os que falharam ou foram cancelados: podem ser repetidos),
    // e a pasta ou o arquivo de primeiro nível de cada um.
    QSet<QString> reserved;
    const auto reserve = [&](const QString& destination) {
        reserved.insert(destination);
        const auto slash = destination.indexOf(QLatin1Char('/'), destinationDir_.size() + 1);
        if (slash > 0)
            reserved.insert(destination.left(slash));
    };
    for (const auto& item : queue_.items())
        if (item.state != TransferState::Completed)
            reserve(QString::fromStdString(item.destinationPath));
    const auto enqueueOne = [&](const QFileInfo& info, const QString& destination) {
        if (!zenor::transfer::isLexicallyWithin(destinationDir_.toStdString(), destination.toStdString())) {
            skipped << info.fileName();
            return;
        }
        beginInsertRows({}, totalCount(), totalCount());
        queue_.enqueue(zenor::transfer::TransferDirection::Upload, info.absoluteFilePath().toStdString(),
                       destination.toStdString(), static_cast<quint64>(info.size()));
        endInsertRows();
        reserve(destination);
    };
    const auto uniqueName = [&reserved](const QString& dir, const QString& name) {
        const std::string safe = zenor::transfer::sanitizeRemoteName(name.toStdString());
        return QString::fromStdString(zenor::transfer::nextAvailableName(safe, [&](const std::string& n) {
            const QString path = dir + "/" + QString::fromStdString(n);
            return reserved.contains(path) || QFileInfo::exists(path);
        }));
    };

    for (const QUrl& url : sources) {
        if (!url.isLocalFile())
            continue;
        const QFileInfo info(url.toLocalFile());
        if (!info.exists()) {
            skipped << info.fileName();
            continue;
        }
        if (info.isFile()) {
            enqueueOne(info, destinationDir_ + "/" + uniqueName(destinationDir_, info.fileName()));
            continue;
        }
        if (!info.isDir() || info.isSymLink()) {
            skipped << info.fileName();
            continue;
        }
        // Pasta: copiada inteira, sem seguir links simbólicos (que poderiam
        // levar para fora dela), com cada nome saneado.
        const QString rootName = uniqueName(destinationDir_, info.fileName());
        const QDir sourceRoot(info.absoluteFilePath());
        QDirIterator it(info.absoluteFilePath(), QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo file(it.next());
            if (file.isSymLink()) {
                skipped << file.fileName();
                continue;
            }
            QStringList parts = sourceRoot.relativeFilePath(file.absoluteFilePath()).split('/');
            for (auto& part : parts)
                part = QString::fromStdString(zenor::transfer::sanitizeRemoteName(part.toStdString()));
            // Dois nomes diferentes podem ficar iguais depois de saneados.
            const QString name = parts.takeLast();
            const QString dir = QStringList({destinationDir_, rootName}).join('/') +
                                (parts.isEmpty() ? QString() : "/" + parts.join('/'));
            enqueueOne(file, dir + "/" + uniqueName(dir, name));
        }
    }
    if (!skipped.isEmpty())
        emit itemsSkipped(skipped);
    emit countsChanged();
    pump();
}

void TransferManager::pump() {
    if (workerBusy_)
        return;
    const auto next = queue_.nextToActivate(1);
    if (!next.has_value()) {
        if (activeCount() == 0)
            emit batchCompleted();
        return;
    }
    const auto* item = queue_.find(*next);
    workerBusy_ = true;
    notifyRow(*next);
    if (worker_.joinable())
        worker_.join();
    cancelRequested_.store(0);
    worker_ = std::thread(&TransferManager::copyWorker, this, *next, QString::fromStdString(item->sourcePath),
                          QString::fromStdString(item->destinationPath));
}

// Thread do worker: copia em blocos, reporta progresso e checa cancelamento.
void TransferManager::copyWorker(quint64 id, QString source, QString destination) {
    const auto report = [this, id](quint64 done, bool finished, const QString& error) {
        QMetaObject::invokeMethod(
            this, [this, id, done, finished, error] { onWorkerEvent(id, done, finished, error); },
            Qt::QueuedConnection);
    };

    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        report(0, true, tr("Não foi possível ler o arquivo de origem."));
        return;
    }
    QDir().mkpath(QFileInfo(destination).absolutePath());
    const QString tmpPath = destination + QStringLiteral(".zenorpart");
    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        report(0, true, tr("Não foi possível gravar na pasta de transferência."));
        return;
    }

    const quint64 expected = static_cast<quint64>(in.size());
    quint64 done = 0;
    constexpr qint64 kChunk = 1 << 20; // 1 MiB
    while (!in.atEnd()) {
        const quint64 cancelId = cancelRequested_.load();
        if (cancelId == id || cancelId == ~0ULL) {
            out.close();
            QFile::remove(tmpPath);
            report(done, true, QString()); // estado Canceled já foi aplicado na GUI
            return;
        }
        const QByteArray chunk = in.read(kChunk);
        if (chunk.isEmpty() && !in.atEnd()) {
            out.close();
            QFile::remove(tmpPath);
            report(done, true, tr("Falha de leitura durante a cópia."));
            return;
        }
        if (out.write(chunk) != chunk.size()) {
            out.close();
            QFile::remove(tmpPath);
            report(done, true, tr("Falha de gravação (disco cheio?)."));
            return;
        }
        done += static_cast<quint64>(chunk.size());
        report(done, false, QString());
    }
    out.close();

    // Integridade: tamanho gravado deve bater com a origem (plano §4.4).
    if (static_cast<quint64>(QFileInfo(tmpPath).size()) != expected) {
        QFile::remove(tmpPath);
        report(done, true, tr("Verificação de integridade falhou (tamanhos diferem)."));
        return;
    }
    QFile::remove(destination); // nome desconflitado em enqueueFiles; remove resto anterior
    if (!QFile::rename(tmpPath, destination)) {
        QFile::remove(tmpPath);
        report(done, true, tr("Não foi possível finalizar o arquivo no destino."));
        return;
    }
    report(expected, true, QString());
}

void TransferManager::onWorkerEvent(quint64 id, quint64 done, bool finished, const QString& error) {
    const auto* item = queue_.find(id);
    if (!finished) {
        if (item != nullptr) {
            queue_.updateProgress(id, done);
            notifyRow(id);
        }
        return;
    }
    // O worker está livre mesmo se o item já saiu da lista (cancelado e
    // limpo antes de a cópia parar): a fila continua.
    workerBusy_ = false;
    if (item != nullptr && item->state == TransferState::Active) {
        if (!error.isEmpty())
            queue_.markFailed(id, error.toStdString());
        else if (cancelRequested_.load() == id)
            queue_.cancel(id);
        else
            queue_.markCompleted(id);
    }
    notifyRow(id);
    emit countsChanged();
    pump();
}

void TransferManager::cancel(double id) {
    const auto realId = static_cast<quint64>(id);
    const auto* item = queue_.find(realId);
    if (item == nullptr)
        return;
    if (item->state == TransferState::Active) {
        cancelRequested_.store(realId); // worker aborta e remove o parcial
        queue_.cancel(realId);
    } else {
        queue_.cancel(realId);
    }
    notifyRow(realId);
    emit countsChanged();
}

void TransferManager::retry(double id) {
    if (queue_.retry(static_cast<quint64>(id))) {
        notifyRow(static_cast<quint64>(id));
        emit countsChanged();
        pump();
    }
}

void TransferManager::clearFinished() {
    beginResetModel();
    queue_.clearFinished();
    endResetModel();
    emit countsChanged();
}

int TransferManager::rowOf(quint64 id) const {
    const auto& items = queue_.items();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].id == id)
            return static_cast<int>(i);
    return -1;
}

void TransferManager::notifyRow(quint64 id) {
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}
