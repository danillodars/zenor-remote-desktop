#include "SshController.h"

#include "DiagnosticsSupport.h"
#include "core/Paths.h"
#include "core/ProfileStore.h"
#include "core/RdpFileMapper.h"
#include "ssh/Toolbox.h"
#include "terminal/TerminalText.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <set>
#include <utility>

using namespace zenor::ssh;

namespace {

constexpr int kMaxJumps = 8;
constexpr qint64 kMaxImport = 32 * 1024 * 1024;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Trabalho curto fora da interface (criar uma chave RSA leva segundos).
template <typename Work, typename Done>
void runAside(QObject* owner, Work work, Done done) {
    const auto result = std::make_shared<decltype(work())>();
    auto* thread = QThread::create([work = std::move(work), result]() mutable { *result = work(); });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    QObject::connect(thread, &QThread::finished, owner, [done = std::move(done), result] { done(*result); });
    thread->start();
}

QString keyProblem(const std::string& error) {
    if (error.empty())
        return {};
    if (error == "exists")
        return SshController::tr(
            "Já existe uma chave com esse nome. Escolha outro: o Zenor nunca substitui uma chave.");
    if (error == "invalid-name")
        return SshController::tr("Escolha um nome sem barras nem espaços.");
    if (error == "no-puttygen")
        return SshController::tr("Para importar chaves .ppk, instale o pacote putty-tools.");
    if (error == "passphrase")
        return SshController::tr("A frase de proteção não confere.");
    if (error == "invalid")
        return SshController::tr("O arquivo não é uma chave do PuTTY que possa ser lida.");
    return SshController::tr("Não foi possível gravar a chave.");
}

} // namespace

SshController::SshController(CredentialVault* vault, zenor::core::RecentConnections* recent, bool publicMode,
                             QObject* parent)
    : QObject(parent), vault_(vault), recent_(recent), publicMode_(publicMode) {
    const auto resolver = [this](const std::string& name) { return setupFor(name); };
    tunnels_ = new TunnelManager(resolver, vault, this);
    runner_ = new GroupRunner(resolver, vault, this);
    commands_ = loadCommands();
    macros_ = loadMacros();
    reload();
}

SshController::~SshController() = default;

// --- Conexões salvas ----------------------------------------------------------------

void SshController::reload() {
    saved_ = store_.listAll();
    config_ = SshConfig::load();
    emit connectionsChanged();
}

bool SshController::used() const {
    return !saved_.empty() || tunnels_->count() > 0 ||
           std::any_of(recent_->entries().begin(), recent_->entries().end(),
                       [](const auto& e) { return looksLikeSsh(e.address); });
}

bool SshController::isProduction(const SshProfile& p) const {
    std::vector<std::string> marked;
    const QStringList groups = QSettings().value(QStringLiteral("ssh/productionGroups")).toStringList();
    for (const auto& g : groups)
        marked.push_back(g.toStdString());
    return p.production || groupCovers(marked, p.group);
}

QVariantList SshController::connections() const {
    QVariantList out;
    for (const auto& s : saved_)
        out << QVariantMap{{"name", qs(s.profile.name)},
                           {"group", qs(s.profile.group)},
                           {"address", qs(formatSshAddress(s.profile.username, s.profile.host,
                                                           s.profile.port == 22 ? 0 : s.profile.port))},
                           {"production", isProduction(s.profile)}};
    return out;
}

