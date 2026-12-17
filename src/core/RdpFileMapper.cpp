#include "core/RdpFileMapper.h"

#include <array>
#include <charconv>
#include <string_view>

namespace zenor::core {

namespace {

using P = ConnectionProfile;

std::int64_t b(bool v) {
    return v ? 1 : 0;
}

// Campo inteiro (ou booleano 0/1) do .rdp.
struct IntField {
    const char* key;
    std::int64_t (*get)(const P&);
    void (*set)(P&, std::int64_t);
    // Valor que o MSTSC assume quando a chave não está no arquivo. Depende
    // do perfil em poucos casos (opções de experiência seguem a velocidade).
    std::int64_t (*absent)(const P&);
    // Gravado em documentos novos mesmo com o valor padrão (chaves que o
    // MSTSC sempre grava no Default.rdp).
    bool alwaysWrite;
};

// Campo de texto: vazio equivale a ausente.
struct StringField {
    const char* key;
    std::string (*get)(const P&);
    void (*set)(P&, const std::string&);
};

constexpr std::int64_t kNoValue = -1;

// Resoluções de "desktop size id" (0..4).
constexpr std::array<std::array<std::uint32_t, 2>, 5> kSizeIds = {
    {{640, 480}, {800, 600}, {1024, 768}, {1280, 1024}, {1600, 1200}}};

std::int64_t sizeFromId(const P& p, std::size_t axis) {
    if (p.desktopSizeId < 0 || p.desktopSizeId > 4)
        return 0;
    return kSizeIds[static_cast<std::size_t>(p.desktopSizeId)][axis];
}

const std::array kIntFields = {
    IntField{"screen mode id", [](const P& p) -> std::int64_t { return static_cast<int>(p.screenMode); },
             [](P& p, std::int64_t v) {
                 if (v == 1 || v == 2)
                     p.screenMode = static_cast<ScreenMode>(v);
             },
             [](const P&) -> std::int64_t { return 2; }, true},
    IntField{"desktopwidth", [](const P& p) -> std::int64_t { return p.desktopWidth; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 8192)
                     p.desktopWidth = static_cast<std::uint32_t>(v);
             },
             [](const P& p) { return sizeFromId(p, 0); }, false},
    IntField{"desktopheight", [](const P& p) -> std::int64_t { return p.desktopHeight; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 8192)
                     p.desktopHeight = static_cast<std::uint32_t>(v);
             },
             [](const P& p) { return sizeFromId(p, 1); }, false},
    IntField{"desktop size id", [](const P& p) -> std::int64_t { return p.desktopSizeId; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 4)
                     p.desktopSizeId = static_cast<std::int32_t>(v);
             },
             [](const P&) -> std::int64_t { return kNoValue; }, false},
    IntField{"session bpp", [](const P& p) -> std::int64_t { return p.colorDepth; },
             [](P& p, std::int64_t v) {
                 if (v == 8 || v == 15 || v == 16 || v == 24 || v == 32)
                     p.colorDepth = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 32; }, true},
    IntField{"use multimon", [](const P& p) { return b(p.useMultimon); },
             [](P& p, std::int64_t v) { p.useMultimon = v != 0; }, [](const P&) -> std::int64_t { return 0; },
             true},
    IntField{"span monitors", [](const P& p) { return b(p.spanMonitors); },
             [](P& p, std::int64_t v) { p.spanMonitors = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, false},
    IntField{"singlemoninwindowedmode", [](const P& p) { return b(p.singleMonInWindowedMode); },
             [](P& p, std::int64_t v) { p.singleMonInWindowedMode = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, false},
    IntField{"smart sizing", [](const P& p) { return b(p.smartSizing); },
             [](P& p, std::int64_t v) { p.smartSizing = v != 0; }, [](const P&) -> std::int64_t { return 0; },
             false},
    IntField{"dynamic resolution", [](const P& p) { return b(p.dynamicResolution); },
             [](P& p, std::int64_t v) { p.dynamicResolution = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, false},
    IntField{"displayconnectionbar", [](const P& p) { return b(p.displayConnectionBar); },
             [](P& p, std::int64_t v) { p.displayConnectionBar = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"pinconnectionbar", [](const P& p) { return b(p.pinConnectionBar); },
             [](P& p, std::int64_t v) { p.pinConnectionBar = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, false},
    IntField{"audiomode", [](const P& p) -> std::int64_t { return static_cast<int>(p.audioMode); },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 2)
                     p.audioMode = static_cast<AudioMode>(v);
             },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"audiocapturemode", [](const P& p) { return b(p.audioCapture); },
             [](P& p, std::int64_t v) { p.audioCapture = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"keyboardhook", [](const P& p) -> std::int64_t { return static_cast<int>(p.keyboardHook); },
             [](P& p, std::int64_t v) {
                 // 3 = RemoteApp em foco: equivale a "no computador remoto".
                 if (v >= 0 && v <= 2)
                     p.keyboardHook = static_cast<KeyboardHook>(v);
                 else if (v == 3)
                     p.keyboardHook = KeyboardHook::Remote;
             },
             [](const P&) -> std::int64_t { return 2; }, true},
    IntField{"redirectclipboard", [](const P& p) { return b(p.redirectClipboard); },
             [](P& p, std::int64_t v) { p.redirectClipboard = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"redirectprinters", [](const P& p) { return b(p.redirectPrinters); },
             [](P& p, std::int64_t v) { p.redirectPrinters = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"redirectcomports", [](const P& p) { return b(p.redirectComPorts); },
             [](P& p, std::int64_t v) { p.redirectComPorts = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"redirectsmartcards", [](const P& p) { return b(p.redirectSmartcards); },
             [](P& p, std::int64_t v) { p.redirectSmartcards = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"redirectwebauthn", [](const P& p) { return b(p.redirectWebAuthn); },
             [](P& p, std::int64_t v) { p.redirectWebAuthn = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, false},
    IntField{"connection type", [](const P& p) -> std::int64_t { return p.connectionType; },
             [](P& p, std::int64_t v) {
                 if (v >= 1 && v <= 7)
                     p.connectionType = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 7; }, true},
    IntField{"disable wallpaper", [](const P& p) { return b(p.disableWallpaper); },
             [](P& p, std::int64_t v) { p.disableWallpaper = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).disableWallpaper); }, true},
    IntField{"allow font smoothing", [](const P& p) { return b(p.allowFontSmoothing); },
             [](P& p, std::int64_t v) { p.allowFontSmoothing = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).allowFontSmoothing); }, true},
    IntField{"allow desktop composition", [](const P& p) { return b(p.allowDesktopComposition); },
             [](P& p, std::int64_t v) { p.allowDesktopComposition = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).allowDesktopComposition); }, true},
    IntField{"disable full window drag", [](const P& p) { return b(p.disableFullWindowDrag); },
             [](P& p, std::int64_t v) { p.disableFullWindowDrag = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).disableFullWindowDrag); }, true},
    IntField{"disable menu anims", [](const P& p) { return b(p.disableMenuAnims); },
             [](P& p, std::int64_t v) { p.disableMenuAnims = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).disableMenuAnims); }, true},
    IntField{"disable themes", [](const P& p) { return b(p.disableThemes); },
             [](P& p, std::int64_t v) { p.disableThemes = v != 0; },
             [](const P& p) { return b(experiencePreset(p.connectionType).disableThemes); }, true},
    IntField{"bitmapcachepersistenable", [](const P& p) { return b(p.bitmapCache); },
             [](P& p, std::int64_t v) { p.bitmapCache = v != 0; }, [](const P&) -> std::int64_t { return 1; },
             true},
    IntField{"compression", [](const P& p) { return b(p.compression); },
             [](P& p, std::int64_t v) { p.compression = v != 0; }, [](const P&) -> std::int64_t { return 1; },
             true},
    IntField{"networkautodetect", [](const P& p) { return b(p.autoDetectNetwork); },
             [](P& p, std::int64_t v) { p.autoDetectNetwork = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"bandwidthautodetect", [](const P& p) { return b(p.autoDetectBandwidth); },
             [](P& p, std::int64_t v) { p.autoDetectBandwidth = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"autoreconnection enabled", [](const P& p) { return b(p.autoReconnect); },
             [](P& p, std::int64_t v) { p.autoReconnect = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"autoreconnect max retries",
             [](const P& p) -> std::int64_t { return p.autoReconnectMaxRetries; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 1000)
                     p.autoReconnectMaxRetries = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 20; }, false},
    IntField{"enablecredsspsupport", [](const P& p) { return b(p.enableNla); },
             [](P& p, std::int64_t v) { p.enableNla = v != 0; }, [](const P&) -> std::int64_t { return 1; },
             true},
    IntField{"authentication level", [](const P& p) -> std::int64_t { return p.authenticationLevel; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 3)
                     p.authenticationLevel = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 2; }, true},
    IntField{"prompt for credentials", [](const P& p) { return b(p.promptForCredentials); },
             [](P& p, std::int64_t v) { p.promptForCredentials = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"negotiate security layer", [](const P& p) { return b(p.negotiateSecurityLayer); },
             [](P& p, std::int64_t v) { p.negotiateSecurityLayer = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, true},
    IntField{"administrative session", [](const P& p) { return b(p.administrativeSession); },
             [](P& p, std::int64_t v) { p.administrativeSession = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, false},
    IntField{"gatewayusagemethod", [](const P& p) -> std::int64_t { return p.gatewayUsageMethod; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 4)
                     p.gatewayUsageMethod = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 4; }, true},
    IntField{"gatewaycredentialssource",
             [](const P& p) -> std::int64_t { return p.gatewayCredentialsSource; },
             [](P& p, std::int64_t v) {
                 if (v >= 0 && v <= 5)
                     p.gatewayCredentialsSource = static_cast<std::uint32_t>(v);
             },
             [](const P&) -> std::int64_t { return 4; }, true},
    IntField{"gatewayprofileusagemethod", [](const P& p) { return b(p.gatewayProfileUsageMethod); },
             [](P& p, std::int64_t v) { p.gatewayProfileUsageMethod = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"promptcredentialonce", [](const P& p) { return b(p.promptCredentialOnce); },
             [](P& p, std::int64_t v) { p.promptCredentialOnce = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    IntField{"remoteapplicationmode", [](const P& p) { return b(p.remoteApplicationMode); },
             [](P& p, std::int64_t v) { p.remoteApplicationMode = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, true},
    // Extensões Zenor.
    IntField{"zenor transfer drive", [](const P& p) { return b(p.fileDropEnabled); },
             [](P& p, std::int64_t v) { p.fileDropEnabled = v != 0; },
             [](const P&) -> std::int64_t { return 1; }, false},
    IntField{"zenor allow rdp security", [](const P& p) { return b(p.allowLegacyRdpSecurity); },
             [](P& p, std::int64_t v) { p.allowLegacyRdpSecurity = v != 0; },
             [](const P&) -> std::int64_t { return 0; }, false},
};

const std::array kStringFields = {
    StringField{"username", [](const P& p) { return p.username; },
                [](P& p, const std::string& v) { p.username = v; }},
    StringField{"domain", [](const P& p) { return p.domain; },
                [](P& p, const std::string& v) { p.domain = v; }},
    StringField{"winposstr", [](const P& p) { return p.winPosStr; },
                [](P& p, const std::string& v) { p.winPosStr = v; }},
    StringField{"camerastoredirect", [](const P& p) { return p.cameraStoreDirect; },
                [](P& p, const std::string& v) { p.cameraStoreDirect = v; }},
    StringField{"devicestoredirect", [](const P& p) { return p.deviceStoreDirect; },
                [](P& p, const std::string& v) { p.deviceStoreDirect = v; }},
    StringField{"usbdevicestoredirect", [](const P& p) { return p.usbDeviceStoreDirect; },
                [](P& p, const std::string& v) { p.usbDeviceStoreDirect = v; }},
    StringField{"gatewayhostname", [](const P& p) { return p.gatewayHost; },
                [](P& p, const std::string& v) { p.gatewayHost = v; }},
    StringField{"loadbalanceinfo", [](const P& p) { return p.loadBalanceInfo; },
                [](P& p, const std::string& v) { p.loadBalanceInfo = v; }},
    StringField{"alternate shell", [](const P& p) { return p.alternateShell; },
                [](P& p, const std::string& v) { p.alternateShell = v; }},
    StringField{"shell working directory", [](const P& p) { return p.shellWorkingDirectory; },
                [](P& p, const std::string& v) { p.shellWorkingDirectory = v; }},
    StringField{"remoteapplicationprogram", [](const P& p) { return p.remoteApplicationProgram; },
                [](P& p, const std::string& v) { p.remoteApplicationProgram = v; }},
    StringField{"remoteapplicationname", [](const P& p) { return p.remoteApplicationName; },
                [](P& p, const std::string& v) { p.remoteApplicationName = v; }},
    StringField{"remoteapplicationcmdline", [](const P& p) { return p.remoteApplicationCmdline; },
                [](P& p, const std::string& v) { p.remoteApplicationCmdline = v; }},
    StringField{"remoteapplicationfile", [](const P& p) { return p.remoteApplicationFile; },
                [](P& p, const std::string& v) { p.remoteApplicationFile = v; }},
    StringField{"zenor name", [](const P& p) { return p.name; },
                [](P& p, const std::string& v) { p.name = v; }},
    StringField{"zenor group", [](const P& p) { return p.group; },
                [](P& p, const std::string& v) { p.group = v; }},
    // Conexão SSH salva por onde o RDP passa (PRD SSH, SSH-09).
    StringField{"zenor ssh server", [](const P& p) { return p.sshServer; },
                [](P& p, const std::string& v) { p.sshServer = v; }},
};

// Chaves com tratamento próprio (não cabem nas tabelas acima).
constexpr std::array kSpecialKeys = {
    "full address",
    "server port",
    "selectedmonitors",
    "drivestoredirect",
};

// Chaves de versões anteriores do Zenor: reconhecidas (não aparecem como
// desconhecidas) e retiradas do arquivo na regravação.
//  - "zenor capture mode" (0.1) virou "keyboardhook";
//  - "zenor reviewed" (até a 0.2.1) dispensava o aviso de confiança de
//    dentro do próprio arquivo, que pode vir de qualquer lugar. Não é mais
//    lida: quem diz que um arquivo já foi revisado é o RdpTrustStore, fora
//    do arquivo.
constexpr std::array kObsoleteKeys = {"zenor capture mode", "zenor reviewed"};

// Senhas cifradas pelo Windows (DPAPI): ignoradas de propósito.
bool isWindowsPasswordBlob(std::string_view key) {
    return text::equalsIgnoreAsciiCase(key, "password 51");
}

bool parsePort(std::string_view text, std::uint16_t& port) {
    int v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || ptr != text.data() + text.size() || v <= 0 || v > 65535)
        return false;
    port = static_cast<std::uint16_t>(v);
    return true;
}

std::vector<std::string> splitList(std::string_view text, char separator) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t end = text.find(separator, pos);
        if (end == std::string_view::npos)
            end = text.size();
        if (end > pos)
            out.emplace_back(text.substr(pos, end - pos));
        pos = end + 1;
    }
    return out;
}

std::vector<std::uint32_t> parseMonitorList(std::string_view csv) {
    std::vector<std::uint32_t> out;
    for (const auto& token : splitList(csv, ',')) {
        std::uint32_t v = 0;
        const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), v);
        if (ec == std::errc() && ptr == token.data() + token.size())
            out.push_back(v);
    }
    return out;
}

std::string joinMonitors(const std::vector<std::uint32_t>& ids) {
    std::string csv;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i > 0)
            csv += ',';
        csv += std::to_string(ids[i]);
    }
    return csv;
}

