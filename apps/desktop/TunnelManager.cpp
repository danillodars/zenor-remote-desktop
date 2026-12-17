#include "TunnelManager.h"

#include "core/ReconnectPolicy.h"

#include <QLocale>
#include <QRandomGenerator>

#include <algorithm>
#include <chrono>

using namespace zenor::ssh;

TunnelManager::TunnelManager(Resolver resolver, CredentialVault* vault, QObject* parent)
    : QAbstractListModel(parent), resolver_(std::move(resolver)), vault_(vault) {
    for (auto& t : loadTunnels()) {
        auto row = std::make_unique<Row>();
        row->tunnel = std::move(t);
        row->id = nextId_++;
        rows_.push_back(std::move(row));
    }
}

TunnelManager::~TunnelManager() = default;

int TunnelManager::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> TunnelManager::roleNames() const {
    return {{NameRole, "name"},       {ConnectionRole, "connection"}, {PathRole, "path"},
            {StateRole, "state"},     {DetailRole, "detail"},         {ConnectionsRole, "connections"},
            {TrafficRole, "traffic"}, {ExposedRole, "exposed"},       {StartRole, "start"}};
}

QVariant TunnelManager::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= count())
        return {};
    const auto& r = *rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case NameRole:
        return QString::fromStdString(r.tunnel.name);
    case ConnectionRole:
        return QString::fromStdString(r.tunnel.connection);
    case PathRole:
        return SshLink::tunnelPath(specOf(r.tunnel), QString::fromStdString(r.tunnel.connection),
                                   r.status.boundPort);
    case StateRole:
        return stateOf(r);
    case DetailRole:
        return r.error;
    case ConnectionsRole:
        return r.status.connections;
    case TrafficRole:
        return QLocale().formattedDataSize(static_cast<qint64>(r.status.bytesIn + r.status.bytesOut), 1);
    case ExposedRole:
        return r.tunnel.exposed();
    case StartRole:
        return static_cast<int>(r.tunnel.start);
    default:
        return {};
    }
}

QString TunnelManager::stateOf(const Row& r) const {
    if (r.status.active)
        return QStringLiteral("active");
    if (r.retry)
        return QStringLiteral("waiting");
    if (r.link && r.error.isEmpty())
        return QStringLiteral("connecting");
    return r.error.isEmpty() ? QStringLiteral("stopped") : QStringLiteral("failed");
}

int TunnelManager::activeCount() const {
    return static_cast<int>(
        std::count_if(rows_.begin(), rows_.end(), [](const auto& r) { return r->status.active; }));
}

SshLink* TunnelManager::promptLink() const {
    for (const auto& r : rows_)
        if (r->link && r->link->hasPrompt())
            return r->link.get();
    return nullptr;
}

TunnelManager::Row* TunnelManager::byId(quint64 id) {
    for (const auto& r : rows_)
        if (r->id == id)
            return r.get();
    return nullptr;
}

void TunnelManager::rowChanged(quint64 id) {
    for (int i = 0; i < count(); ++i)
        if (rows_[static_cast<std::size_t>(i)]->id == id)
            emit dataChanged(index(i), index(i));
    emit changed();
}

TunnelSpec TunnelManager::specOf(const SavedTunnel& t) {
    TunnelSpec s;
    s.id = 1;
    s.kind = static_cast<TunnelKind>(std::clamp(t.kind, 0, 2));
    s.bindAddress = t.bindAddress;
    s.listenPort = t.listenPort;
    s.targetHost = t.targetHost;
    s.targetPort = t.targetPort;
    return s;
}

SavedTunnel TunnelManager::fromMap(const QVariantMap& v) {
    const auto port = [&](const char* key) {
        const int n = v.value(QLatin1String(key)).toInt();
        return static_cast<std::uint16_t>(n > 0 && n <= 65535 ? n : 0);
    };
    SavedTunnel t;
    t.name = v.value("name").toString().trimmed().toStdString();
    t.connection = v.value("connection").toString().toStdString();
    t.kind = std::clamp(v.value("kind").toInt(), 0, 2);
    t.bindAddress = v.value("bindAddress", "127.0.0.1").toString().trimmed().toStdString();
    t.listenPort = port("listenPort");
    if (t.kind != 2) {
        t.targetHost = v.value("targetHost").toString().trimmed().toStdString();
        t.targetPort = port("targetPort");
    }
    t.start = static_cast<TunnelStart>(std::clamp(v.value("start").toInt(), 0, 2));
    t.autoReconnect = v.value("autoReconnect", true).toBool();
    return t;
}