// Com os grupos de cima: "Clientes/Norte" também traz "Clientes".
QStringList SshController::groups() const {
    QStringList out;
    for (const auto& s : saved_) {
        const QStringList parts = qs(s.profile.group).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (int n = 1; n <= parts.size(); ++n)
            if (const QString g = parts.mid(0, n).join(QLatin1Char('/')); !out.contains(g))
                out << g;
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

bool SshController::groupProduction(const QString& group) const {
    return QSettings().value(QStringLiteral("ssh/productionGroups")).toStringList().contains(group);
}

void SshController::setGroupProduction(const QString& group, bool production) {
    QStringList groups = QSettings().value(QStringLiteral("ssh/productionGroups")).toStringList();
    groups.removeAll(group);
    if (production)
        groups << group;
    QSettings().setValue(QStringLiteral("ssh/productionGroups"), groups);
    emit connectionsChanged();
}

QStringList SshController::groupMembers(const QString& group) const {
    QStringList out;
    for (const auto& s : saved_)
        if (groupCovers({group.toStdString()}, s.profile.group))
            out << qs(s.profile.name);
    return out;
}

bool SshController::removeSaved(const std::string& name) {
    const bool ok = store_.remove(name);
    if (editing_ == qs(name))
        setEditing({});
    reload();
    return ok;
}

bool SshController::restoreSaved(const SshProfile& profile) {
    const bool ok = store_.save(profile);
    reload();
    return ok;
}

bool SshController::duplicateSaved(const std::string& name) {
    const auto found = store_.find(name);
    if (!found)
        return false;
    SshProfile copy = found->profile;
    copy.name = store_.uniqueName(tr("%1 (cópia)").arg(qs(name)).toStdString());
    return restoreSaved(copy);
}

bool SshController::renameSaved(const std::string& name, const std::string& newName) {
    const auto found = store_.find(name);
    if (!found || store_.find(newName))
        return false;
    SshProfile p = found->profile;
    p.name = newName;
    if (!store_.save(p, name))
        return false;
    // Quem aponta para ela pelo nome continua apontando.
    tunnels_->connectionRenamed(name, newName);
    for (const auto& s : store_.listAll()) {
        auto other = s.profile;
        if (std::find(other.jumps.begin(), other.jumps.end(), name) == other.jumps.end())
            continue;
        std::replace(other.jumps.begin(), other.jumps.end(), name, newName);
        store_.save(other);
    }
    if (editing_ == qs(name)) {
        options_.insert("name", qs(newName));
        setEditing(qs(newName));
    }
    reload();
    return true;
}

void SshController::started() {
    if (!publicMode_)
        tunnels_->startWithApp();
}

// --- Resolver o que abrir ---------------------------------------------------------------

std::optional<SshProfile> SshController::profileFor(const QString& text) const {
    const std::string wanted = text.trimmed().toStdString();
    if (wanted.empty())
        return std::nullopt;
    if (const auto explicitly = parseExplicitSsh(wanted)) {
        SshProfile p;
        p.host = explicitly->host;
        p.username = explicitly->user;
        p.port = explicitly->port == 0 ? 22 : explicitly->port;
        return p;
    }
    if (looksLikeSsh(wanted)) // "ssh ..." com algo além do endereço
        return std::nullopt;
    for (const auto& s : saved_)
        if (lower(s.profile.name) == lower(wanted))
            return s.profile;
    // Um endereço já usado por SSH (LST-02).
    if (const auto address = parseSshAddress(wanted)) {
        SshProfile p;
        p.host = address->host;
        p.username = address->user;
        p.port = address->port == 0 ? 22 : address->port;
        const bool rdpToo = recent_->usernameFor(wanted).has_value();
        for (const auto& s : saved_)
            if (!rdpToo && lower(s.profile.host) == lower(p.host) && s.profile.port == p.port &&
                (p.username.empty() || p.username == s.profile.username))
                return s.profile;
        for (const auto& e : recent_->entries()) {
            const auto known = parseExplicitSsh(e.address);
            if (rdpToo || !known || lower(known->host) != lower(p.host) ||
                (known->port == 0 ? 22 : known->port) != p.port ||
                (!p.username.empty() && p.username != known->user))
                continue;
            p.username = known->user;
            return p;
        }
        if (!rdpToo && config_.lookup(address->host).matched)
            return p;
    }
    return std::nullopt;
}

bool SshController::isSsh(const QString& text) const {
    return looksLikeSsh(text.trimmed().toStdString()) || profileFor(text).has_value();
}

QString SshController::addressProblem(const QString& text) const {
    if (text.trimmed().isEmpty() || profileFor(text) || !looksLikeSsh(text.trimmed().toStdString()))
        return {};
    return tr("Endereço SSH inválido. Exemplos: ssh://maria@servidor01 ou ssh maria@servidor01 -p 2222.");
}

// O que a pessoa escreveu na conexão vale sobre o ~/.ssh/config (SSH-07).
void SshController::applyConfig(SshProfile& p, QStringList* ignored, std::string* proxyCommand) const {
    const auto h = config_.lookup(p.host);
    if (!h.hostName.empty())
        p.host = h.hostName;
    if (p.port == 22 && h.port != 0)
        p.port = h.port;
    if (p.username.empty())
        p.username = h.user;
    if (p.identityFile.empty() && !h.identityFiles.empty())
        p.identityFile = h.identityFiles.front();
    if (h.matched) {
        if (h.compression)
            p.compression = p.compression || *h.compression;
        if (h.serverAliveInterval && p.keepAliveSeconds == SshProfile{}.keepAliveSeconds &&
            *h.serverAliveInterval > 0)
            p.keepAliveSeconds = std::min(*h.serverAliveInterval, 3600);
    }
    if (p.jumps.empty() && p.proxyKind == ProxyKind::None) {
        if (!h.proxyJump.empty()) {
            for (const auto& j : qs(h.proxyJump).split(QLatin1Char(','), Qt::SkipEmptyParts))
                p.jumps.push_back(j.trimmed().toStdString());
        } else if (proxyCommand != nullptr) {
            *proxyCommand = h.proxyCommand;
        }
    }
    if (ignored != nullptr)
        for (const auto& d : h.ignored)
            *ignored << qs(d);
}

void SshController::resolveJumps(const std::vector<std::string>& names, std::vector<SshProfile>& out,
                                 int depth) const {
    for (const auto& name : names) {
        if (depth > kMaxJumps || out.size() >= static_cast<std::size_t>(kMaxJumps))
            return; // um ciclo: "a" salta por "b", que salta por "a"
        SshProfile jump;
        const auto it =
            std::find_if(saved_.begin(), saved_.end(), [&](const auto& s) { return s.profile.name == name; });
        if (it != saved_.end()) {
            jump = it->profile;
        } else if (const auto address = parseSshAddress(name)) {
            jump.host = address->host;
            jump.username = address->user;
            jump.port = address->port == 0 ? 22 : address->port;
        } else {
            jump.host = name; // falha dizendo qual servidor
        }
        applyConfig(jump, nullptr, nullptr);
        const auto before = std::exchange(jump.jumps, {});
        resolveJumps(before, out, depth + 1);
        out.push_back(std::move(jump));
    }
}

SshController::Prepared SshController::resolve(SshProfile profile) const {
    Prepared out;
    applyConfig(profile, &out.ignored, &out.proxyCommand);
    resolveJumps(profile.jumps, out.setup.jumps, 0);
    out.setup.profile = std::move(profile);
    out.setup.publicMode = publicMode_;
    out.recent = out.setup.profile.targetKey();
    return out;
}

std::optional<SshLink::Setup> SshController::setupFor(const std::string& server) const {
    auto profile = profileFor(qs(server));
    if (!profile) {
        const auto address = parseSshAddress(server);
        if (!address)
            return std::nullopt;
        profile = SshProfile{};
        profile->host = address->host;
        profile->username = address->user;
        profile->port = address->port == 0 ? 22 : address->port;
    }
    return resolve(std::move(*profile)).setup; // um ProxyCommand não confirmado não roda
}

QVariantMap SshController::describePrepared(bool external) {
    const auto& p = *prepared_;
    const auto problems = p.setup.profile.validate();
    if (!problems.empty()) {
        prepared_.reset();
        return {{"ok", false}, {"error", tr("Confira o endereço e as opções da conexão.")}};
    }
    QStringList path;
    for (const auto& j : p.setup.jumps)
        path << SshLink::serverLabel(j.username, j.host, j.port);
    return {{"ok", true},
            {"server",
             SshLink::serverLabel(p.setup.profile.username, p.setup.profile.host, p.setup.profile.port)},
            {"jumps", path},
            {"external", external},
            {"proxyCommand", qs(zenor::terminal::displayText(p.proxyCommand, 1000))},
            {"ignored", p.ignored},
            {"confirm", external || !p.proxyCommand.empty()}};
}

QVariantMap SshController::prepare(const QString& text, bool external) {
    prepared_.reset();
    // De fora, só um endereço: nunca o nome de uma conexão salva, que pode
    // ter comando ou túnel (LST-07).
    std::optional<SshProfile> profile;
    if (!external) {
        profile = profileFor(text);
    } else if (const auto address = parseExplicitSsh(text.trimmed().toStdString())) {
        profile = SshProfile{};
        profile->host = address->host;
        profile->username = address->user;
        profile->port = address->port == 0 ? 22 : address->port;
    }
    if (!profile)
        return {{"ok", false},
                {"error", tr("Esse endereço SSH não é válido ou traz mais do que um endereço.")}};
    prepared_ = resolve(std::move(*profile));
    return describePrepared(external);
}

QVariantMap SshController::prepareEditing() {
    prepared_ = resolve(options_.profile());
    return describePrepared(false);
}

TerminalSession* SshController::openPrepared(bool allowProxyCommand) {
    if (!prepared_)
        return nullptr;
    auto p = std::move(*prepared_);
    prepared_.reset();
    if (allowProxyCommand)
        p.setup.profile.proxyCommand = p.proxyCommand;
    else if (!p.proxyCommand.empty())
        return nullptr;
    return open(std::move(p));
}

TerminalSession* SshController::open(Prepared p) {
    TerminalSession::Options o;
    o.production = isProduction(p.setup.profile);
    o.tunnels = tunnels_->sessionTunnels(p.setup.profile.name);
    const std::string address = p.recent;
    if (!publicMode_) {
        recent_->touch(address, p.setup.profile.username);
        emit recentsChanged();
    }
    o.setup = std::move(p.setup);
    auto* session = new TerminalSession(std::move(o), &settings_, vault_, this);
    watch(session, address);
    return session;
}

void SshController::watch(TerminalSession* session, const std::string& address) {
    connect(
        session, &TerminalSession::commandFinished, this,
        [this, session](bool known, int status, qint64 ms) { notifyFinished(session, known, status, ms); });
    if (publicMode_ || address.empty())
        return;
    const auto reached = std::make_shared<bool>(false);
    connect(session->link(), &SshLink::opened, this, [this, address, reached] {
        *reached = true;
        recent_->setResult(address, {});
        emit recentsChanged();
    });
    connect(session->link(), &SshLink::closed, this, [this, session, address, reached](bool wasError) {
        if (!wasError || *reached)
            return;
        recent_->setResult(address, session->link()->errorTitle().toStdString());
        emit recentsChanged();
    });
}

TerminalSession* SshController::duplicate(TerminalSession* session) {
    if (session == nullptr)
        return nullptr;
    if (session->local())
        return openLocal();
    // O perfil como está nesta aba, com o salto já resolvido.
    Prepared p;
    const auto setup =
        setupFor(session->profile().name.empty() ? session->profile().targetKey() : session->profile().name);
    if (setup)
        p.setup = *setup;
    else
        p.setup.profile = session->profile();
    p.setup.profile.proxyCommand = session->profile().proxyCommand; // já aceito nesta conexão
    p.setup.publicMode = publicMode_;
    p.recent = p.setup.profile.targetKey();
    return open(std::move(p));
}

TerminalSession* SshController::openLocal() {
    TerminalSession::Options o;
    o.local = true;
    auto* session = new TerminalSession(std::move(o), &settings_, vault_, this);
    watch(session, {});
    return session;
}

void SshController::dispose(TerminalSession* session) {
    if (session != nullptr)
        session->deleteLater();
}

void SshController::rememberTabs(const QStringList& connections) {
    if (!publicMode_)
        QSettings().setValue(QStringLiteral("ssh/tabs"), connections);
}

QStringList SshController::tabsToRestore() const {
    if (publicMode_ || !settings_.restoreTabs())
        return {};
    QStringList out;
    const QStringList saved = QSettings().value(QStringLiteral("ssh/tabs")).toStringList();
    for (const auto& t : saved)
        if (profileFor(t))
            out << t;
    return out;
}

// --- Editor ----------------------------------------------------------------------------------

void SshController::setEditing(const QString& name) {
    if (editing_ == name)
        return;
    editing_ = name;
    emit editingChanged();
}

void SshController::newConnection(const QString& address) {
    setEditing({});
    auto profile = address.isEmpty() ? std::nullopt : profileFor(address);
    if (profile)
        profile->name.clear();
    options_.load(profile.value_or(SshProfile{}));
}

bool SshController::loadConnection(const QString& name) {
    const auto found = store_.find(name.toStdString());
    if (!found)
        return false;
    setEditing({}); // carregar não é editar
    options_.load(found->profile);
    setEditing(name);
    return true;
}

void SshController::loadAddress(const QString& address, const QString& username) {
    newConnection(address);
    if (!username.isEmpty())
        options_.insert("username", username);
}

QStringList SshController::problems() const {
    QStringList out;
    const auto p = options_.profile();
    if (p.host.empty())
        return {tr("Informe o endereço do servidor.")};
    if (!parseSshAddress(formatSshAddress({}, p.host, p.port)))
        out << tr("Endereço inválido. Exemplos: servidor01, 192.168.0.10 ou 2001:db8::1.");
    if (p.proxyKind != ProxyKind::None && p.proxyHost.empty())
        out << tr("Informe o endereço do proxy.");
    if (std::any_of(p.environment.begin(), p.environment.end(), [](const std::string& e) {
            return e.find('=') == std::string::npos || e.front() == '=';
        }))
        out << tr("Cada variável de ambiente precisa ser NOME=valor.");
    return out;
}

QString SshController::save() {
    if (publicMode_)
        return tr("No modo público nada é gravado.");
    auto p = options_.profile();
    if (const auto list = problems(); !list.isEmpty())
        return list.first();
    if (p.name.empty()) {
        p.name = store_.uniqueName(p.address());
        options_.insert("name", qs(p.name));
    }
    const std::string previous = editing_.toStdString();
    if (p.name != previous && store_.find(p.name))
        return tr("Já existe uma conexão com esse nome.");
    if (!previous.empty() && p.name != previous) {
        if (!renameSaved(previous, p.name))
            return tr("Não foi possível gravar o arquivo.");
    }
    if (!store_.save(p))
        return tr("Não foi possível gravar o arquivo.");
    setEditing(qs(p.name));
    reload();
    return {};
}

void SshController::autoSave() {
    if (!editing_.isEmpty() && problems().isEmpty())
        (void)save();
}

QStringList SshController::charsets() const {
    return {QStringLiteral("UTF-8"),        QStringLiteral("ISO-8859-1"), QStringLiteral("ISO-8859-15"),
            QStringLiteral("WINDOWS-1252"), QStringLiteral("CP850"),      QStringLiteral("CP437"),
            QStringLiteral("KOI8-R"),       QStringLiteral("SHIFT_JIS"),  QStringLiteral("EUC-JP"),
            QStringLiteral("GB18030"),      QStringLiteral("BIG5"),       QStringLiteral("EUC-KR")};
}

// --- Comandos salvos e macros (ABA-07, ABA-11) --------------------------------------------------

QVariantList SshController::commands() const {
    QVariantList out;
    for (const auto& c : commands_)
        out << QVariantMap{{"name", qs(c.name)},
                           {"description", qs(c.description)},
                           {"group", qs(c.group)},
                           {"command", qs(c.command)}};
    return out;
}

QVariantList SshController::commandFields(const QString& command) const {
    QVariantList out;
    for (const auto& f : snippetFields(command.toStdString())) {
        QStringList options;
        for (const auto& o : f.options)
            options << qs(o);
        out << QVariantMap{
            {"name", qs(f.name)}, {"value", qs(f.defaultValue)}, {"options", options}, {"secret", f.secret}};
    }
    return out;
}

QString SshController::fillCommand(const QString& command, const QVariantMap& values) const {
    std::map<std::string, std::string> all;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        all[it.key().toStdString()] = it.value().toString().toStdString();
    return qs(expandSnippet(command.toStdString(), all));
}

namespace {

// Um item por nome; 'previous' = o que está sendo alterado.
template <typename Item>
bool putItem(std::vector<Item>& all, const std::string& previous, Item item) {
    const auto named = [&](const std::string& name) {
        return std::find_if(all.begin(), all.end(), [&](const Item& i) { return i.name == name; });
    };
    if (item.name != previous && named(item.name) != all.end())
        return false;
    if (const auto it = named(previous); it != all.end() && !previous.empty())
        *it = std::move(item);
    else
        all.push_back(std::move(item));
    return true;
}

} // namespace

QString SshController::saveCommand(const QString& previous, const QVariantMap& v) {
    SavedCommand c;
    c.name = v.value("name").toString().trimmed().toStdString();
    c.description = v.value("description").toString().trimmed().toStdString();
    c.group = v.value("group").toString().trimmed().toStdString();
    c.command = v.value("command").toString().toStdString();
    if (c.name.empty() || c.name.find(']') != std::string::npos)
        return tr("Dê um nome ao comando.");
    if (trimmed(c.command).empty())
        return tr("Escreva o comando.");
    if (!putItem(commands_, previous.toStdString(), std::move(c)))
        return tr("Já existe um comando com esse nome.");
    emit commandsChanged();
    return publicMode_ || saveCommands(commands_) ? QString() : tr("Não foi possível gravar o arquivo.");
}

void SshController::removeCommand(const QString& name) {
    std::erase_if(commands_, [&](const auto& c) { return c.name == name.toStdString(); });
    if (!publicMode_)
        saveCommands(commands_);
    emit commandsChanged();
}

QVariantList SshController::macros() const {
    QVariantList out;
    for (const auto& m : macros_)
        out << QVariantMap{{"name", qs(m.name)}, {"text", qs(m.text)}, {"shortcut", qs(m.shortcut)}};
    return out;
}

QString SshController::saveMacro(const QString& previous, const QVariantMap& v) {
    SavedMacro m;
    m.name = v.value("name").toString().trimmed().toStdString();
    m.text = v.value("text").toString().toStdString();
    m.shortcut = v.value("shortcut").toString().trimmed().toStdString();
    if (m.name.empty() || m.name.find(']') != std::string::npos)
        return tr("Dê um nome à macro.");
    if (m.text.empty())
        return tr("A macro está vazia.");
    for (const auto& other : macros_)
        if (!m.shortcut.empty() && other.shortcut == m.shortcut && other.name != previous.toStdString())
            return tr("O atalho já é da macro %1.").arg(qs(other.name));
    if (!putItem(macros_, previous.toStdString(), std::move(m)))
        return tr("Já existe uma macro com esse nome.");
    emit macrosChanged();
    return publicMode_ || saveMacros(macros_) ? QString() : tr("Não foi possível gravar o arquivo.");
}

void SshController::removeMacro(const QString& name) {
    std::erase_if(macros_, [&](const auto& m) { return m.name == name.toStdString(); });
    if (!publicMode_)
        saveMacros(macros_);
    emit macrosChanged();
}

// --- Chaves (CHV-01 a CHV-04) ---------------------------------------------------------------------

bool SshController::agentAvailable() const {
    return !qEnvironmentVariableIsEmpty("SSH_AUTH_SOCK");
}

bool SshController::puttygenAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("puttygen")).isEmpty();
}

