#pragma once

#include "SshLink.h"
#include "ssh/SavedItems.h"

#include <QAbstractListModel>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

// Túneis salvos (PRD SSH, TUN-01 a TUN-04): cada um tem a própria conexão e
// funciona sem terminal aberto.
class TunnelManager : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo SshController")

    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY changed)
    // A conexão que está perguntando algo (identidade, senha), ou nulo.
    Q_PROPERTY(SshLink* promptLink READ promptLink NOTIFY promptLinkChanged)

  public:
    // O perfil de uma conexão salva, pronto para conectar; vazio = não existe.
    using Resolver = std::function<std::optional<SshLink::Setup>(const std::string& connection)>;

    enum Roles {
        NameRole = Qt::UserRole + 1,
        ConnectionRole,
        PathRole,
        StateRole, // stopped | connecting | active | waiting | failed
        DetailRole,
        ConnectionsRole,
        TrafficRole,
        ExposedRole,
        StartRole,
    };

    TunnelManager(Resolver resolver, CredentialVault* vault, QObject* parent = nullptr);
    ~TunnelManager() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int activeCount() const;
    [[nodiscard]] SshLink* promptLink() const;

    void startWithApp();
    // Os que começam junto com a sessão desta conexão (TUN-02).
    [[nodiscard]] std::vector<std::pair<QString, zenor::ssh::TunnelSpec>>
    sessionTunnels(const std::string& connection) const;
    void connectionRenamed(const std::string& from, const std::string& to);

    Q_INVOKABLE QVariantMap get(int row) const; // para o editor
    // Grava; row < 0 = novo. Devolve o problema, ou vazio.
    Q_INVOKABLE QString save(int row, const QVariantMap& values);
    Q_INVOKABLE void remove(int row);
    Q_INVOKABLE void start(int row);
    Q_INVOKABLE void stop(int row);
    // O caminho em linguagem simples, enquanto a pessoa preenche (TUN-01).
    Q_INVOKABLE QString describe(const QVariantMap& values) const;

  signals:
    void changed();
    void promptLinkChanged();
    void failed(const QString& message);

  private:
    struct Row {
        zenor::ssh::SavedTunnel tunnel;
        quint64 id = 0;
        std::unique_ptr<SshLink> link;
        zenor::ssh::TunnelStatus status;
        std::unique_ptr<QTimer> retry;
        int attempts = 0;
        // Já funcionou desde que foi iniciado: uma queda merece nova tentativa.
        bool worked = false;
        QString error;
    };

    [[nodiscard]] static zenor::ssh::TunnelSpec specOf(const zenor::ssh::SavedTunnel& t);
    [[nodiscard]] static zenor::ssh::SavedTunnel fromMap(const QVariantMap& values);
    [[nodiscard]] QString stateOf(const Row& row) const;
    [[nodiscard]] Row* byId(quint64 id);
    void rowChanged(quint64 id);
    void open(Row& row);
    void onClosed(quint64 id, bool wasError);
    bool store();

    Resolver resolver_;
    CredentialVault* vault_;
    std::vector<std::unique_ptr<Row>> rows_;
    quint64 nextId_ = 1;
};
