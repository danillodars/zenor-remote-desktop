#pragma once

#include "SshLink.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

// Executar em um grupo (PRD SSH, ABA-10): um comando em vários servidores,
// cada um num canal próprio, sem terminal e sem perguntas. Identidade
// desconhecida ou trocada é falha; nunca é aceita em lote.
class GroupRunner : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo SshController")

    Q_PROPERTY(bool running READ running NOTIFY progressChanged)
    Q_PROPERTY(int total READ count NOTIFY progressChanged)
    Q_PROPERTY(int finished READ finished NOTIFY progressChanged)
    Q_PROPERTY(int failed READ failed NOTIFY progressChanged)
    Q_PROPERTY(QString command READ command NOTIFY progressChanged)
    // Respostas iguais juntas: [{count, names[], ok, output}]
    Q_PROPERTY(QVariantList answers READ answers NOTIFY progressChanged)

  public:
    using Resolver = std::function<std::optional<SshLink::Setup>(const std::string& connection)>;
    enum Roles {
        NameRole = Qt::UserRole + 1,
        StateRole, // waiting | running | ok | failed | unreachable | timeout | canceled
        StatusTextRole,
        DurationRole,
        OutputRole,
    };

    GroupRunner(Resolver resolver, CredentialVault* vault, QObject* parent = nullptr);
    ~GroupRunner() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }
    [[nodiscard]] bool running() const { return finished() < count(); }
    [[nodiscard]] int finished() const;
    [[nodiscard]] int failed() const;
    [[nodiscard]] QString command() const { return command_; }
    [[nodiscard]] QVariantList answers() const;

    Q_INVOKABLE void run(const QStringList& connections, const QString& command, int limit,
                         int timeoutSeconds);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void retryFailed();
    Q_INVOKABLE void clear();

  signals:
    void progressChanged();

  private:
    enum class State { Waiting, Running, Ok, Failed, Unreachable, Timeout, Canceled };
    struct Row {
        std::string name;
        State state = State::Waiting;
        int status = 0;
        qint64 durationMs = 0;
        std::shared_ptr<std::string> output;
        QString problem;
        std::unique_ptr<SshLink> link;
        std::unique_ptr<QTimer> timeout;
        QElapsedTimer clock;
    };

    void pump();
    void start(std::size_t row);
    void finish(std::size_t row, State state, int status, const QString& problem);
    void changed(std::size_t row);
    [[nodiscard]] static QString outputText(const Row& row);

    Resolver resolver_;
    CredentialVault* vault_;
    QString command_;
    int limit_ = 10;
    int timeoutSeconds_ = 60;
    quint64 run_ = 0; // respostas de uma execução anterior são ignoradas
    std::vector<std::unique_ptr<Row>> rows_;
};