QVariantList SshController::keys() const {
    QVariantList out;
    for (const auto& k : listKeys())
        out << QVariantMap{{"file", qs(k.file.string())},
                           {"name", qs(k.file.filename().string())},
                           {"type", qs(k.type)},
                           {"fingerprint", qs(k.fingerprint)},
                           {"comment", qs(zenor::terminal::displayText(k.comment))},
                           {"hasPublic", !k.publicLine.empty()},
                           {"passphrase", k.hasPassphrase}};
    return out;
}

void SshController::generateKey(const QString& name, int kind, const QString& passphrase,
                                const QString& comment) {
    const auto file = zenor::core::homeDirectory() / ".ssh" / name.trimmed().toStdString();
    if (name.trimmed().isEmpty() || name.contains(QLatin1Char('/')) ||
        name.trimmed().contains(QLatin1Char(' '))) {
        emit keyReady({}, keyProblem("invalid-name"));
        return;
    }
    runAside(
        this,
        [file, kind, secret = passphrase.toStdString(), comment = comment.toStdString()]() mutable {
            auto error =
                zenor::ssh::generateKey(file, static_cast<KeyKind>(std::clamp(kind, 0, 2)), secret, comment);
            wipeSecret(secret);
            return error;
        },
        [this, file](const std::string& error) {
            emit keyReady(error.empty() ? qs(file.string()) : QString(), keyProblem(error));
        });
}

