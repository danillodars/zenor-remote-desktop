#include "ConnectionOptions.h"

#include "core/RdpFileMapper.h"

#include <QStringList>
#include <QVariantList>

#include <algorithm>

using zenor::core::ConnectionProfile;

namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}
std::string ss(const QVariant& v) {
    return v.toString().toStdString();
}

} // namespace

ConnectionOptions::ConnectionOptions(QObject* parent) : QQmlPropertyMap(this, parent) {
    load(ConnectionProfile{}, {}, false);
    // valueChanged só sai para escritas vindas do QML.
    connect(this, &QQmlPropertyMap::valueChanged, this, &ConnectionOptions::edited);
}

QVariantMap ConnectionOptions::toMap(const ConnectionProfile& p) {
    QVariantMap o;
    o["name"] = qs(p.name);
    o["group"] = qs(p.group);
    o["address"] = p.host.empty() ? QString() : qs(zenor::core::RdpFileMapper::formatAddress(p.host, p.port));
    o["username"] = qs(p.username);
    o["domain"] = qs(p.domain);
    o["promptForCredentials"] = p.promptForCredentials;
    o["administrativeSession"] = p.administrativeSession;

    o["fullscreen"] = p.screenMode == zenor::core::ScreenMode::Fullscreen;
    o["desktopWidth"] = p.desktopWidth;
    o["desktopHeight"] = p.desktopHeight;
    o["colorDepth"] = p.colorDepth;
    o["useMultimon"] = p.useMultimon;
    QVariantList monitors;
    for (const auto id : p.selectedMonitors)
        monitors << static_cast<int>(id);
    o["selectedMonitors"] = monitors;
    o["spanMonitors"] = p.spanMonitors;
    o["singleMonInWindowedMode"] = p.singleMonInWindowedMode;
    o["smartSizing"] = p.smartSizing;
    o["dynamicResolution"] = p.dynamicResolution;
    o["displayConnectionBar"] = p.displayConnectionBar;
    o["pinConnectionBar"] = p.pinConnectionBar;

    o["audioMode"] = static_cast<int>(p.audioMode);
    o["audioCapture"] = p.audioCapture;
    o["keyboardHook"] = static_cast<int>(p.keyboardHook);
    o["redirectClipboard"] = p.redirectClipboard;
    o["redirectPrinters"] = p.redirectPrinters;
    o["redirectSmartcards"] = p.redirectSmartcards;
    o["redirectComPorts"] = p.redirectComPorts;
    o["redirectWebAuthn"] = p.redirectWebAuthn;
    QStringList drives;
    for (const auto& d : p.redirectedDrives)
        drives << qs(d);
    o["redirectedDrives"] = drives;
    o["redirectCameras"] = !p.cameraStoreDirect.empty();
    o["redirectUsb"] = !p.usbDeviceStoreDirect.empty();

    o["connectionType"] = p.connectionType;
    o["disableWallpaper"] = p.disableWallpaper;
    o["allowFontSmoothing"] = p.allowFontSmoothing;
    o["allowDesktopComposition"] = p.allowDesktopComposition;
    o["disableFullWindowDrag"] = p.disableFullWindowDrag;
    o["disableMenuAnims"] = p.disableMenuAnims;
    o["disableThemes"] = p.disableThemes;
    o["bitmapCache"] = p.bitmapCache;
    o["autoReconnect"] = p.autoReconnect;

    o["enableNla"] = p.enableNla;
    o["authenticationLevel"] = p.authenticationLevel;
    o["allowLegacyRdpSecurity"] = p.allowLegacyRdpSecurity;

    o["gatewayHost"] = qs(p.gatewayHost);
    o["gatewayUsageMethod"] = p.gatewayUsageMethod;
    o["gatewayCredentialsSource"] = p.gatewayCredentialsSource;
    o["gatewayProfileUsageMethod"] = p.gatewayProfileUsageMethod;
    o["promptCredentialOnce"] = p.promptCredentialOnce;
    o["loadBalanceInfo"] = qs(p.loadBalanceInfo);
    o["sshServer"] = qs(p.sshServer);

    o["alternateShell"] = qs(p.alternateShell);
    o["shellWorkingDirectory"] = qs(p.shellWorkingDirectory);
    o["remoteApplicationMode"] = p.remoteApplicationMode;
    o["remoteApplicationProgram"] = qs(p.remoteApplicationProgram);
    o["remoteApplicationName"] = qs(p.remoteApplicationName);
    o["remoteApplicationCmdline"] = qs(p.remoteApplicationCmdline);

    o["fileDropEnabled"] = p.fileDropEnabled;
    return o;
}

