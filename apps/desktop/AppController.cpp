#include "AppController.h"

#include "DesktopEnvironment.h"
#include "DiagnosticsSupport.h"
#include "core/Paths.h"
#include "core/ProfileStore.h"
#include "core/RdpFileMapper.h"
#include "core/UserName.h"
#include "devices/DriveRedirection.h"
#include "display/DisplayGeometry.h"
#include "rdp/FreeRdpLog.h"
#include "security/SecretToolStore.h"
#include "transfer/PathSafety.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <optional>

using zenor::core::ConnectionProfile;
using zenor::core::RdpFileDocument;
using zenor::core::RdpFileMapper;

namespace {

std::optional<zenor::core::CommandLineOptions>& pendingCommandLine() {
    static std::optional<zenor::core::CommandLineOptions> options;
    return options;
}

std::filesystem::path defaultRdpPath() {
    return zenor::core::configDirectory() / "Default.rdp";
}

QString& activeLanguage() {
    static QString language = QStringLiteral("pt_BR");
    return language;
}

QString resourceLabel(std::uint32_t bit) {
    using namespace zenor::core;
    switch (bit) {
    case ResourceDrives:
        return QObject::tr("Unidades");
    case ResourceClipboard:
        return QObject::tr("Área de transferência");
    case ResourcePrinters:
        return QObject::tr("Impressoras");
    case ResourcePorts:
        return QObject::tr("Portas");
    case ResourceSmartCards:
        return QObject::tr("Cartões inteligentes");
    case ResourceWebAuthn:
        return QObject::tr("WebAuthn (Windows Hello ou chaves de segurança)");
    case ResourceMicrophone:
        return QObject::tr("Microfone");
    case ResourceCameras:
        return QObject::tr("Câmeras");
    case ResourceUsb:
        return QObject::tr("Dispositivos USB");
    default:
        return {};
    }
}

} // namespace

AppController::AppController(QObject* parent)
    : QObject(parent), vault_(std::make_unique<zenor::security::SecretToolStore>()) {
    connect(&vault_, &CredentialVault::availableChanged, this,
            &AppController::credentialVaultAvailableChanged);
    connect(&vault_, &CredentialVault::changed, this, &AppController::onVaultChanged);
    if (pendingCommandLine())
        applyCommandLine(*pendingCommandLine());
    else
        loadDefaults();
    refreshSavedCredentials();
    ssh_ = std::make_unique<SshController>(&vault_, &recent_, publicMode_);
    connect(ssh_.get(), &SshController::connectionsChanged, this, &AppController::rebuildConnections);
    connect(ssh_.get(), &SshController::recentsChanged, this, [this] {
        emit recentChanged();
        rebuildConnections();
    });
    connect(ssh_.get(), &SshController::rdpImported, this, [this] {
        profilesModel_.refresh();
        rebuildConnections();
    });

    const int theme = QSettings().value(QStringLiteral("ui/theme"), ThemeSystem).toInt();
    themeMode_ = theme >= ThemeSystem && theme <= ThemeDark ? theme : ThemeSystem;
    connect(&appearance_, &Appearance::changed, this, &AppController::appearanceChanged);
    rebuildConnections();

    // O destino do log do FreeRDP só pode trocar antes de qualquer sessão.
    zenor::rdp::installFreeRdpLogBridge();
    const int mode = QSettings().value(QStringLiteral("diagnostics/logMode"), LogOff).toInt();
    diagnosticLogMode_ = mode >= LogOff && mode <= LogAlways ? mode : LogOff;
    applyDiagnosticLog();
}

AppController::~AppController() = default;

void AppController::setPendingCommandLine(const zenor::core::CommandLineOptions& options) {
    pendingCommandLine() = options;
}

// --- Estado inicial -------------------------------------------------------

void AppController::loadDefaults() {
    // Como o Default.rdp oculto do MSTSC: a última conexão volta na abertura.
    if (!publicMode_) {
        if (const auto doc = zenor::core::ProfileStore::readDocument(defaultRdpPath())) {
            // Só o Zenor grava este arquivo, na pasta de configuração dele e
            // com opções já aceitas numa conexão: sem aviso de confiança.
            options_.load(RdpFileMapper::toProfile(*doc).profile, *doc, false);
            return;
        }
    }
    options_.load(ConnectionProfile{}, {}, false);
}

void AppController::applyCommandLine(const zenor::core::CommandLineOptions& cli) {
    publicMode_ = cli.publicMode;
    cliRestrictedAdmin_ = cli.restrictedAdmin;
    cliDiagnosticLog_ = cli.diagnosticLog;
    cliRemoteGuard_ = cli.remoteGuard;
    for (const auto& e : cli.errors)
        startupMessages_ << QString::fromStdString(e);

    const std::string file = !cli.editFile.empty() ? cli.editFile : cli.connectionFile;
    bool loaded = false;
    if (!file.empty()) {
        const QFileInfo info(QString::fromStdString(file));
        if (const auto doc = zenor::core::ProfileStore::readDocument(info.absoluteFilePath().toStdString())) {
            const auto imported = RdpFileMapper::toProfile(*doc);
            // Todo arquivo que este usuário não gravou pelo Zenor passa pelo
            // aviso de confiança (PRD SEG-06), diga o arquivo o que disser.
            options_.load(imported.profile, *doc, !trust_.isOwnDocument(*doc));
            for (const auto& w : imported.warnings)
                startupMessages_ << QString::fromStdString(w);
            setCurrentFile(info.absoluteFilePath());
            loaded = true;
        } else {
            startupMessages_ << tr("Não foi possível abrir o arquivo %1.").arg(info.fileName());
        }
    }
    if (!loaded)
        loadDefaults();

    // Opções da linha de comando valem sobre o arquivo.
    if (!cli.server.empty())
        options_.insert("address", QString::fromStdString(cli.server));
    if (!cli.gateway.empty() && !cli.server.empty()) {
        options_.insert("gatewayHost", QString::fromStdString(cli.gateway));
        options_.insert("gatewayUsageMethod", 1);
        options_.insert("gatewayProfileUsageMethod", true);
    }
    if (cli.fullscreen)
        options_.insert("fullscreen", true);
    if (cli.width > 0 && cli.height > 0) {
        options_.insert("desktopWidth", cli.width);
        options_.insert("desktopHeight", cli.height);
        if (!cli.fullscreen)
            options_.insert("fullscreen", false);
    }
    if (cli.admin)
        options_.insert("administrativeSession", true);
    if (cli.prompt)
        options_.insert("promptForCredentials", true);
    if (cli.multimon || cli.span) {
        options_.insert("useMultimon", true);
        options_.insert("spanMonitors", cli.span);
    }

    if (cli.wantsSsh()) {
        // Um link vem de fora (navegador, e-mail): sempre pede confirmação.
        const bool link = cli.ssh.empty();
        startupSsh_ = {{"address", link ? QString::fromStdString(cli.sshLink)
                                        : QStringLiteral("ssh://") + QString::fromStdString(cli.ssh)},
                       {"external", link}};
        startupAction_ = QStringLiteral("ssh");
    } else if (!cli.editFile.empty())
        startupAction_ = QStringLiteral("edit");
    else if (cli.wantsConnection() && (loaded || !cli.server.empty()))
        startupAction_ = QStringLiteral("connect");
}