void SshController::importKey(const QUrl& file, const QString& name, const QString& passphrase) {
    const auto target = zenor::core::homeDirectory() / ".ssh" / name.trimmed().toStdString();
    if (name.trimmed().isEmpty() || name.contains(QLatin1Char('/'))) {
        emit keyReady({}, keyProblem("invalid-name"));
        return;
    }
    runAside(
        this,
        [from = file.toLocalFile().toStdString(), target, secret = passphrase.toStdString()]() mutable {
            auto error = importPpk(from, target, secret);
            wipeSecret(secret);
            return error;
        },
        [this, target](const std::string& error) {
            emit keyReady(error.empty() ? qs(target.string()) : QString(), keyProblem(error));
        });
}

bool SshController::keyNeedsPassphrase(const QUrl& file) const {
    return ppkNeedsPassphrase(file.toLocalFile().toStdString());
}

QString SshController::publicKey(const QString& file) const {
    for (const auto& k : listKeys())
        if (k.file == std::filesystem::path(file.toStdString()))
            return qs(k.publicLine);
    return {};
}

void SshController::finishInstall(const QString& stage, const QString& message) {
    if (testLink_) {
        testLink_->disconnect(this);
        testLink_->close();
        testLink_->deleteLater();
        testLink_.clear();
        emit testLinkChanged();
    }
    installSession_.clear();
    emit installProgress(stage, message);
}