QVariantMap TunnelManager::get(int row) const {
    const SavedTunnel t =
        row >= 0 && row < count() ? rows_[static_cast<std::size_t>(row)]->tunnel : SavedTunnel{};
    return {{"name", QString::fromStdString(t.name)},
            {"connection", QString::fromStdString(t.connection)},
            {"kind", t.kind},
            {"bindAddress", QString::fromStdString(t.bindAddress)},
            {"listenPort", t.listenPort},
            {"targetHost", QString::fromStdString(t.targetHost)},
            {"targetPort", t.targetPort},
            {"start", static_cast<int>(t.start)},
            {"autoReconnect", t.autoReconnect},
            {"exposed", t.exposed()}};
}

QString TunnelManager::describe(const QVariantMap& values) const {
    const auto t = fromMap(values);
    if (t.connection.empty() || (t.kind != 2 && (t.targetHost.empty() || t.targetPort == 0)))
        return {};
    return SshLink::tunnelPath(specOf(t), QString::fromStdString(t.connection));
}

bool TunnelManager::store() {
    std::vector<SavedTunnel> all;
    for (const auto& r : rows_)
        all.push_back(r->tunnel);
    return saveTunnels(all);
}

QString TunnelManager::save(int row, const QVariantMap& values) {
    auto t = fromMap(values);
    if (t.name.empty())
        t.name = SshLink::tunnelPath(specOf(t), QString::fromStdString(t.connection)).left(80).toStdString();
    const std::string problem = t.problem();
    if (problem == "name")
        return tr("Escolha outro nome para o túnel.");
    if (problem == "connection")
        return tr("Escolha por qual servidor o túnel passa.");
    if (problem == "listen-port")
        return tr("Informe a porta que o servidor vai abrir.");
    if (problem == "bind")
        return tr("O endereço em que o túnel escuta não é válido.");
    if (problem == "target")
        return tr("Informe o computador e a porta de destino.");
    for (int i = 0; i < count(); ++i)
        if (i != row && rows_[static_cast<std::size_t>(i)]->tunnel.name == t.name)
            return tr("Já existe um túnel com esse nome.");
    if (row < 0 || row >= count()) {
        auto created = std::make_unique<Row>();
        created->id = nextId_++;
        beginInsertRows({}, count(), count());
        rows_.push_back(std::move(created));
        endInsertRows();
        row = count() - 1;
    } else {
        stop(row);
    }
    auto& r = *rows_[static_cast<std::size_t>(row)];
    r.tunnel = t;
    r.error.clear();
    rowChanged(r.id);
    return store() ? QString() : tr("Não foi possível gravar o arquivo.");
}

void TunnelManager::remove(int row) {
    if (row < 0 || row >= count())
        return;
    stop(row);
    beginRemoveRows({}, row, row);
    rows_.erase(rows_.begin() + row);
    endRemoveRows();
    store();
    emit changed();
}

std::vector<std::pair<QString, TunnelSpec>>
TunnelManager::sessionTunnels(const std::string& connection) const {
    std::vector<std::pair<QString, TunnelSpec>> out;
    for (const auto& r : rows_)
        if (r->tunnel.start == TunnelStart::WithSession && r->tunnel.connection == connection &&
            !connection.empty())
            out.emplace_back(QString::fromStdString(r->tunnel.name), specOf(r->tunnel));
    return out;
}

void TunnelManager::connectionRenamed(const std::string& from, const std::string& to) {
    bool any = false;
    for (const auto& r : rows_)
        if (r->tunnel.connection == from) {
            r->tunnel.connection = to;
            any = true;
            rowChanged(r->id);
        }
    if (any)
        store();
}

void TunnelManager::startWithApp() {
    for (int i = 0; i < count(); ++i)
        if (rows_[static_cast<std::size_t>(i)]->tunnel.start == TunnelStart::WithApp)
            start(i);
}