// --- Propriedades ---------------------------------------------------------

QStringList AppController::recentComputers() const {
    QStringList out;
    for (const auto& e : recent_.entries())
        if (!zenor::ssh::looksLikeSsh(e.address))
            out << QString::fromStdString(e.address);
    return out;
}

QStringList AppController::recentAddresses() const {
    QStringList out;
    for (const auto& e : recent_.entries()) {
        const auto ssh = zenor::ssh::parseExplicitSsh(e.address);
        out << (ssh ? QStringLiteral("ssh://") + SshLink::serverLabel(ssh->user, ssh->host, ssh->port)
                    : QString::fromStdString(e.address));
    }
    return out;
}

bool AppController::wayland() const {
    return desktop::isWayland();
}

bool AppController::confirmDisconnect() const {
    return QSettings().value(QStringLiteral("session/confirmDisconnect"), true).toBool();
}

void AppController::setConfirmDisconnect(bool confirm) {
    if (confirm == confirmDisconnect())
        return;
    QSettings().setValue(QStringLiteral("session/confirmDisconnect"), confirm);
    emit confirmDisconnectChanged();
}

QString AppController::version() const {
    return QStringLiteral(ZENOR_VERSION);
}

QString AppController::homepage() const {
    return QStringLiteral(ZENOR_HOMEPAGE);
}

// --- Diagnóstico -----------------------------------------------------------

QString AppController::freerdpVersion() const {
    return desktop::freeRdpVersion();
}

QString AppController::qtVersion() const {
    return desktop::qtVersion();
}

QString AppController::sessionType() const {
    return desktop::sessionType();
}

bool AppController::freerdpTested() const {
    return desktop::freeRdpTested();
}

QString AppController::freerdpTestedRange() const {
    return desktop::freeRdpTestedRange();
}

QString AppController::freerdpWorkarounds() const {
    return desktop::activeWorkaroundsText();
}

void AppController::setDiagnosticLogMode(int mode) {
    if (mode < LogOff || mode > LogAlways)
        mode = LogOff;
    if (mode == diagnosticLogMode_)
        return;
    diagnosticLogMode_ = mode;
    QSettings().setValue(QStringLiteral("diagnostics/logMode"), mode);
    applyDiagnosticLog();
}

bool AppController::diagnosticLogActive() const {
    return desktop::diagnosticLogging();
}

QString AppController::logDirectory() const {
    return desktop::logDirectory();
}

void AppController::applyDiagnosticLog() {
    const bool wanted = cliDiagnosticLog_ || diagnosticLogMode_ != LogOff;
    if (!desktop::setDiagnosticLogging(wanted))
        setLastError(tr("Não foi possível criar o log de diagnóstico em %1.").arg(logDirectory()));
    emit diagnosticLogChanged();
}