void SshController::cancelInstall() {
    if (installSession_ || testLink_)
        finishInstall(QStringLiteral("failed"), tr("Cancelado. A conexão continua como estava."));
}

void SshController::installKey(TerminalSession* session, const QString& file) {
    if (session == nullptr || installSession_)
        return;
    const QString line = publicKey(file);
    const auto command = line.isEmpty() ? std::string() : installKeyCommand(line.toStdString());
    if (command.empty() || !session->link()->connected()) {
        emit installProgress(QStringLiteral("failed"),
                             line.isEmpty() ? tr("Falta a chave pública (o arquivo .pub) dessa chave.")
                                            : tr("A conexão precisa estar aberta."));
        return;
    }
    installSession_ = session;
    emit installProgress(QStringLiteral("installing"), tr("Instalando a chave no servidor..."));
    session->runCommand(command, [this, file](int status, const std::string&) {
        if (!installSession_)
            return;
        if (status != 0) {
            finishInstall(
                QStringLiteral("failed"),
                tr("O servidor não deixou gravar em ~/.ssh/authorized_keys. Nada mudou na conexão."));
            return;
        }
        emit installProgress(QStringLiteral("testing"),
                             tr("Conferindo se a entrada com a chave funciona..."));
        SshLink::Setup setup;
        const auto& p = installSession_->profile();
        if (auto resolved = setupFor(p.name.empty() ? p.targetKey() : p.name))
            setup = std::move(*resolved);
        setup.profile.username = p.username;
        setup.profile.proxyCommand = p.proxyCommand;
        setup.profile.identityFile = file.toStdString();
        setup.profile.useAgent = false;
        setup.keyOnly = true;
        testLink_ = new SshLink(this);
        testLink_->configure(std::move(setup), vault_);
        connect(testLink_, &SshLink::opened, this, [this, file] {
            // Só agora a conexão salva passa a usar a chave.
            const std::string name = installSession_ ? installSession_->profile().name : std::string();
            bool changed = false;
            if (auto found = store_.find(name); !name.empty() && found) {
                found->profile.identityFile = file.toStdString();
                found->profile.promptForPassword = false;
                changed = store_.save(found->profile);
                if (changed && editing_ == qs(name))
                    options_.insert("identityFile", file);
                reload();
            }
            finishInstall(QStringLiteral("done"),
                          changed ? tr("Pronto. Esta conexão agora entra com a chave.")
                                  : tr("Pronto. O servidor aceita a chave. Salve a conexão e escolha a chave "
                                       "em Básico para usá-la sempre."));
        });
        connect(testLink_, &SshLink::closed, this, [this](bool) {
            finishInstall(
                QStringLiteral("failed"),
                tr("A chave foi gravada, mas o servidor não a aceitou: %1 A conexão continua como estava.")
                    .arg(testLink_ ? testLink_->errorTitle() : QString()));
        });
        emit testLinkChanged();
        testLink_->open();
    });
}

