#include "ProfilesModel.h"

#include "ConnectionOptions.h"
#include "core/RdpFileMapper.h"

#include <algorithm>

ProfilesModel::ProfilesModel(QObject* parent) : QAbstractListModel(parent) {
    refresh();
}

int ProfilesModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(items_.size());
}

QVariant ProfilesModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount())
        return {};
    const auto& profile = items_[static_cast<std::size_t>(index.row())].profile;
    switch (role) {
    case NameRole:
        return QString::fromStdString(profile.name);
    case GroupRole:
        return QString::fromStdString(profile.group);
    case HostRole:
        return QString::fromStdString(profile.host);
    case PortRole:
        return profile.port;
    case UsernameRole:
        return QString::fromStdString(profile.username);
    case AddressRole:
        return QString::fromStdString(zenor::core::RdpFileMapper::formatAddress(profile.host, profile.port));
    default:
        return {};
    }
}

QHash<int, QByteArray> ProfilesModel::roleNames() const {
    return {
        {NameRole, "name"}, {GroupRole, "group"},       {HostRole, "host"},
        {PortRole, "port"}, {UsernameRole, "username"}, {AddressRole, "address"},
    };
}

void ProfilesModel::refresh() {
    beginResetModel();
    items_ = store_.listAll();
    std::sort(items_.begin(), items_.end(), [](const auto& a, const auto& b) {
        if (a.profile.group != b.profile.group)
            return a.profile.group < b.profile.group;
        return a.profile.name < b.profile.name;
    });
    endResetModel();
}

QVariantMap ProfilesModel::get(int row) const {
    if (row < 0 || row >= rowCount())
        return {};
    return ConnectionOptions::toMap(items_[static_cast<std::size_t>(row)].profile);
}
