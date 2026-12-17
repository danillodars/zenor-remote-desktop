#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <string>
#include <vector>

// Lista da tela inicial (PRD do redesenho, INI-02 a INI-04): as conexões
// favoritas (salvas pelo Zenor, com grupos) e as recentes (histórico do
// campo Computador), numa lista só, filtrada pelo texto digitado.
// Recentes cujo endereço já é de uma favorita não se repetem.
class ConnectionListModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo AppController")

    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    // Só um tipo: "" = todos, "rdp" ou "ssh" (PRD SSH, LST-01).
    Q_PROPERTY(QString protocol READ protocol WRITE setProtocol NOTIFY filterChanged)
    Q_PROPERTY(bool hasBothProtocols READ hasBothProtocols NOTIFY countsChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countsChanged)
    Q_PROPERTY(int favoriteCount READ favoriteCount NOTIFY countsChanged)
    Q_PROPERTY(int count READ count NOTIFY countsChanged)

  public:
    enum Roles {
        KindRole = Qt::UserRole + 1, // "favorite" | "recent"
        NameRole,
        GroupRole,
        AddressRole,
        UsernameRole,
        SectionRole,
        SourceRowRole, // linha no ProfilesModel (favorita) ou no histórico (recente)
        GatewayRole,
        SavedPasswordRole,
        LastUsedTextRole,
        LastErrorRole,
        ProtocolRole,   // "rdp" | "ssh"
        ProductionRole, // SSH marcada como produção (PRD SSH, LST-11)
        ColorRole,
        TargetRole, // endereço completo: "ssh://maria@servidor01" nas recentes de SSH
    };

    struct Item {
        bool favorite = false;
        QString name;
        QString group;
        QString address;
        QString username;
        int sourceRow = -1;
        bool gateway = false;
        std::string target; // chave no cofre de senhas
        bool savedPassword = false;
        QDateTime lastUsed;
        QString lastError;
        bool ssh = false; // sourceRow aponta para as conexões SSH
        bool production = false;
        QString color;
    };

    explicit ConnectionListModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] QString filter() const { return filter_; }
    void setFilter(const QString& filter);
    [[nodiscard]] QString protocol() const { return protocol_; }
    void setProtocol(const QString& protocol);
    [[nodiscard]] bool hasBothProtocols() const;
    [[nodiscard]] int totalCount() const { return static_cast<int>(all_.size()); }
    [[nodiscard]] int favoriteCount() const;
    [[nodiscard]] int count() const { return static_cast<int>(visible_.size()); }

    // Troca o conteúdo (favoritas primeiro, já ordenadas, depois recentes).
    void setItems(std::vector<Item> items);
    // Só o ícone de senha salva, sem refazer a lista (seleção e rolagem ficam).
    void updateSavedPasswords(const std::function<bool(const std::string& target)>& saved);
    [[nodiscard]] const Item* itemAt(int row) const;

    Q_INVOKABLE QVariantMap get(int row) const;
    // A única linha que sobrou no filtro, ou -1.
    Q_INVOKABLE int singleMatch() const;

    // "hoje às 14:05", "ontem", ou a data (exposto para testes).
    static QString relativeTime(const QDateTime& when, const QDateTime& now);

  signals:
    void filterChanged();
    void countsChanged();

  private:
    void rebuildVisible();
    [[nodiscard]] QString sectionOf(const Item& item) const;

    std::vector<Item> all_;
    std::vector<int> visible_;
    QString filter_;
    QString protocol_;
};