// --- Servidores conhecidos ----------------------------------------------------------------------------

QVariantList SshController::knownHosts() const {
    QVariantList out;
    for (const auto& e : KnownHosts().entries())
        out << QVariantMap{{"hosts", qs(zenor::terminal::displayText(e.hosts))},
                           {"type", qs(e.keyType)},
                           {"fingerprint", qs(e.fingerprint)},
                           {"hashed", e.hashed},
                           {"revoked", e.revoked},
                           {"line", qs(e.line)}};
    return out;
}

bool SshController::removeKnownHost(const QString& line) {
    return KnownHosts().removeLine(line.toStdString());
}

// --- Importar e exportar ---------------------------------------------------------------------------------

QVariantMap SshController::showImport(std::vector<ImportedConnection> found) {
    import_ = std::move(found);
    if (import_.empty())
        return {{"error", tr("Nenhuma conexão encontrada.")}};
    const auto note = [](const std::string& id) -> QString {
        if (id == "key")
            return tr("a chave não foi encontrada neste computador: escolha outra em Básico");
        if (id == "proxy")
            return tr("o proxy não veio: confira em Segurança e rede");
        if (id == "tunnels")
            return tr("os túneis não vieram: crie em Túneis");
        if (id == "credential")
            return tr("usa uma credencial salva no MobaXterm, e senhas não são importadas");
        if (id == "jump")
            return tr("o servidor de salto não veio");
        if (id == "proxycommand")
            return tr("usa um comando de transporte, que é lido do ~/.ssh/config e pede confirmação");
        return tr("a opção %1 não é usada pelo Zenor").arg(qs(id));
    };
    QVariantList items;
    const zenor::core::ProfileStore rdp;
    for (const auto& c : import_) {
        QStringList notes;
        for (const auto& n : c.notes)
            notes << note(n);
        const bool ssh = c.kind == ImportedConnection::Kind::Ssh;
        const bool unsupported = c.kind == ImportedConnection::Kind::Unsupported;
        if (unsupported)
            notes = {tr("o Zenor não abre conexões do tipo %1").arg(qs(c.sourceType))};
        items << QVariantMap{
            {"name", qs(c.profile.displayName())},
            {"group", qs(c.profile.group)},
            {"address", SshLink::serverLabel(c.profile.username, c.profile.host, ssh ? c.profile.port : 22)},
            {"kind", unsupported ? QStringLiteral("unsupported")
                     : ssh       ? QStringLiteral("ssh")
                                 : QStringLiteral("rdp")},
            {"notes", notes},
            {"exists", !unsupported && (ssh ? store_.find(c.profile.name).has_value()
                                            : rdp.findByName(c.profile.name).has_value())}};
    }
    return {{"items", items}};
}

