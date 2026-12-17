#pragma once

#include "core/ProfileStore.h"

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include <vector>

// Lista de conexões salvas (favoritos/grupos) para o QML.
class ProfilesModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo AppController")

  public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        GroupRole,
        HostRole,
        PortRole,
        UsernameRole,
        AddressRole,
    };

    explicit ProfilesModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE QVariantMap get(int row) const;

    zenor::core::ProfileStore& store() { return store_; }
    [[nodiscard]] const std::vector<zenor::core::ProfileStore::Saved>& items() const { return items_; }

  private:
    zenor::core::ProfileStore store_;
    std::vector<zenor::core::ProfileStore::Saved> items_;
};
