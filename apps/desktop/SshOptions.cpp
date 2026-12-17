#include "SshOptions.h"

#include <QStringList>

#include <algorithm>

using zenor::ssh::ProxyKind;
using zenor::ssh::SshProfile;

namespace {

QStringList listOf(const std::vector<std::string>& values) {
    QStringList out;
    for (const auto& v : values)
        out << QString::fromStdString(v);
    return out;
}

std::vector<std::string> vectorOf(const QVariant& value) {
    std::vector<std::string> out;
    const QStringList list = value.toStringList();
    for (const auto& v : list)
        if (!v.trimmed().isEmpty())
            out.push_back(v.trimmed().toStdString());
    return out;
}

// Cada opção uma vez só: 'visit' lê ou grava o mesmo conjunto.
template <typename Profile, typename Visitor>
void visitOptions(Profile& p, Visitor visit) {
    visit("name", p.name);
    visit("group", p.group);
    visit("host", p.host);
    visit("username", p.username);
    visit("color", p.color);
    visit("production", p.production);
    visit("identityFile", p.identityFile);
    visit("useAgent", p.useAgent);
    visit("agentForwarding", p.agentForwarding);
    visit("promptForPassword", p.promptForPassword);
    visit("jumps", p.jumps);
    visit("proxyHost", p.proxyHost);
    visit("keepAliveSeconds", p.keepAliveSeconds);
    visit("autoReconnect", p.autoReconnect);
    visit("compression", p.compression);
    visit("legacyAlgorithms", p.legacyAlgorithms);
    visit("command", p.command);
    visit("keepOpenAfterCommand", p.keepOpenAfterCommand);
    visit("persistentSession", p.persistentSession);
    visit("sendLocale", p.sendLocale);
    visit("environment", p.environment);
    visit("colorScheme", p.colorScheme);
    visit("fontFamily", p.fontFamily);
    visit("fontSize", p.fontSize);
    visit("scrollback", p.scrollback);
    visit("charset", p.charset);
    visit("backspaceCtrlH", p.backspaceCtrlH);
    visit("pasteDelayMs", p.pasteDelayMs);
    visit("logOutput", p.logOutput);
    visit("monitor", p.monitor);
    visit("filesPanel", p.filesPanel);
    visit("filesOnly", p.filesOnly);
    visit("x11", p.x11);
    visit("x11Trusted", p.x11Trusted);
}

struct Reader {
    QVariantMap& map;
    void operator()(const char* key, const std::string& v) const { map[key] = QString::fromStdString(v); }
    void operator()(const char* key, bool v) const { map[key] = v; }
    void operator()(const char* key, int v) const { map[key] = v; }
    void operator()(const char* key, const std::vector<std::string>& v) const { map[key] = listOf(v); }
};

struct Writer {
    const QVariantMap& map;
    void operator()(const char* key, std::string& v) const {
        if (map.contains(key))
            v = map.value(key).toString().trimmed().toStdString();
    }
    void operator()(const char* key, bool& v) const {
        if (map.contains(key))
            v = map.value(key).toBool();
    }
    void operator()(const char* key, int& v) const {
        if (map.contains(key))
            v = map.value(key).toInt();
    }
    void operator()(const char* key, std::vector<std::string>& v) const {
        if (map.contains(key))
            v = vectorOf(map.value(key));
    }
};

std::uint16_t portOf(const QVariant& value, std::uint16_t fallback) {
    const int port = value.toInt();
    return port >= 1 && port <= 65535 ? static_cast<std::uint16_t>(port) : fallback;
}

} // namespace

SshOptions::SshOptions(QObject* parent) : QQmlPropertyMap(this, parent) {
    load({});
    connect(this, &QQmlPropertyMap::valueChanged, this, &SshOptions::edited);
}

QVariantMap SshOptions::toMap(const SshProfile& p) {
    QVariantMap map;
    visitOptions(p, Reader{map});
    map["port"] = p.port;
    map["proxyKind"] = static_cast<int>(p.proxyKind);
    map["proxyPort"] = p.proxyPort;
    return map;
}

void SshOptions::applyMap(const QVariantMap& map, SshProfile& p) {
    visitOptions(p, Writer{map});
    if (map.contains("port"))
        p.port = portOf(map.value("port"), 22);
    if (map.contains("proxyPort"))
        p.proxyPort = portOf(map.value("proxyPort"), 1080);
    if (map.contains("proxyKind"))
        p.proxyKind = static_cast<ProxyKind>(std::clamp(map.value("proxyKind").toInt(), 0, 2));
}

void SshOptions::load(const SshProfile& profile) {
    const QVariantMap map = toMap(profile);
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        insert(it.key(), it.value());
}

SshProfile SshOptions::profile() const {
    QVariantMap map;
    const QStringList names = keys();
    for (const auto& key : names)
        map.insert(key, value(key));
    SshProfile p;
    applyMap(map, p);
    return p;
}
