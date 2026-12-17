#include "ConnectionListModel.h"

#include <QLocale>

#include <algorithm>

ConnectionListModel::ConnectionListModel(QObject* parent) : QAbstractListModel(parent) {}

int ConnectionListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

const ConnectionListModel::Item* ConnectionListModel::itemAt(int row) const {
    if (row < 0 || row >= count())
        return nullptr;
    return &all_[static_cast<std::size_t>(visible_[static_cast<std::size_t>(row)])];
}

QString ConnectionListModel::sectionOf(const Item& item) const {
    if (!item.favorite)
        return tr("Recentes");
    if (item.group.isEmpty())
        return tr("Favoritas");
    // "Clientes/Norte": grupo dentro de grupo (PRD SSH, LST-01).
    return item.ssh ? QString(item.group).replace(QLatin1Char('/'), QStringLiteral(" › ")) : item.group;
}

QString ConnectionListModel::relativeTime(const QDateTime& when, const QDateTime& now) {
    if (!when.isValid())
        return {};
    const QLocale locale;
    const qint64 days = when.date().daysTo(now.date());
    if (days == 0)
        return tr("hoje às %1").arg(locale.toString(when.time(), QLocale::ShortFormat));
    if (days == 1)
        return tr("ontem");
    return locale.toString(when.date(), QLocale::ShortFormat);
}

QVariant ConnectionListModel::data(const QModelIndex& index, int role) const {
    const Item* item = itemAt(index.row());
    if (item == nullptr || index.column() != 0)
        return {};
    switch (role) {
    case KindRole:
        return item->favorite ? QStringLiteral("favorite") : QStringLiteral("recent");
    case NameRole:
        return item->name;
    case GroupRole:
        return item->group;
    case AddressRole:
        return item->address;
    case UsernameRole:
        return item->username;
    case SectionRole:
        return sectionOf(*item);
    case SourceRowRole:
        return item->sourceRow;
    case GatewayRole:
        return item->gateway;
    case SavedPasswordRole:
        return item->savedPassword;
    case LastUsedTextRole:
        return relativeTime(item->lastUsed, QDateTime::currentDateTime());
    case LastErrorRole:
        return item->lastError;
    case ProtocolRole:
        return item->ssh ? QStringLiteral("ssh") : QStringLiteral("rdp");
    case ProductionRole:
        return item->production;
    case ColorRole:
        return item->color;
    case TargetRole:
        return QString::fromStdString(item->target);
    default:
        return {};
    }
}

QHash<int, QByteArray> ConnectionListModel::roleNames() const {
    return {
        {KindRole, "kind"},
        {NameRole, "name"},
        {GroupRole, "group"},
        {AddressRole, "address"},
        {UsernameRole, "username"},
        {SectionRole, "section"},
        {SourceRowRole, "sourceRow"},
        {GatewayRole, "gateway"},
        {SavedPasswordRole, "savedPassword"},
        {LastUsedTextRole, "lastUsedText"},
        {LastErrorRole, "lastError"},
        {ProtocolRole, "protocol"},
        {ProductionRole, "production"},
        {ColorRole, "color"},
        {TargetRole, "target"},
    };
}

void ConnectionListModel::setFilter(const QString& filter) {
    const QString f = filter.trimmed();
    if (f == filter_)
        return;
    filter_ = f;
    beginResetModel();
    rebuildVisible();
    endResetModel();
    emit filterChanged();
    emit countsChanged();
}

void ConnectionListModel::setProtocol(const QString& protocol) {
    if (protocol == protocol_)
        return;
    protocol_ = protocol;
    beginResetModel();
    rebuildVisible();
    endResetModel();
    emit filterChanged();
    emit countsChanged();
}

bool ConnectionListModel::hasBothProtocols() const {
    const auto ssh = std::count_if(all_.begin(), all_.end(), [](const Item& i) { return i.ssh; });
    return ssh > 0 && ssh < static_cast<std::ptrdiff_t>(all_.size());
}

int ConnectionListModel::favoriteCount() const {
    int n = 0;
    for (const auto& item : all_)
        n += item.favorite ? 1 : 0;
    return n;
}

void ConnectionListModel::setItems(std::vector<Item> items) {
    beginResetModel();
    all_ = std::move(items);
    rebuildVisible();
    endResetModel();
    emit countsChanged();
}

void ConnectionListModel::updateSavedPasswords(const std::function<bool(const std::string& target)>& saved) {
    for (auto& item : all_)
        item.savedPassword = saved(item.target);
    if (count() > 0)
        emit dataChanged(index(0), index(count() - 1), {SavedPasswordRole});
}

void ConnectionListModel::rebuildVisible() {
    visible_.clear();
    for (std::size_t i = 0; i < all_.size(); ++i) {
        const Item& item = all_[i];
        const bool matches = filter_.isEmpty() || item.name.contains(filter_, Qt::CaseInsensitive) ||
                             item.address.contains(filter_, Qt::CaseInsensitive) ||
                             item.username.contains(filter_, Qt::CaseInsensitive) ||
                             item.group.contains(filter_, Qt::CaseInsensitive);
        const bool wanted = protocol_.isEmpty() || (protocol_ == QLatin1String("ssh")) == item.ssh;
        if (matches && wanted)
            visible_.push_back(static_cast<int>(i));
    }
}

QVariantMap ConnectionListModel::get(int row) const {
    QVariantMap m;
    const Item* item = itemAt(row);
    if (item == nullptr)
        return m;
    const auto roles = roleNames();
    for (auto it = roles.cbegin(); it != roles.cend(); ++it)
        m.insert(QString::fromLatin1(it.value()), data(index(row), it.key()));
    return m;
}

int ConnectionListModel::singleMatch() const {
    return count() == 1 ? 0 : -1;
}