void AppController::openLogDirectory() {
    QDir().mkpath(logDirectory());
    QFile::setPermissions(logDirectory(),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QDesktopServices::openUrl(QUrl::fromLocalFile(logDirectory()));
}

QString AppController::diagnosticReport() const {
    return desktop::diagnosticReport(200);
}

void AppController::copyToClipboard(const QString& text) {
    if (QClipboard* clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

QVariantList AppController::monitors() const {
    QVariantList out;
    for (const auto& m : desktop::localMonitors()) {
        QVariantMap v;
        v["id"] = m.id;
        v["x"] = m.geometry.x;
        v["y"] = m.geometry.y;
        v["width"] = m.geometry.width;
        v["height"] = m.geometry.height;
        v["primary"] = m.primary;
        out << v;
    }
    return out;
}

QVariantList AppController::resolutionPresets() const {
    zenor::display::Size largest;
    for (const auto& m : desktop::localMonitors()) {
        largest.width = std::max(largest.width, static_cast<std::uint32_t>(m.geometry.width));
        largest.height = std::max(largest.height, static_cast<std::uint32_t>(m.geometry.height));
    }
    if (largest.width == 0)
        largest = {1920, 1080};
    QVariantList out;
    for (const auto& s : zenor::display::resolutionPresets(largest)) {
        QVariantMap v;
        v["width"] = s.width;
        v["height"] = s.height;
        out << v;
    }
    return out;
}

void AppController::setCurrentFile(const QString& path) {
    if (currentFile_ == path)
        return;
    currentFile_ = path;
    emit currentFileChanged();
}

void AppController::setLastError(const QString& message) {
    lastError_ = message;
    emit lastErrorChanged();
}

std::string AppController::currentTarget() const {
    return options_.profile().targetKey();
}

// --- Aparência e preferências (PRD do redesenho, VIS-05, PRF-01) ----------

void AppController::setThemeMode(int mode) {
    if (mode < ThemeSystem || mode > ThemeDark)
        mode = ThemeSystem;
    if (mode == themeMode_)
        return;
    themeMode_ = mode;
    QSettings().setValue(QStringLiteral("ui/theme"), mode);
    emit appearanceChanged();
}

bool AppController::darkTheme() const {
    if (themeMode_ == ThemeSystem)
        return appearance_.systemPrefersDark();
    return themeMode_ == ThemeDark;
}

QString AppController::language() const {
    return QSettings().value(QStringLiteral("ui/language")).toString();
}

void AppController::setLanguage(const QString& language) {
    const QString value =
        language == QLatin1String("pt_BR") || language == QLatin1String("en_US") ? language : QString();
    if (value == this->language())
        return;
    if (value.isEmpty())
        QSettings().remove(QStringLiteral("ui/language"));
    else
        QSettings().setValue(QStringLiteral("ui/language"), value);
    emit languageChanged();
}

void AppController::setActiveLanguage(const QString& language) {
    activeLanguage() = language;
}

bool AppController::languageChangePending() const {
    const QString wanted = language();
    return !wanted.isEmpty() && wanted != activeLanguage();
}

bool AppController::fullscreenHintShown() const {
    return QSettings().value(QStringLiteral("session/fullscreenHintShown"), false).toBool();
}

void AppController::setFullscreenHintShown(bool shown) {
    if (shown == fullscreenHintShown())
        return;
    QSettings().setValue(QStringLiteral("session/fullscreenHintShown"), shown);
    emit fullscreenHintShownChanged();
}

QString AppController::transferBaseDirectory() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/transfer");
}

void AppController::openTransferBaseDirectory() {
    QDir().mkpath(transferBaseDirectory());
    QDesktopServices::openUrl(QUrl::fromLocalFile(transferBaseDirectory()));
}

std::vector<std::pair<std::string, QString>> AppController::knownTargets() const {
    std::vector<std::pair<std::string, QString>> out;
    const auto add = [&](const ConnectionProfile& p, const QString& label) {
        if (p.host.empty())
            return;
        std::string target = p.targetKey();
        if (std::none_of(out.begin(), out.end(), [&](const auto& known) { return known.first == target; }))
            out.emplace_back(std::move(target), label);
    };
    // As de SSH têm chave própria no cofre (PRD SSH, LST-10).
    const auto addSsh = [&](const zenor::ssh::SshProfile& p, const QString& label) {
        std::string target = p.targetKey();
        if (std::none_of(out.begin(), out.end(), [&](const auto& known) { return known.first == target; }))
            out.emplace_back(std::move(target), tr("%1 (SSH)").arg(label));
    };
    for (const auto& saved : profilesModel_.items())
        add(saved.profile, QString::fromStdString(saved.profile.name));
    if (ssh_)
        for (const auto& saved : ssh_->saved())
            if (const auto setup = ssh_->setupFor(saved.profile.name)) {
                addSsh(setup->profile, QString::fromStdString(saved.profile.name));
                for (const auto& jump : setup->jumps)
                    addSsh(jump, SshLink::serverLabel(jump.username, jump.host, jump.port));
            }
    for (const auto& e : recent_.entries()) {
        if (const auto ssh = zenor::ssh::parseExplicitSsh(e.address)) {
            zenor::ssh::SshProfile p;
            p.host = ssh->host;
            p.username = ssh->user;
            p.port = ssh->port == 0 ? 22 : ssh->port;
            addSsh(p, SshLink::serverLabel(p.username, p.host, p.port));
            continue;
        }
        if (const auto parsed = RdpFileMapper::parseAddress(e.address)) {
            ConnectionProfile p;
            p.host = parsed->host;
            p.port = parsed->port;
            add(p, QString::fromStdString(e.address));
        }
    }
    return out;
}

QVariantList AppController::savedPasswords() const {
    QVariantList out;
    if (publicMode_)
        return out;
    for (const auto& [target, label] : knownTargets()) {
        if (const auto user = vault_.savedUser(target)) {
            QVariantMap m;
            m["target"] = QString::fromStdString(target);
            m["label"] = label;
            m["username"] = *user;
            out << m;
        }
    }
    return out;
}

void AppController::refreshSavedPasswords() {
    if (publicMode_)
        return;
    for (const auto& known : knownTargets())
        vault_.query(known.first, true);
}

void AppController::forgetSavedPassword(const QString& target) {
    if (!target.isEmpty())
        vault_.erase(target.toStdString());
}

// --- Validação junto do campo (EDI-07) --------------------------------------

QString AppController::addressProblem(const QString& address) const {
    const QString a = address.trimmed();
    if (a.isEmpty())
        return {};
    if (a.contains(QLatin1Char(' ')))
        return tr("O endereço não pode ter espaços.");
    if (!RdpFileMapper::parseAddress(a.toStdString()))
        return tr("Endereço inválido. Exemplos: servidor01, servidor01:3390, 192.168.0.10 ou "
                  "[2001:db8::1]:3389.");
    return {};
}

QString AppController::usernameProblem(const QString& username) const {
    const QString u = username.trimmed();
    if (u.isEmpty())
        return {};
    if (u.count(QLatin1Char('\\')) > 1 || u.startsWith(QLatin1Char('\\')) || u.endsWith(QLatin1Char('\\')))
        return tr("Use usuário, DOMÍNIO\\usuário ou usuário@domínio.");
    if (u.count(QLatin1Char('@')) > 1 || u.startsWith(QLatin1Char('@')) || u.endsWith(QLatin1Char('@')))
        return tr("Use usuário, DOMÍNIO\\usuário ou usuário@domínio.");
    return {};
}

int AppController::capsLockState() const {
    const auto states = desktop::lockStates();
    if (!states)
        return -1;
    return (*states & 0x04) != 0 ? 1 : 0;
}

// --- Tela inicial: lista de conexões (INI-02 a INI-05) ----------------------

bool AppController::hasSavedPassword(const std::string& target) const {
    return !publicMode_ && vault_.savedUser(target).has_value();
}

// O cofre respondeu algo novo: só os ícones da lista mudam.
void AppController::onVaultChanged() {
    connectionsModel_.updateSavedPasswords(
        [this](const std::string& target) { return hasSavedPassword(target); });
    refreshSavedCredentials();
    emit savedPasswordsChanged();
}

void AppController::rebuildConnections() {
    if (!ssh_)
        return; // ainda iniciando
    std::vector<ConnectionListModel::Item> items;
    const auto& recents = recent_.entries();
    const auto recentFor = [&](const QString& address) -> const zenor::core::RecentConnections::Entry* {
        for (const auto& e : recents)
            if (QString::fromStdString(e.address).compare(address, Qt::CaseInsensitive) == 0)
                return &e;
        return nullptr;
    };
    const auto& saved = profilesModel_.items();
    // Sem grupo primeiro; depois os grupos, em ordem (o ProfilesModel já
    // ordena por grupo e nome).
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t i = 0; i < saved.size(); ++i) {
            const auto& p = saved[i].profile;
            if ((pass == 0) != p.group.empty())
                continue;
            ConnectionListModel::Item item;
            item.favorite = true;
            item.name = QString::fromStdString(p.name);
            item.group = QString::fromStdString(p.group);
            item.address = QString::fromStdString(RdpFileMapper::formatAddress(p.host, p.port));
            item.username = QString::fromStdString(p.username);
            item.sourceRow = static_cast<int>(i);
            item.gateway = p.gatewayInUse();
            item.target = p.targetKey();
            if (const auto* r = recentFor(item.address)) {
                if (r->lastUsed > 0)
                    item.lastUsed = QDateTime::fromSecsSinceEpoch(r->lastUsed);
                item.lastError = QString::fromStdString(r->lastError);
            }
            items.push_back(std::move(item));
        }
    }
    const auto& savedSsh = ssh_->saved();
    std::vector<std::string> sshTargets;
    for (std::size_t i = 0; i < savedSsh.size(); ++i) {
        const auto& p = savedSsh[i].profile;
        ConnectionListModel::Item item;
        item.favorite = true;
        item.ssh = true;
        item.name = QString::fromStdString(p.name);
        item.group = QString::fromStdString(p.group);
        item.address = SshLink::serverLabel({}, p.host, p.port);
        item.username = QString::fromStdString(p.username);
        item.sourceRow = static_cast<int>(i);
        item.gateway = !p.jumps.empty();
        item.production = ssh_->isProduction(p);
        item.color = QString::fromStdString(p.color);
        const auto setup = ssh_->setupFor(p.name);
        item.target = setup ? setup->profile.targetKey() : p.targetKey();
        sshTargets.push_back(item.target);
        if (const auto* r = recentFor(QString::fromStdString(item.target))) {
            if (r->lastUsed > 0)
                item.lastUsed = QDateTime::fromSecsSinceEpoch(r->lastUsed);
            item.lastError = QString::fromStdString(r->lastError);
        }
        items.push_back(std::move(item));
    }
    // RDP e SSH do mesmo grupo ficam juntas (PRD SSH, LST-01).
    if (!savedSsh.empty())
        std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
            const auto key = [](const ConnectionListModel::Item& i) {
                return QString(i.group).replace(QLatin1Char('/'), QChar(1));
            };
            if (a.group != b.group)
                return QString::compare(key(a), key(b), Qt::CaseInsensitive) < 0;
            return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
        });
    for (std::size_t i = 0; i < recents.size(); ++i) {
        const auto& e = recents[i];
        if (const auto ssh = zenor::ssh::parseExplicitSsh(e.address)) {
            if (std::find(sshTargets.begin(), sshTargets.end(), e.address) != sshTargets.end())
                continue;
            ConnectionListModel::Item item;
            item.ssh = true;
            item.address = SshLink::serverLabel({}, ssh->host, ssh->port);
            item.name = SshLink::serverLabel(ssh->user, ssh->host, ssh->port);
            item.username = QString::fromStdString(ssh->user);
            item.sourceRow = static_cast<int>(i);
            item.target = e.address;
            if (e.lastUsed > 0)
                item.lastUsed = QDateTime::fromSecsSinceEpoch(e.lastUsed);
            item.lastError = QString::fromStdString(e.lastError);
            items.push_back(std::move(item));
            continue;
        }
        const QString address = QString::fromStdString(e.address);
        const bool isFavorite = std::any_of(items.begin(), items.end(), [&](const auto& it) {
            return it.favorite && !it.ssh && it.address.compare(address, Qt::CaseInsensitive) == 0;
        });
        if (isFavorite)
            continue;
        ConnectionListModel::Item item;
        item.name = address;
        item.address = address;
        item.username = QString::fromStdString(e.username);
        item.sourceRow = static_cast<int>(i);
        if (const auto parsed = RdpFileMapper::parseAddress(e.address)) {
            ConnectionProfile p;
            p.host = parsed->host;
            p.port = parsed->port;
            item.target = p.targetKey();
        }
        if (e.lastUsed > 0)
            item.lastUsed = QDateTime::fromSecsSinceEpoch(e.lastUsed);
        item.lastError = QString::fromStdString(e.lastError);
        items.push_back(std::move(item));
    }
    // O que ainda não se sabe do cofre chega depois, por onVaultChanged.
    for (auto& item : items) {
        item.savedPassword = hasSavedPassword(item.target);
        if (!publicMode_ && !item.target.empty())
            vault_.query(item.target);
    }
    connectionsModel_.setItems(std::move(items));
}