std::vector<std::string> parseDrives(std::string_view value) {
    return splitList(value, ';');
}

std::string joinDrives(const std::vector<std::string>& drives) {
    std::string joined;
    for (std::size_t i = 0; i < drives.size(); ++i) {
        if (i > 0)
            joined += ';';
        joined += drives[i];
    }
    return joined;
}

bool isWindowsDriveLetter(std::string_view entry) {
    return entry.size() >= 2 && entry[1] == ':' &&
           ((entry[0] >= 'A' && entry[0] <= 'Z') || (entry[0] >= 'a' && entry[0] <= 'z'));
}

// Endereço efetivo (host, porta) de um documento, como o MSTSC o interpreta:
// a porta em "full address" prevalece; senão vale "server port".
std::optional<HostAddress> effectiveAddress(const RdpFileDocument& doc) {
    const auto text = doc.getString("full address");
    if (!text)
        return std::nullopt;
    auto parsed = RdpFileMapper::parseAddress(*text);
    if (!parsed)
        return std::nullopt;
    if (!parsed->hasPort) {
        if (const auto serverPort = doc.getInt("server port");
            serverPort && *serverPort > 0 && *serverPort <= 65535)
            parsed->port = static_cast<std::uint16_t>(*serverPort);
    }
    return parsed;
}

} // namespace