void ConnectionOptions::applyMap(const QVariantMap& o, ConnectionProfile& p) {
    const auto has = [&](const char* key) { return o.contains(QString::fromLatin1(key)); };
    const auto boolOf = [&](const char* key, bool& target) {
        if (has(key))
            target = o.value(key).toBool();
    };
    const auto u32Of = [&](const char* key, std::uint32_t& target) {
        if (has(key))
            target = static_cast<std::uint32_t>(std::max(0, o.value(key).toInt()));
    };
    const auto strOf = [&](const char* key, std::string& target) {
        if (has(key))
            target = ss(o.value(key));
    };

    strOf("name", p.name);
    strOf("group", p.group);
    if (has("address")) {
        const std::string address = ss(o.value("address"));
        if (const auto parsed = zenor::core::RdpFileMapper::parseAddress(address)) {
            p.host = parsed->host;
            p.port = parsed->hasPort ? parsed->port : 3389;
        } else {
            p.host = QString::fromStdString(address).trimmed().toStdString();
            p.port = 3389;
        }
    }
    strOf("username", p.username);
    strOf("domain", p.domain);
    boolOf("promptForCredentials", p.promptForCredentials);
    boolOf("administrativeSession", p.administrativeSession);

    if (has("fullscreen"))
        p.screenMode = o.value("fullscreen").toBool() ? zenor::core::ScreenMode::Fullscreen
                                                      : zenor::core::ScreenMode::Window;
    u32Of("desktopWidth", p.desktopWidth);
    u32Of("desktopHeight", p.desktopHeight);
    u32Of("colorDepth", p.colorDepth);
    boolOf("useMultimon", p.useMultimon);
    if (has("selectedMonitors")) {
        p.selectedMonitors.clear();
        for (const auto& v : o.value("selectedMonitors").toList())
            p.selectedMonitors.push_back(static_cast<std::uint32_t>(v.toInt()));
    }
    boolOf("spanMonitors", p.spanMonitors);
    boolOf("singleMonInWindowedMode", p.singleMonInWindowedMode);
    boolOf("smartSizing", p.smartSizing);
    boolOf("dynamicResolution", p.dynamicResolution);
    boolOf("displayConnectionBar", p.displayConnectionBar);
    boolOf("pinConnectionBar", p.pinConnectionBar);

    if (has("audioMode"))
        p.audioMode = static_cast<zenor::core::AudioMode>(std::clamp(o.value("audioMode").toInt(), 0, 2));
    boolOf("audioCapture", p.audioCapture);
    if (has("keyboardHook"))
        p.keyboardHook =
            static_cast<zenor::core::KeyboardHook>(std::clamp(o.value("keyboardHook").toInt(), 0, 2));
    boolOf("redirectClipboard", p.redirectClipboard);
    boolOf("redirectPrinters", p.redirectPrinters);
    boolOf("redirectSmartcards", p.redirectSmartcards);
    boolOf("redirectComPorts", p.redirectComPorts);
    boolOf("redirectWebAuthn", p.redirectWebAuthn);
    if (has("redirectedDrives")) {
        p.redirectedDrives.clear();
        for (const auto& d : o.value("redirectedDrives").toStringList())
            if (!d.trimmed().isEmpty())
                p.redirectedDrives.push_back(d.trimmed().toStdString());
    }
    // Câmeras e USB: a interface liga/desliga "todos"; listas específicas
    // vindas de arquivos do Windows são preservadas enquanto ligadas.
    if (has("redirectCameras")) {
        if (!o.value("redirectCameras").toBool())
            p.cameraStoreDirect.clear();
        else if (p.cameraStoreDirect.empty())
            p.cameraStoreDirect = "*";
    }
    if (has("redirectUsb")) {
        if (!o.value("redirectUsb").toBool())
            p.usbDeviceStoreDirect.clear();
        else if (p.usbDeviceStoreDirect.empty())
            p.usbDeviceStoreDirect = "*";
    }

    u32Of("connectionType", p.connectionType);
    boolOf("disableWallpaper", p.disableWallpaper);
    boolOf("allowFontSmoothing", p.allowFontSmoothing);
    boolOf("allowDesktopComposition", p.allowDesktopComposition);
    boolOf("disableFullWindowDrag", p.disableFullWindowDrag);
    boolOf("disableMenuAnims", p.disableMenuAnims);
    boolOf("disableThemes", p.disableThemes);
    boolOf("bitmapCache", p.bitmapCache);
    boolOf("autoReconnect", p.autoReconnect);

    boolOf("enableNla", p.enableNla);
    u32Of("authenticationLevel", p.authenticationLevel);
    boolOf("allowLegacyRdpSecurity", p.allowLegacyRdpSecurity);

    strOf("gatewayHost", p.gatewayHost);
    u32Of("gatewayUsageMethod", p.gatewayUsageMethod);
    u32Of("gatewayCredentialsSource", p.gatewayCredentialsSource);
    boolOf("gatewayProfileUsageMethod", p.gatewayProfileUsageMethod);
    boolOf("promptCredentialOnce", p.promptCredentialOnce);
    strOf("loadBalanceInfo", p.loadBalanceInfo);
    strOf("sshServer", p.sshServer);

    strOf("alternateShell", p.alternateShell);
    strOf("shellWorkingDirectory", p.shellWorkingDirectory);
    boolOf("remoteApplicationMode", p.remoteApplicationMode);
    strOf("remoteApplicationProgram", p.remoteApplicationProgram);
    strOf("remoteApplicationName", p.remoteApplicationName);
    strOf("remoteApplicationCmdline", p.remoteApplicationCmdline);

    boolOf("fileDropEnabled", p.fileDropEnabled);
}