void AppController::setEditingFavorite(const QString& name) {
    if (editingFavorite_ == name)
        return;
    editingFavorite_ = name;
    emit editingFavoriteChanged();
}

void AppController::loadConnection(int row) {
    const auto* item = connectionsModel_.itemAt(row);
    if (item == nullptr)
        return;
    if (item->ssh) {
        if (item->favorite)
            ssh_->loadConnection(item->name);
        else
            ssh_->loadAddress(QString::fromStdString(item->target), item->username);
        return;
    }
    if (item->favorite) {
        loadFavorite(item->sourceRow);
        return;
    }
    // Recente: como escolher o computador na lista do campo (CON-03), com
    // as demais opções da última conexão.
    options_.insert("address", item->address);
    options_.insert("username", item->username);
    options_.insert("name", QString());
    options_.insert("group", QString());
    setCurrentFile({});
    setEditingFavorite({});
    refreshSavedCredentials();
}

QString AppController::removeConnection(int row) {
    const auto* item = connectionsModel_.itemAt(row);
    if (item == nullptr)
        return {};
    const QString name = item->name;
    removed_ = {};
    if (item->ssh && item->favorite) {
        const auto& saved = ssh_->saved();
        if (item->sourceRow < 0 || item->sourceRow >= static_cast<int>(saved.size()))
            return {};
        removed_.ssh = true;
        removed_.sshProfile = saved[static_cast<std::size_t>(item->sourceRow)].profile;
        removed_.valid = true;
        ssh_->removeSaved(removed_.sshProfile.name); // refaz a lista
        return name;
    }
    if (item->favorite) {
        const auto& saved = profilesModel_.items();
        if (item->sourceRow < 0 || item->sourceRow >= static_cast<int>(saved.size()))
            return {};
        removed_.favorite = true;
        removed_.saved = saved[static_cast<std::size_t>(item->sourceRow)];
        removed_.valid = true;
        profilesModel_.store().removeByName(removed_.saved.profile.name);
        if (editingFavorite_.compare(name) == 0)
            setEditingFavorite({});
        profilesModel_.refresh();
    } else {
        const auto& recents = recent_.entries();
        if (item->sourceRow < 0 || item->sourceRow >= static_cast<int>(recents.size()))
            return {};
        removed_.recent = recents[static_cast<std::size_t>(item->sourceRow)];
        removed_.recentIndex = static_cast<std::size_t>(item->sourceRow);
        removed_.valid = true;
        recent_.remove(removed_.recent.address);
        emit recentChanged();
    }
    rebuildConnections();
    return name;
}