std::optional<HostAddress> RdpFileMapper::parseAddress(std::string_view address) {
    while (!address.empty() && (address.front() == ' ' || address.front() == '\t'))
        address.remove_prefix(1);
    while (!address.empty() && (address.back() == ' ' || address.back() == '\t'))
        address.remove_suffix(1);
    if (address.empty())
        return std::nullopt;

    HostAddress out;
    if (address.front() == '[') {
        const auto close = address.find(']');
        if (close == std::string_view::npos || close == 1)
            return std::nullopt;
        out.host = std::string(address.substr(1, close - 1));
        const auto rest = address.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':' || !parsePort(rest.substr(1), out.port))
                return std::nullopt;
            out.hasPort = true;
        }
        return out;
    }
    const auto firstColon = address.find(':');
    const auto lastColon = address.rfind(':');
    if (firstColon == std::string_view::npos) {
        out.host = std::string(address);
        return out;
    }
    if (firstColon != lastColon) {
        // Mais de um ':' sem colchetes: IPv6 literal sem porta.
        out.host = std::string(address);
        return out;
    }
    out.host = std::string(address.substr(0, firstColon));
    if (out.host.empty() || !parsePort(address.substr(firstColon + 1), out.port))
        return std::nullopt;
    out.hasPort = true;
    return out;
}