void ConnectionOptions::load(const ConnectionProfile& profile, const zenor::core::RdpFileDocument& document,
                             bool needsReview) {
    base_ = profile;
    // Um arquivo de fora nunca escolhe por qual servidor desta pessoa a
    // conexão passa (PRD SSH, SSH-09).
    if (needsReview)
        base_.sshServer.clear();
    document_ = document;
    const QVariantMap map = toMap(base_);
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        insert(it.key(), it.value());
    if (needsReview != needsReview_) {
        needsReview_ = needsReview;
        emit reviewStateChanged();
    }
}

ConnectionProfile ConnectionOptions::profile() const {
    ConnectionProfile p = base_;
    QVariantMap map;
    for (const auto& key : keys())
        map.insert(key, value(key));
    applyMap(map, p);
    return p;
}

void ConnectionOptions::markReviewed(const ConnectionProfile& decided) {
    base_ = decided;
    const QVariantMap map = toMap(decided);
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        insert(it.key(), it.value());
    if (needsReview_) {
        needsReview_ = false;
        emit reviewStateChanged();
    }
}

bool ConnectionOptions::matchesConnectionTypePreset(int connectionType) const {
    if (value("connectionType").toInt() != connectionType)
        return false;
    const auto preset = zenor::core::experiencePreset(static_cast<std::uint32_t>(connectionType));
    return value("disableWallpaper").toBool() == preset.disableWallpaper &&
           value("allowFontSmoothing").toBool() == preset.allowFontSmoothing &&
           value("allowDesktopComposition").toBool() == preset.allowDesktopComposition &&
           value("disableFullWindowDrag").toBool() == preset.disableFullWindowDrag &&
           value("disableMenuAnims").toBool() == preset.disableMenuAnims &&
           value("disableThemes").toBool() == preset.disableThemes;
}

void ConnectionOptions::applyConnectionTypePreset(int connectionType) {
    const auto preset = zenor::core::experiencePreset(static_cast<std::uint32_t>(connectionType));
    insert("connectionType", connectionType);
    insert("disableWallpaper", preset.disableWallpaper);
    insert("allowFontSmoothing", preset.allowFontSmoothing);
    insert("allowDesktopComposition", preset.allowDesktopComposition);
    insert("disableFullWindowDrag", preset.disableFullWindowDrag);
    insert("disableMenuAnims", preset.disableMenuAnims);
    insert("disableThemes", preset.disableThemes);
    emit edited();
}