bool AppController::undoRemove() {
    if (!removed_.valid)
        return false;
    if (removed_.ssh) {
        const auto profile = removed_.sshProfile;
        removed_ = {};
        return ssh_->restoreSaved(profile);
    }
    if (removed_.favorite) {
        const auto path = profilesModel_.store().save(removed_.saved.profile, &removed_.saved.document);
        // O arquivo volta como era: próprio, se era próprio.
        if (!path.empty() && trust_.isOwnDocument(removed_.saved.document) && !publicMode_) {
            if (const auto written = zenor::core::ProfileStore::readDocument(path))
                trust_.rememberOwnDocument(*written);
        }
        profilesModel_.refresh();
    } else {
        recent_.restore(removed_.recent, removed_.recentIndex);
        emit recentChanged();
    }
    removed_ = {};
    rebuildConnections();
    return true;
}

void AppController::setFavorite(int row, bool favorite) {
    const auto* item = connectionsModel_.itemAt(row);
    if (item == nullptr || item->favorite == favorite)
        return;
    if (!favorite) {
        removeConnection(row);
        return;
    }
    if (item->ssh) {
        loadConnection(row);
        if (const QString problem = ssh_->save(); !problem.isEmpty())
            setLastError(problem);
        return;
    }
    const QString address = item->address; // loadConnection pode refazer a lista
    loadConnection(row);
    options_.insert("name", address);
    saveFavorite();
}

bool AppController::duplicateConnection(int row) {
    const auto* item = connectionsModel_.itemAt(row);
    if (item == nullptr || !item->favorite)
        return false;
    if (item->ssh)
        return ssh_->duplicateSaved(item->name.toStdString());
    const auto& saved = profilesModel_.items();
    if (item->sourceRow < 0 || item->sourceRow >= static_cast<int>(saved.size()))
        return false;
    const auto original = saved[static_cast<std::size_t>(item->sourceRow)];
    ConnectionProfile copy = original.profile;
    const QString base = tr("%1 (cópia)").arg(QString::fromStdString(original.profile.name));
    QString name = base;
    for (int n = 2; profilesModel_.store().findByName(name.toStdString()); ++n)
        name = QStringLiteral("%1 %2").arg(base).arg(n);
    copy.name = name.toStdString();
    const auto path = profilesModel_.store().save(copy, &original.document);
    if (!path.empty() && trust_.isOwnDocument(original.document) && !publicMode_) {
        if (const auto written = zenor::core::ProfileStore::readDocument(path))
            trust_.rememberOwnDocument(*written);
    }
    profilesModel_.refresh();
    rebuildConnections();
    return !path.empty();
}

bool AppController::renameConnection(int row, const QString& name) {
    const auto* item = connectionsModel_.itemAt(row);
    const QString newName = name.trimmed();
    if (item == nullptr || !item->favorite || newName.isEmpty())
        return false;
    if (newName == item->name)
        return true;
    if (item->ssh)
        return ssh_->renameSaved(item->name.toStdString(), newName.toStdString());
    if (profilesModel_.store().findByName(newName.toStdString()))
        return false;
    const auto& saved = profilesModel_.items();
    if (item->sourceRow < 0 || item->sourceRow >= static_cast<int>(saved.size()))
        return false;
    const auto original = saved[static_cast<std::size_t>(item->sourceRow)];
    ConnectionProfile renamed = original.profile;
    renamed.name = newName.toStdString();
    const auto path = profilesModel_.store().save(renamed, &original.document);
    if (path.empty())
        return false;
    if (trust_.isOwnDocument(original.document) && !publicMode_) {
        if (const auto written = zenor::core::ProfileStore::readDocument(path))
            trust_.rememberOwnDocument(*written);
    }
    profilesModel_.store().removeByName(original.profile.name);
    if (editingFavorite_ == QString::fromStdString(original.profile.name)) {
        options_.insert("name", newName);
        setCurrentFile(QString::fromStdString(path.string()));
        setEditingFavorite(newName);
    }
    profilesModel_.refresh();
    rebuildConnections();
    return true;
}

void AppController::autoSave() {
    if (editingFavorite_.isEmpty() || publicMode_)
        return;
    saveFavorite();
}

// --- Arquivos e favoritos -------------------------------------------------

void AppController::newConnection() {
    options_.load(ConnectionProfile{}, {}, false);
    setCurrentFile({});
    setEditingFavorite({});
    refreshSavedCredentials();
}

void AppController::loadFavorite(int row) {
    const auto& items = profilesModel_.items();
    if (row < 0 || row >= static_cast<int>(items.size()))
        return;
    const auto& saved = items[static_cast<std::size_t>(row)];
    // Favorito gravado pelo Zenor é um arquivo próprio. Um .rdp posto na
    // pasta à mão passa pelo aviso de confiança antes de conectar.
    options_.load(saved.profile, saved.document, !trust_.isOwnDocument(saved.document));
    setCurrentFile(QString::fromStdString(saved.file.string()));
    setEditingFavorite(QString::fromStdString(saved.profile.name));
    refreshSavedCredentials();
}

QVariantMap AppController::openRdpFile(const QUrl& file) {
    QVariantMap result;
    result["ok"] = false;
    const QString path = toLocalPath(file);
    const auto doc = zenor::core::ProfileStore::readDocument(path.toStdString());
    if (!doc) {
        result["error"] = tr("Não foi possível abrir o arquivo.");
        return result;
    }
    const auto imported = RdpFileMapper::toProfile(*doc);
    options_.load(imported.profile, *doc, !trust_.isOwnDocument(*doc));
    setCurrentFile(path);
    setEditingFavorite({});
    refreshSavedCredentials();

    result["ok"] = true;
    QStringList warnings;
    for (const auto& w : imported.warnings)
        warnings << QString::fromStdString(w);
    result["warnings"] = warnings;
    QStringList unrecognized;
    for (const auto& k : imported.unrecognizedKeys)
        unrecognized << QString::fromStdString(k);
    result["unrecognized"] = unrecognized;
    return result;
}

QVariantMap AppController::writeDocument(const QString& path, zenor::core::RdpFileEncoding encoding) {
    QVariantMap result;
    result["ok"] = false;
    const RdpFileDocument& original = options_.document();
    auto doc = RdpFileMapper::fromProfile(options_.profile(), original);
    // Arquivo assinado alterado: a assinatura deixa de valer (PRD RDP-09).
    bool signatureRemoved = false;
    if (doc.hasSignature() && doc.serialize() != original.serialize())
        signatureRemoved = doc.removeSignature();
    if (!zenor::core::ProfileStore::writeDocument(path.toStdString(), doc, encoding)) {
        result["error"] = tr("Não foi possível gravar o arquivo.");
        return result;
    }
    // Gravado com as opções já revisadas (escolhidas nesta janela ou aceitas
    // no aviso): passa a ser um arquivo próprio e não repete o aviso ao ser
    // reaberto. Vale o conteúdo como será lido de volta. Salvar um arquivo
    // externo ainda não revisado não o torna próprio nem dispensa o aviso.
    const bool needsReview = options_.needsReview();
    if (!needsReview && !publicMode_)
        trust_.rememberOwnDocument(RdpFileDocument::parse(doc.serialize(encoding)));
    options_.load(options_.profile(), doc, needsReview);
    result["ok"] = true;
    result["signatureRemoved"] = signatureRemoved;
    return result;
}