std::string RdpFileMapper::formatAddress(const std::string& host, std::uint16_t port) {
    const bool ipv6Literal = host.find(':') != std::string::npos;
    const std::string base = ipv6Literal ? "[" + host + "]" : host;
    return port == 3389 ? base : base + ":" + std::to_string(port);
}

bool RdpFileMapper::isRecognizedKey(const std::string& key) {
    for (const auto& f : kIntFields)
        if (text::equalsIgnoreAsciiCase(key, f.key))
            return true;
    for (const auto& f : kStringFields)
        if (text::equalsIgnoreAsciiCase(key, f.key))
            return true;
    for (const auto* special : kSpecialKeys)
        if (text::equalsIgnoreAsciiCase(key, special))
            return true;
    for (const auto* obsolete : kObsoleteKeys)
        if (text::equalsIgnoreAsciiCase(key, obsolete))
            return true;
    return false;
}

RdpImportResult RdpFileMapper::toProfile(const RdpFileDocument& doc) {
    RdpImportResult result;
    result.warnings = doc.warnings();
    ConnectionProfile& p = result.profile;

    if (const auto address = doc.getString("full address")) {
        if (const auto parsed = effectiveAddress(doc)) {
            p.host = parsed->host;
            p.port = parsed->port;
        } else {
            result.warnings.push_back("'full address' inválido: " + *address);
        }
    }

    // A velocidade da conexão vem primeiro: ela define o padrão das opções
    // de experiência ausentes do arquivo.
    if (const auto v = doc.getInt("connection type"); v && *v >= 1 && *v <= 7) {
        p.connectionType = static_cast<std::uint32_t>(*v);
        p.setExperience(experiencePreset(p.connectionType));
    }

    for (const auto& f : kIntFields)
        if (const auto v = doc.getInt(f.key))
            f.set(p, *v);
    for (const auto& f : kStringFields)
        if (const auto v = doc.getString(f.key))
            f.set(p, *v);

    // "desktop size id" vale só quando largura/altura não foram informadas.
    if (p.desktopSizeId >= 0 && !doc.contains("desktopwidth") && !doc.contains("desktopheight")) {
        p.desktopWidth = static_cast<std::uint32_t>(sizeFromId(p, 0));
        p.desktopHeight = static_cast<std::uint32_t>(sizeFromId(p, 1));
    }

    if (const auto v = doc.getString("selectedmonitors"))
        p.selectedMonitors = parseMonitorList(*v);

    if (const auto v = doc.getString("drivestoredirect")) {
        p.redirectedDrives = parseDrives(*v);
        bool letters = false;
        for (const auto& entry : p.redirectedDrives)
            letters = letters || isWindowsDriveLetter(entry);
        if (letters)
            result.warnings.emplace_back(
                "letras de unidade do Windows em 'drivestoredirect' não existem no Linux e serão "
                "ignoradas");
    }

    // Migração: "zenor capture mode" (versões 0.1) virou "keyboardhook".
    if (!doc.contains("keyboardhook")) {
        if (const auto v = doc.getInt("zenor capture mode")) {
            switch (*v) {
            case 0:
                p.keyboardHook = KeyboardHook::Remote;
                break;
            case 1:
                p.keyboardHook = KeyboardHook::FullscreenOnly;
                break;
            case 2:
                p.keyboardHook = KeyboardHook::Local;
                break;
            default:
                break;
            }
        }
    }

    if (!p.deviceStoreDirect.empty())
        result.warnings.emplace_back(
            "'devicestoredirect' (câmeras e celulares MTP/PTP) não é suportado no Linux; mantido no "
            "arquivo");

    for (const auto& entry : doc.entries()) {
        if (isWindowsPasswordBlob(entry.key)) {
            result.warnings.emplace_back(
                "senha cifrada pelo Windows ('password 51') ignorada; use o cofre do sistema");
            continue;
        }
        if (!isRecognizedKey(entry.key))
            result.unrecognizedKeys.push_back(entry.key);
    }
    return result;
}