QVariantMap SshController::previewImport(const QUrl& file) {
    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxImport)
        return {{"error", tr("Não foi possível abrir o arquivo.")}};
    return showImport(importConnections(f.readAll().toStdString()));
}

QVariantMap SshController::previewSystem(const QString& source) {
    if (source == QLatin1String("putty"))
        return showImport(importPuttyDirectory(zenor::core::homeDirectory() / ".putty" / "sessions"));
    return showImport(importSshConfig(SshConfig::load()));
}

int SshController::importSelected(const QList<int>& rows) {
    if (publicMode_)
        return 0;
    int done = 0;
    bool anyRdp = false;
    zenor::core::ProfileStore rdp;
    for (const int row : rows) {
        if (row < 0 || row >= static_cast<int>(import_.size()))
            continue;
        const auto& c = import_[static_cast<std::size_t>(row)];
        SshProfile p = c.profile;
        if (p.name.empty())
            p.name = p.address();
        if (c.kind == ImportedConnection::Kind::Ssh) {
            p.name = store_.uniqueName(p.name); // nunca substitui uma existente
            done += store_.save(p) ? 1 : 0;
        } else if (c.kind == ImportedConnection::Kind::Rdp) {
            zenor::core::ConnectionProfile r;
            const std::string base = p.name;
            for (int n = 2; rdp.findByName(p.name); ++n)
                p.name = base + " " + std::to_string(n);
            r.name = p.name;
            r.group = p.group;
            r.host = p.host;
            r.port = p.port;
            r.username = p.username;
            if (!rdp.save(r).empty()) {
                ++done;
                anyRdp = true;
            }
        }
    }
    import_.clear();
    reload();
    if (anyRdp)
        emit rdpImported();
    return done;
}

