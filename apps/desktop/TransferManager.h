#pragma once

#include "transfer/TransferQueue.h"

#include <QAbstractListModel>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <thread>

// Fila de transferências visível na UI (plano §4.4): progresso, cancelar,
// repetir e resolução de conflitos por renomeação. Nesta fase executa cópias
// locais para a pasta de transferência compartilhada (fallback explícito de
// drag-and-drop); a entrega ao Windows acontece pela unidade "Zenor".
//
// Threading: o modelo e a TransferQueue vivem na thread da GUI; um worker
// copia em blocos e reporta progresso via chamadas enfileiradas.
class TransferManager : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo SessionViewModel")

    Q_PROPERTY(int activeCount READ activeCount NOTIFY countsChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countsChanged)
    Q_PROPERTY(QString destinationDirectory READ destinationDirectory CONSTANT)

  public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        FileNameRole,
        DestinationRole,
        ProgressRole,
        StateRole, // string: queued/active/paused/completed/failed/canceled
        ErrorRole,
    };

    explicit TransferManager(QString destinationDirectory, QObject* parent = nullptr);
    ~TransferManager() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int activeCount() const;
    [[nodiscard]] int totalCount() const { return static_cast<int>(queue_.items().size()); }
    [[nodiscard]] QString destinationDirectory() const { return destinationDir_; }

    Q_INVOKABLE void enqueueFiles(const QList<QUrl>& sources);
    Q_INVOKABLE void cancel(double id);
    Q_INVOKABLE void retry(double id);
    Q_INVOKABLE void clearFinished();

  signals:
    void countsChanged();
    void itemsSkipped(const QStringList& names); // links simbólicos, inexistentes...
    void batchCompleted();                       // todas as transferências do momento concluídas

  private:
    void pump(); // ativa o próximo item e dispara o worker
    void copyWorker(quint64 id, QString source, QString destination);
    void onWorkerEvent(quint64 id, quint64 done, bool finished, const QString& error);
    [[nodiscard]] int rowOf(quint64 id) const;
    void notifyRow(quint64 id);

    zenor::transfer::TransferQueue queue_;
    QString destinationDir_;
    std::thread worker_;
    std::atomic<quint64> cancelRequested_{0};
    bool workerBusy_ = false;
};