QVariantMap AppController::saveRdpFile() {
    if (currentFile_.isEmpty()) {
        QVariantMap result;
        result["ok"] = false;
        result["needsPath"] = true;
        return result;
    }
    const auto encoding = options_.document().empty() ? zenor::core::RdpFileEncoding::Utf16Le
                                                      : options_.document().sourceEncoding();
    auto result = writeDocument(currentFile_, encoding);
    if (result.value("ok").toBool())
        profilesModel_.refresh();
    return result;
}

QVariantMap AppController::saveRdpFileAs(const QUrl& file) {
    QString path = toLocalPath(file);
    if (!path.endsWith(QLatin1String(".rdp"), Qt::CaseInsensitive))
        path += QStringLiteral(".rdp");
    auto result = writeDocument(path, zenor::core::RdpFileEncoding::Utf16Le);
    if (result.value("ok").toBool())
        setCurrentFile(path);
    return result;
}

void AppController::saveFavorite() {
    ConnectionProfile profile = options_.profile();
    if (profile.host.empty())
        return;
    if (profile.name.empty())
        profile.name = profile.host;
    // Favorita em edição que mudou de nome: grava com o nome novo e apaga a
    // antiga (o arquivo é escolhido pelo nome).
    const std::string previous = editingFavorite_.toStdString();
    const auto path = profilesModel_.store().save(profile, &options_.document());
    if (!path.empty()) {
        if (!previous.empty() && previous != profile.name)
            profilesModel_.store().removeByName(previous);
        options_.insert("name", QString::fromStdString(profile.name));
        setCurrentFile(QString::fromStdString(path.string()));
        setEditingFavorite(QString::fromStdString(profile.name));
        // Favorito gravado com as opções já revisadas: arquivo próprio (ver
        // writeDocument). A pasta de favoritos é só deste usuário (0700),
        // então o conteúdo relido é o que acabou de ser gravado.
        if (!options_.needsReview() && !publicMode_) {
            if (const auto written = zenor::core::ProfileStore::readDocument(path))
                trust_.rememberOwnDocument(*written);
        }
    }
    profilesModel_.refresh();
    rebuildConnections();
}

void AppController::removeFavorite(const QString& name) {
    profilesModel_.store().removeByName(name.toStdString());
    if (editingFavorite_ == name)
        setEditingFavorite({});
    profilesModel_.refresh();
    rebuildConnections();
}

// --- Histórico e credenciais ----------------------------------------------

QString AppController::usernameForRecent(const QString& address) const {
    return QString::fromStdString(recent_.usernameFor(address.toStdString()).value_or(""));
}

void AppController::refreshSavedCredentials() {
    std::optional<QString> user;
    const auto p = options_.profile();
    if (!publicMode_ && !p.host.empty()) {
        user = vault_.savedUser(p.targetKey());
        vault_.query(p.targetKey()); // se ainda não se sabe, volta por onVaultChanged
    }
    const QString name = user.value_or(QString());
    if (user.has_value() != hasSavedCredentials_ || name != savedCredentialUser_) {
        hasSavedCredentials_ = user.has_value();
        savedCredentialUser_ = name;
        emit savedCredentialsChanged();
    }
}

void AppController::saveCredentials(const QString& username, const QString& password) {
    if (publicMode_ || options_.profile().host.empty())
        return;
    vault_.store(currentTarget(), username.toStdString(), password.toStdString(), [this](bool ok) {
        if (!ok)
            emit saveCredentialsFailed();
    });
}

void AppController::forgetSavedCredentials() {
    if (!options_.profile().host.empty())
        vault_.erase(currentTarget());
}

// --- Conexão --------------------------------------------------------------

QVariantMap AppController::prepareConnection() {
    QVariantMap r;
    r["ok"] = false;
    const ConnectionProfile p = options_.profile();
    if (p.host.empty()) {
        r["message"] = tr("Digite o nome do computador remoto.");
        return r;
    }
    const QString address = options_.value("address").toString();
    if (!RdpFileMapper::parseAddress(address.toStdString())) {
        r["message"] =
            tr("O endereço \"%1\" não é válido. Use nome, nome:porta ou [IPv6]:porta.").arg(address);
        return r;
    }
    const auto problems = p.validate();
    if (!problems.empty()) {
        r["message"] = tr("Verifique as opções da conexão: %1").arg(QString::fromStdString(problems.front()));
        return r;
    }
    r["ok"] = true;
    r["remoteAppNeedsRail"] = p.remoteAppNeedsRail();

    if (options_.needsReview()) {
        const auto review = zenor::core::reviewFor(p);
        if (trust_.covers(p.targetKey(), review)) {
            auto decided = p;
            zenor::core::applyReviewDecision(decided, review.resources, review.disablesServerAuth,
                                             review.requestsLegacySecurity);
            options_.markReviewed(decided);
        } else {
            QVariantList resources;
            for (std::uint32_t bit = 1; bit <= zenor::core::ResourceUsb; bit <<= 1) {
                if ((review.resources & bit) == 0)
                    continue;
                QVariantMap item;
                item["bit"] = bit;
                item["label"] = resourceLabel(bit);
                if (bit == zenor::core::ResourceDrives) {
                    QStringList detail;
                    for (const auto& d : p.redirectedDrives)
                        detail << classifyDrive(QString::fromStdString(d)).value("label").toString();
                    item["detail"] = detail.join(QStringLiteral(", "));
                }
                resources << item;
            }
            QVariantMap info;
            info["computer"] = QString::fromStdString(RdpFileMapper::formatAddress(p.host, p.port));
            info["gateway"] = p.gatewayInUse() ? QString::fromStdString(p.gatewayHost) : QString();
            info["file"] = QFileInfo(currentFile_).fileName();
            info["signed"] = options_.document().hasSignature();
            info["resources"] = resources;
            info["disablesServerAuth"] = review.disablesServerAuth;
            info["requestsLegacySecurity"] = review.requestsLegacySecurity;
            r["needsReview"] = true;
            r["review"] = info;
        }
    }
    return r;
}