QString SshController::exportTo(const QUrl& file) const {
    QFile f(file.toLocalFile());
    const QByteArray text = QByteArray::fromStdString(store_.exportAll());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(text) != text.size())
        return tr("Não foi possível gravar o arquivo.");
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    return {};
}

// --- Aviso de comando terminado (TER-17)
// ---------------------------------------------------------------------

void SshController::notifyFinished(TerminalSession* session, bool known, int status, qint64 ms) {
    if (!settings_.notifyFinished() || session->focused() || ms < settings_.notifyAfterSeconds() * 1000LL)
        return;
    const qint64 seconds = ms / 1000;
    const QString duration = seconds >= 3600 ? tr("%1 h %2 min").arg(seconds / 3600).arg(seconds / 60 % 60)
                             : seconds >= 60 ? tr("%1 min %2 s").arg(seconds / 60).arg(seconds % 60)
                                             : tr("%1 s").arg(seconds);
    const QString result = !known        ? tr("O comando terminou")
                           : status == 0 ? tr("O comando deu certo")
                                         : tr("O comando falhou com o código %1").arg(status);
    // O texto do comando nunca vai para a notificação.
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    if (notifications_.empty())
        bus.connect(QStringLiteral("org.freedesktop.Notifications"),
                    QStringLiteral("/org/freedesktop/Notifications"),
                    QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("ActionInvoked"), this,
                    SLOT(onNotificationAction(uint, QString)));
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
        QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    call << QStringLiteral("Zenor Remote Desktop") << 0U << QStringLiteral("zenor-remote-desktop")
         << session->name() << tr("%1 depois de %2.").arg(result, duration)
         << QStringList{QStringLiteral("default"), tr("Mostrar")}
         << QVariantMap{{"desktop-entry", QStringLiteral("zenor-remote-desktop")}} << -1;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, guard = QPointer<TerminalSession>(session)](QDBusPendingCallWatcher* w) {
                const QDBusPendingReply<uint> reply = *w;
                if (!reply.isError())
                    notifications_[reply.value()] = guard;
                w->deleteLater();
            });
}

void SshController::onNotificationAction(uint id, const QString&) {
    const auto it = notifications_.find(id);
    if (it != notifications_.end() && it->second)
        emit sessionAttention(it->second);
}