RdpFileDocument RdpFileMapper::fromProfile(const ConnectionProfile& p, RdpFileDocument doc) {
    const bool fresh = doc.empty();

    // Endereço: mantém a linha original se ela já descreve o mesmo destino
    // (por exemplo "host" com "server port"), senão regrava.
    {
        const auto current = effectiveAddress(doc);
        const bool same = current && current->host == p.host && current->port == p.port;
        if (!same) {
            doc.setString("full address", formatAddress(p.host, p.port));
            if (doc.contains("server port"))
                doc.setInt("server port", p.port);
        }
    }

    for (const auto& f : kIntFields) {
        const std::int64_t value = f.get(p);
        if (doc.contains(f.key)) {
            if (doc.getInt(f.key) != value)
                doc.setInt(f.key, value);
            continue;
        }
        const bool differsFromAbsent = value != f.absent(p);
        if ((fresh && f.alwaysWrite) || differsFromAbsent) {
            if (value != kNoValue)
                doc.setInt(f.key, value);
        }
    }

    for (const auto& f : kStringFields) {
        const std::string value = f.get(p);
        const auto current = doc.getString(f.key);
        if (current) {
            if (value.empty() && !current->empty())
                doc.remove(f.key); // campo apagado na interface sai do arquivo
            else if (*current != value)
                doc.setString(f.key, value);
        } else if (!value.empty()) {
            doc.setString(f.key, value);
        }
    }

    // Listas: comparação semântica, para não reescrever a linha à toa.
    if (const auto current = doc.getString("selectedmonitors")) {
        if (p.selectedMonitors.empty())
            doc.remove("selectedmonitors");
        else if (parseMonitorList(*current) != p.selectedMonitors)
            doc.setString("selectedmonitors", joinMonitors(p.selectedMonitors));
    } else if (!p.selectedMonitors.empty()) {
        doc.setString("selectedmonitors", joinMonitors(p.selectedMonitors));
    }

    if (const auto current = doc.getString("drivestoredirect")) {
        if (parseDrives(*current) != p.redirectedDrives)
            doc.setString("drivestoredirect", joinDrives(p.redirectedDrives));
    } else if (!p.redirectedDrives.empty() || fresh) {
        doc.setString("drivestoredirect", joinDrives(p.redirectedDrives));
    }

    // As chaves antigas deixam de ser gravadas.
    for (const auto* obsolete : kObsoleteKeys)
        doc.remove(obsolete);
    return doc;
}

} // namespace zenor::core