void AppController::applyReview(int allowedResources, bool allowNoServerAuth, bool allowLegacySecurity,
                                bool remember) {
    auto p = options_.profile();
    const auto requested = zenor::core::reviewFor(p);
    zenor::core::applyReviewDecision(p, static_cast<std::uint32_t>(allowedResources), allowNoServerAuth,
                                     allowLegacySecurity);
    options_.markReviewed(p);
    if (remember && !publicMode_) {
        zenor::core::RdpReview approved;
        approved.resources = requested.resources & static_cast<std::uint32_t>(allowedResources);
        approved.disablesServerAuth = requested.disablesServerAuth && allowNoServerAuth;
        approved.requestsLegacySecurity = requested.requestsLegacySecurity && allowLegacySecurity;
        approved.gateway = requested.gateway;
        if ((approved.resources & zenor::core::ResourceDrives) != 0)
            approved.drives = requested.drives;
        trust_.remember(p.targetKey(), approved);
    }
}

void AppController::openDesktopInsteadOfRemoteApp() {
    options_.insert("remoteApplicationMode", false);
}

void AppController::requestCredentials(bool askOtherUser) {
    const auto request = ++credentialRequest_;
    connectCredential_.reset();
    const auto p = options_.profile();
    QString user = QString::fromStdString(p.username);
    if (user.isEmpty())
        user = usernameForRecent(options_.value("address").toString());
    if (askOtherUser)
        user.clear();
    const QString computer = QString::fromStdString(RdpFileMapper::formatAddress(p.host, p.port));
    const auto reply = [this, computer](bool useSaved, const QString& username) {
        emit credentialsReady({{"useSaved", useSaved}, {"username", username}, {"computer", computer}});
    };
    if (vault_.unavailable() || publicMode_ || p.promptForCredentials || askOtherUser) {
        reply(false, user);
        return;
    }
    // O pedido deixa de valer se outro o substituiu ou se, na espera, o
    // usuário passou para outro computador.
    const std::string target = p.targetKey();
    const auto current = [this, request, target] {
        return request == credentialRequest_ && target == currentTarget();
    };
    const auto answered = std::make_shared<bool>(false);
    QTimer::singleShot(400, this, [this, current, answered] {
        if (!*answered && current())
            emit credentialsWaiting();
    });
    const auto done = [=, this](const CredentialVault::Credential& found) {
        *answered = true;
        if (!current()) {
            if (request == credentialRequest_)
                emit credentialsAbandoned();
            return;
        }
        connectCredential_ = found;
        connectTarget_ = target;
        reply(found != nullptr, found ? QString::fromStdString(found->username) : user);
    };
    vault_.lookup(target, done);
}

SessionViewModel* AppController::connectWithSavedCredentials() {
    const auto cred = std::exchange(connectCredential_, nullptr);
    if (!cred || connectTarget_ != currentTarget()) {
        setLastError(tr("As credenciais salvas não foram encontradas no cofre."));
        return nullptr;
    }
    return connectSession(QString::fromStdString(cred->username), QString::fromStdString(cred->secret),
                          false);
}

SessionViewModel* AppController::connectSession(const QString& username, const QString& password,
                                                bool remember) {
    // Nenhuma sessão começa com opções de um arquivo externo antes do aviso
    // de confiança. A interface passa por prepareConnection e applyReview e
    // não chega aqui nesse estado; se chegar, não conecta.
    if (options_.needsReview()) {
        setLastError(tr("Não foi possível iniciar a conexão. Verifique os dados informados."));
        return nullptr;
    }
    if (!username.trimmed().isEmpty())
        options_.insert("username", username.trimmed());
    ConnectionProfile profile = options_.profile();
    profile.publicMode = publicMode_;
    profile.restrictedAdmin = cliRestrictedAdmin_;
    profile.remoteCredentialGuard = cliRemoteGuard_;
    const auto id = zenor::core::splitUserName(profile.username, profile.domain);

    SessionViewModel::Setup setup;
    auto& env = setup.environment;

    const QScreen* primaryScreen = QGuiApplication::primaryScreen();
    const double primaryRatio = primaryScreen != nullptr ? primaryScreen->devicePixelRatio() : 1.0;
    env.desktopScale = zenor::display::desktopScaleFactorFor(primaryRatio);
    env.deviceScale = zenor::display::deviceScaleFactorFor(env.desktopScale);

    // Tamanho da área de trabalho remota (PRD TEL-01).
    const auto monitors = desktop::localMonitors();
    if (profile.useMultimon && monitors.size() > 1) {
        const auto layout = zenor::display::MonitorLayout::normalize(monitors, profile.selectedMonitors);
        if (!zenor::display::MonitorLayout::isContiguous(layout.monitors)) {
            setLastError(tr("Os monitores escolhidos precisam ser vizinhos (contíguos)."));
            return nullptr;
        }
        for (std::size_t i = 0; i < layout.monitors.size(); ++i) {
            const auto& m = layout.monitors[i];
            QVariantMap w;
            w["screen"] = m.id;
            w["x"] = m.geometry.x;
            w["y"] = m.geometry.y;
            w["width"] = m.geometry.width;
            w["height"] = m.geometry.height;
            w["primary"] = i == layout.primaryIndex;
            setup.monitorLayout << w;
            if (!profile.spanMonitors) {
                zenor::rdp::SessionMonitor sm;
                sm.geometry = m.geometry;
                sm.primary = i == layout.primaryIndex;
                sm.desktopScale = zenor::display::desktopScaleFactorFor(m.scale);
                sm.deviceScale = zenor::display::deviceScaleFactorFor(sm.desktopScale);
                env.monitors.push_back(sm);
            }
        }
        profile.desktopWidth = layout.totalWidth;
        profile.desktopHeight = layout.totalHeight;
        profile.screenMode = zenor::core::ScreenMode::Fullscreen;
    } else if (profile.screenMode == zenor::core::ScreenMode::Fullscreen || profile.desktopWidth == 0 ||
               profile.desktopHeight == 0) {
        if (primaryScreen != nullptr) {
            const QSize full = primaryScreen->size() * primaryRatio;
            if (profile.screenMode == zenor::core::ScreenMode::Fullscreen) {
                profile.desktopWidth = static_cast<std::uint32_t>(full.width());
                profile.desktopHeight = static_cast<std::uint32_t>(full.height());
            } else {
                // Em janela sem tamanho escolhido: a maior predefinição que
                // cabe com folga na área útil do monitor.
                const QSize avail = primaryScreen->availableSize() * primaryRatio * 0.9;
                const auto presets = zenor::display::resolutionPresets(
                    {static_cast<std::uint32_t>(avail.width()), static_cast<std::uint32_t>(avail.height())});
                profile.desktopWidth = presets.back().width;
                profile.desktopHeight = presets.back().height;
            }
        }
    }

    // Unidades pelo caminho real (PRD SEG-08). Chega aqui só o que foi
    // escolhido na interface ou aprovado no aviso de confiança.
    const auto plan = zenor::devices::planDrives(profile.redirectedDrives, zenor::core::homeDirectory(),
                                                 zenor::devices::currentMountedVolumes(), true);
    for (const auto& d : plan.drives)
        env.drives.push_back({d.name, d.path});
    env.driveHotplug = plan.hotplug;
    if (profile.redirectComPorts)
        env.serialPorts = desktop::serialPorts();
    env.keyboardLayout = desktop::keyboardLayoutId();
    env.freerdpConfigPath = (zenor::core::configDirectory() / "freerdp").string();
    if (profile.bitmapCache && !publicMode_) {
        // A pasta e o arquivo são preparados pela sessão (formato e permissões).
        const auto dir = zenor::core::cacheDirectory() / "bitmapcache";
        env.bitmapCacheFile =
            (dir / (zenor::transfer::sanitizeRemoteName(profile.targetKey()) + ".bmc")).string();
    }

    if (!profile.sshServer.empty()) {
        setup.sshGateway = ssh_->setupFor(profile.sshServer);
        if (!setup.sshGateway) {
            setLastError(tr("O servidor SSH %1, por onde esta conexão passa, não existe mais. Escolha outro "
                            "em Segurança e rede.")
                             .arg(QString::fromStdString(profile.sshServer)));
            return nullptr;
        }
    }
    setup.profile = profile;
    setup.username = QString::fromStdString(id.user);
    setup.domain = QString::fromStdString(id.domain);
    setup.password = password;
    setup.rememberCredentials = remember && vault_.available() && !publicMode_;

    // Histórico e Default.rdp (fora do modo público).
    if (!publicMode_) {
        recent_.touch(options_.value("address").toString().toStdString(), profile.username);
        emit recentChanged();
        auto forDefault = options_.profile();
        forDefault.name.clear();
        forDefault.group.clear();
        RdpFileDocument base;
        if (const auto existing = zenor::core::ProfileStore::readDocument(defaultRdpPath()))
            base = *existing;
        zenor::core::ProfileStore::writeDocument(defaultRdpPath(),
                                                 RdpFileMapper::fromProfile(forDefault, base),
                                                 zenor::core::RdpFileEncoding::Utf8);
    }

    auto* vm = new SessionViewModel(this);
    vm->configure(std::move(setup), &vault_);
    // "Somente na próxima conexão": desliga quando a janela desta sessão
    // fechar (DIA-01).
    if (diagnosticLogMode_ == LogNextConnection)
        connect(vm, &QObject::destroyed, this, [this] {
            if (diagnosticLogMode_ == LogNextConnection)
                setDiagnosticLogMode(LogOff);
        });
    if (!vm->startSession()) {
        vm->deleteLater();
        setLastError(tr("Não foi possível iniciar a conexão. Verifique os dados informados."));
        return nullptr;
    }
    watchOutcome(vm, options_.value("address").toString());
    if (!plan.refused.empty() || !plan.ignored.empty()) {
        QStringList notes;
        for (const auto& s : plan.refused)
            notes << QString::fromStdString(s);
        for (const auto& s : plan.ignored)
            notes << QString::fromStdString(s);
        setLastError(
            tr("Algumas unidades não foram compartilhadas: %1").arg(notes.join(QStringLiteral("; "))));
    } else {
        setLastError({});
    }
    return vm;
}