void TunnelManager::start(int row) {
    if (row < 0 || row >= count())
        return;
    auto& r = *rows_[static_cast<std::size_t>(row)];
    if (r.link)
        return;
    r.attempts = 0;
    r.worked = false;
    r.error.clear();
    const auto setup = resolver_(r.tunnel.connection);
    if (!setup) {
        r.error = tr("A conexão %1 não existe mais.").arg(QString::fromStdString(r.tunnel.connection));
        rowChanged(r.id);
        emit failed(r.error);
        return;
    }
    r.link = std::make_unique<SshLink>();
    r.link->configure(*setup, vault_);
    const auto id = r.id;
    auto* link = r.link.get();
    connect(link, &SshLink::promptChanged, this, &TunnelManager::promptLinkChanged);
    connect(link, &SshLink::opened, this, [this, id, link] {
        if (auto* self = byId(id)) {
            self->attempts = 0;
            link->post([spec = specOf(self->tunnel)](SshConnection& c) { c.addTunnel(spec); });
        }
    });
    connect(link, &SshLink::tunnelStatus, this, [this, id](const TunnelStatus& status) {
        auto* self = byId(id);
        if (self == nullptr)
            return;
        const QString error = SshLink::tunnelErrorText(specOf(self->tunnel), status.error);
        const bool fresh = !error.isEmpty() && error != self->error;
        self->status = status;
        self->worked = self->worked || status.active;
        self->error = error;
        rowChanged(id);
        if (fresh)
            emit failed(QStringLiteral("%1: %2").arg(QString::fromStdString(self->tunnel.name), error));
    });
    connect(link, &SshLink::closed, this, [this, id](bool wasError) { onClosed(id, wasError); });
    open(r);
}

void TunnelManager::open(Row& r) {
    r.retry.reset();
    r.link->open();
    rowChanged(r.id);
}

void TunnelManager::onClosed(quint64 id, bool wasError) {
    auto* r = byId(id);
    if (r == nullptr || !r->link)
        return;
    r->status = {};
    r->error = r->link->errorTitle();
    const auto f = r->link->failure();
    const bool passing = f == SshFailure::NetworkLost || f == SshFailure::ServerClosed ||
                         f == SshFailure::Timeout || f == SshFailure::Unreachable ||
                         f == SshFailure::PortClosed || f == SshFailure::Dns;
    // O que precisa de uma pessoa (senha, identidade) não é tentado de novo.
    if (wasError && passing && r->tunnel.autoReconnect &&
        (r->worked || r->tunnel.start == TunnelStart::WithApp)) {
        zenor::core::ReconnectPolicy::Config config;
        config.initialDelay = std::chrono::milliseconds(3000);
        const zenor::core::ReconnectPolicy policy(config);
        ++r->attempts;
        const auto delay = policy.delayFor(static_cast<std::uint32_t>(std::min(r->attempts, 8)),
                                           QRandomGenerator::global()->generateDouble());
        r->retry = std::make_unique<QTimer>();
        r->retry->setSingleShot(true);
        connect(r->retry.get(), &QTimer::timeout, this, [this, id] {
            // Fora do próprio temporizador, que open() apaga.
            QMetaObject::invokeMethod(
                this,
                [this, id] {
                    if (auto* row = byId(id); row != nullptr && row->link && row->retry)
                        open(*row);
                },
                Qt::QueuedConnection);
        });
        r->retry->start(delay);
    } else {
        // O objeto é quem está emitindo: some depois.
        r->link.release()->deleteLater();
        if (wasError)
            emit failed(QStringLiteral("%1: %2").arg(QString::fromStdString(r->tunnel.name), r->error));
        else
            r->error.clear();
        emit promptLinkChanged();
    }
    rowChanged(id);
}

void TunnelManager::stop(int row) {
    if (row < 0 || row >= count())
        return;
    auto& r = *rows_[static_cast<std::size_t>(row)];
    r.retry.reset();
    if (auto* link = r.link.release()) {
        disconnect(link, nullptr, this, nullptr);
        link->close();
        link->deleteLater();
        emit promptLinkChanged();
    }
    r.status = {};
    r.error.clear();
    rowChanged(r.id);
}