// Resultado da tentativa no histórico (INI-02: "última falha"): a sessão
// que mostra a área de trabalho limpa a falha; a que termina antes disso
// com erro a registra.
void AppController::watchOutcome(SessionViewModel* vm, const QString& address) {
    if (publicMode_)
        return;
    rebuildConnections(); // o histórico acabou de mudar (touch)
    auto reachedDesktop = std::make_shared<bool>(false);
    connect(vm, &SessionViewModel::stateChanged, this, [this, vm, address, reachedDesktop] {
        if (vm->state() == SessionViewModel::Connected && !*reachedDesktop) {
            *reachedDesktop = true;
            recent_.setResult(address.toStdString(), {});
            rebuildConnections();
        } else if (vm->state() == SessionViewModel::Disconnected && !*reachedDesktop &&
                   !vm->errorMessage().isEmpty()) {
            recent_.setResult(address.toStdString(), vm->errorMessage().toStdString());
            rebuildConnections();
        }
    });
}

void AppController::disposeSession(SessionViewModel* session) {
    if (session == nullptr)
        return;
    session->stopSession();
    session->deleteLater();
}

// --- Auxiliares -----------------------------------------------------------

QString AppController::toLocalPath(const QUrl& url) {
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

QString AppController::homePath() const {
    return QDir::homePath();
}

QVariantMap AppController::classifyDrive(const QString& entry) const {
    using zenor::devices::DriveKind;
    const auto info = zenor::devices::classifyDrive(entry.toStdString(), zenor::core::homeDirectory());
    QVariantMap r;
    switch (info.kind) {
    case DriveKind::Folder:
        r["kind"] = QStringLiteral("folder");
        r["label"] = QString::fromStdString(info.resolvedPath.string());
        break;
    case DriveKind::Home:
        r["kind"] = QStringLiteral("home");
        r["label"] = tr("Pasta pessoal (%1)").arg(QDir::homePath());
        break;
    case DriveKind::AllDrives:
        r["kind"] = QStringLiteral("all");
        r["label"] = tr("Todas as unidades e volumes montados, inclusive os conectados depois");
        break;
    case DriveKind::LaterDrives:
        r["kind"] = QStringLiteral("later");
        r["label"] = tr("Unidades que eu conectar depois");
        break;
    case DriveKind::Root:
        r["kind"] = QStringLiteral("root");
        r["label"] = tr("%1 (raiz do sistema: nunca compartilhada)").arg(entry);
        break;
    case DriveKind::WindowsLetter:
        r["kind"] = QStringLiteral("letter");
        r["label"] = tr("%1 (letra do Windows: ignorada)").arg(entry);
        break;
    case DriveKind::Missing:
        r["kind"] = QStringLiteral("missing");
        r["label"] = tr("%1 (não encontrada)").arg(entry);
        break;
    }
    r["sensitive"] = info.sensitive;
    return r;
}

QVariantList AppController::mountedVolumes() const {
    QVariantList out;
    for (const auto& v : zenor::devices::currentMountedVolumes()) {
        QVariantMap m;
        m["path"] = QString::fromStdString(v.path);
        m["label"] = QString::fromStdString(v.label);
        out << m;
    }
    return out;
}
