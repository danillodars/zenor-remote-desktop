#include "rdp/SettingsMapper.h"

#include "core/BitmapCacheFile.h"

#include <freerdp/addin.h>
#include <freerdp/channels/channels.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/cmdline.h>
#include <freerdp/freerdp.h>
#include <freerdp/settings.h>

#include <algorithm>
#include <string>
#include <vector>

namespace zenor::rdp {

namespace {

// Opções que só existem em versões mais novas do FreeRDP: procuradas pelo
// nome em tempo de execução (ausentes = ignoradas).
void setOptionalBool(rdpSettings* s, const char* name, bool value) {
    const std::string full = std::string("FreeRDP_") + name; // o nome inclui o prefixo
    const SSIZE_T key = freerdp_settings_get_key_for_name(full.c_str());
    if (key >= 0)
        freerdp_settings_set_bool(s, static_cast<FreeRDP_Settings_Keys_Bool>(key), value ? TRUE : FALSE);
}

} // namespace

bool channelAddinAvailable(const char* name, bool dynamicChannel) {
    const DWORD type = dynamicChannel ? FREERDP_ADDIN_CHANNEL_DYNAMIC : FREERDP_ADDIN_CHANNEL_DEVICE;
    return freerdp_load_channel_addin_entry(name, nullptr, nullptr, type) != nullptr;
}

bool applySessionSettings(rdp_settings* settings, const core::ConnectionProfile& profile,
                          const SessionEnvironment& env, const SessionCredentials& credentials,
                          const core::LibraryVersion& freerdp, bool h264Supported, AppliedSettings* applied) {
    if (settings == nullptr)
        return false;
    if (applied != nullptr)
        *applied = {};
    rdpSettings* s = settings;
    const auto& p = profile;
    const auto setBool = [s](FreeRDP_Settings_Keys_Bool key, bool value) {
        return freerdp_settings_set_bool(s, key, value ? TRUE : FALSE);
    };

    if (!freerdp_settings_set_string(s, FreeRDP_ServerHostname, p.host.c_str()))
        return false;
    freerdp_settings_set_uint32(s, FreeRDP_ServerPort, p.port);

    if (env.socksPort != 0) {
        freerdp_settings_set_uint32(s, FreeRDP_ProxyType, PROXY_TYPE_SOCKS);
        freerdp_settings_set_string(s, FreeRDP_ProxyHostname, "127.0.0.1");
        freerdp_settings_set_uint16(s, FreeRDP_ProxyPort, env.socksPort);
        freerdp_settings_set_string(s, FreeRDP_ProxyUsername, env.socksUser.c_str());
        freerdp_settings_set_string(s, FreeRDP_ProxyPassword, env.socksPassword.c_str());
    }

    if (!credentials.username.empty())
        freerdp_settings_set_string(s, FreeRDP_Username, credentials.username.c_str());
    if (!credentials.domain.empty())
        freerdp_settings_set_string(s, FreeRDP_Domain, credentials.domain.c_str());
    if (!credentials.password.empty())
        freerdp_settings_set_string(s, FreeRDP_Password, credentials.password.c_str());

    // --- Tela -------------------------------------------------------
    if (p.desktopWidth > 0 && p.desktopHeight > 0) {
        freerdp_settings_set_uint32(s, FreeRDP_DesktopWidth, p.desktopWidth);
        freerdp_settings_set_uint32(s, FreeRDP_DesktopHeight, p.desktopHeight);
    }
    freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, p.colorDepth);
    freerdp_settings_set_uint32(s, FreeRDP_DesktopScaleFactor, env.desktopScale);
    freerdp_settings_set_uint32(s, FreeRDP_DeviceScaleFactor, env.deviceScale);

    if (env.monitors.size() > 1) {
        // Multimonitor: o principal em (0,0); os demais relativos a ele
        // (podem ser negativos). O quadro cobre o retângulo envolvente.
        const auto primary = std::find_if(env.monitors.begin(), env.monitors.end(),
                                          [](const SessionMonitor& m) { return m.primary; });
        const auto& origin =
            primary != env.monitors.end() ? primary->geometry : env.monitors.front().geometry;
        std::int32_t maxX = 0;
        std::int32_t maxY = 0;
        std::vector<rdpMonitor> defs(env.monitors.size());
        for (std::size_t i = 0; i < env.monitors.size(); ++i) {
            const auto& m = env.monitors[i];
            rdpMonitor& def = defs[i];
            def = {};
            def.x = m.geometry.x - origin.x;
            def.y = m.geometry.y - origin.y;
            def.width = m.geometry.width;
            def.height = m.geometry.height;
            def.is_primary = (primary != env.monitors.end() ? (&m == &*primary) : i == 0) ? 1 : 0;
            def.orig_screen = static_cast<UINT32>(i);
            def.attributes.desktopScaleFactor = m.desktopScale;
            def.attributes.deviceScaleFactor = m.deviceScale;
            def.attributes.orientation = ORIENTATION_LANDSCAPE;
            maxX = std::max(maxX, m.geometry.x + m.geometry.width);
            maxY = std::max(maxY, m.geometry.y + m.geometry.height);
        }
        setBool(FreeRDP_UseMultimon, true);
        freerdp_settings_set_uint32(s, FreeRDP_MonitorCount, static_cast<UINT32>(defs.size()));
        freerdp_settings_set_pointer_len(s, FreeRDP_MonitorDefArray, defs.data(), defs.size());
        freerdp_settings_set_uint32(s, FreeRDP_DesktopWidth, static_cast<UINT32>(maxX));
        freerdp_settings_set_uint32(s, FreeRDP_DesktopHeight, static_cast<UINT32>(maxY));
    } else {
        setBool(FreeRDP_UseMultimon, false);
    }

    // --- Segurança (PRD SEG-07, SEG-09) -------------------------------
    // NLA inclui a variante estendida (HYBRID_EX): desligar a NLA
    // ("enablecredsspsupport:i:0") precisa desligar as duas.
    setBool(FreeRDP_NlaSecurity, p.enableNla);
    setBool(FreeRDP_ExtSecurity, p.enableNla);
    setBool(FreeRDP_TlsSecurity, true);
    // O callback recebe o certificado inteiro (PEM): fingerprint SHA-256,
    // validade e nomes para o diálogo "Exibir certificado".
    setOptionalBool(s, "CertificateCallbackPreferPEM", true);
    if (!env.freerdpConfigPath.empty())
        freerdp_settings_set_string(s, FreeRDP_ConfigPath, env.freerdpConfigPath.c_str());
    // Segurança RDP antiga (sem TLS) só quando o usuário a permitiu.
    setBool(FreeRDP_RdpSecurity, p.allowLegacyRdpSecurity);
    // O FreeRDP aceita qualquer certificado em silêncio com o nível 0.
    // Aqui ele sempre pergunta; a política do nível fica no callback,
    // onde a troca de certificado já confiado sempre alerta.
    freerdp_settings_set_uint32(s, FreeRDP_AuthenticationLevel, 2);
    setBool(FreeRDP_ConsoleSession, p.administrativeSession || p.restrictedAdmin);
    setBool(FreeRDP_RestrictedAdminModeRequired, p.restrictedAdmin);
    setOptionalBool(s, "RemoteCredentialGuard", p.remoteCredentialGuard);

    // --- Recursos locais ---------------------------------------------
    setBool(FreeRDP_RedirectClipboard, p.redirectClipboard);
    setBool(FreeRDP_AudioPlayback, p.audioMode == core::AudioMode::PlayLocal);
    setBool(FreeRDP_RemoteConsoleAudio, p.audioMode == core::AudioMode::PlayRemote);
    setBool(FreeRDP_AudioCapture, p.audioCapture);
    if (p.audioCapture) {
        const char* audinParams[] = {"audin"};
        freerdp_client_add_dynamic_channel(s, 1, audinParams);
    }
    setBool(FreeRDP_RedirectPrinters, p.redirectPrinters);
    if (p.redirectPrinters) {
        const char* printerParams[] = {"printer"}; // todas as impressoras do CUPS
        freerdp_client_add_device_channel(s, 1, printerParams);
    }
    setBool(FreeRDP_RedirectSmartCards, p.redirectSmartcards);
    if (p.redirectSmartcards) {
        const char* smartcardParams[] = {"smartcard"}; // leitores PC/SC
        freerdp_client_add_device_channel(s, 1, smartcardParams);
    }
    if (p.redirectComPorts && channelAddinAvailable("serial", false)) {
        setBool(FreeRDP_RedirectSerialPorts, true);
        for (const auto& [port, path] : env.serialPorts) {
            const char* serialParams[] = {"serial", port.c_str(), path.c_str()};
            freerdp_client_add_device_channel(s, 3, serialParams);
        }
    }
    // Unidades já validadas pela aplicação (raiz recusada, sensíveis
    // confirmadas — PRD SEG-08).
    for (const auto& drive : env.drives) {
        const char* params[] = {"drive", drive.name.c_str(), drive.path.c_str()};
        freerdp_client_add_device_channel(s, 3, params);
    }
    if (env.driveHotplug) {
        const char* params[] = {"drive", "hotplug", "DynamicDrives"};
        freerdp_client_add_device_channel(s, 3, params);
    }
    // Canal de dispositivos sempre disponível com o arrastar-e-soltar: a
    // pasta de transferência só é anunciada depois do consentimento.
    if (p.fileDropEnabled)
        setBool(FreeRDP_DeviceRedirection, true);
    if (p.redirectWebAuthn && channelAddinAvailable("rdpewa", true)) {
        setOptionalBool(s, "RedirectWebAuthN", true);
        const char* params[] = {"rdpewa"};
        freerdp_client_add_dynamic_channel(s, 1, params);
    }
    if (!p.cameraStoreDirect.empty() && channelAddinAvailable("rdpecam", true)) {
        const char* params[] = {"rdpecam"};
        freerdp_client_add_dynamic_channel(s, 1, params);
    }
    if (!p.usbDeviceStoreDirect.empty() && channelAddinAvailable("urbdrc", true)) {
        const char* params[] = {"urbdrc", "auto"};
        freerdp_client_add_dynamic_channel(s, 2, params);
    }

    // --- Experiência --------------------------------------------------
    if (p.connectionType == static_cast<std::uint32_t>(core::ConnectionType::AutoDetect)) {
        freerdp_set_connection_type(s, CONNECTION_TYPE_AUTODETECT);
    } else {
        freerdp_settings_set_uint32(s, FreeRDP_ConnectionType, p.connectionType);
        setBool(FreeRDP_DisableWallpaper, p.disableWallpaper);
        setBool(FreeRDP_AllowFontSmoothing, p.allowFontSmoothing);
        setBool(FreeRDP_AllowDesktopComposition, p.allowDesktopComposition);
        setBool(FreeRDP_DisableFullWindowDrag, p.disableFullWindowDrag);
        setBool(FreeRDP_DisableMenuAnims, p.disableMenuAnims);
        setBool(FreeRDP_DisableThemes, p.disableThemes);
    }
    setBool(FreeRDP_NetworkAutoDetect, p.autoDetectNetwork || p.autoDetectBandwidth);
    setBool(FreeRDP_CompressionEnabled, p.compression);
    // O canal gráfico do FreeRDP falha (e o Windows derruba a conexão)
    // se o arquivo não existe ou não é um cache v3 íntegro: preparar
    // antes de cada conexão; sem arquivo utilizável, sem cache. Com um
    // FreeRDP cuja lista de chaves o Windows recusa, também sem cache
    // (core/FreeRdpCompat.h), pela versão da biblioteca carregada.
    core::CompatWorkaround cacheWorkaround;
    const bool cacheBlocked = env.applyCompatWorkarounds &&
                              core::featureDisabledByWorkaround(core::CompatFeature::PersistentBitmapCache,
                                                                freerdp, &cacheWorkaround);
    const bool cacheWanted = p.bitmapCache && !p.publicMode && !env.bitmapCacheFile.empty();
    if (cacheWanted && cacheBlocked && applied != nullptr)
        applied->workarounds.push_back(cacheWorkaround.id);
    const bool persistCache =
        cacheWanted && !cacheBlocked && core::preparePersistentBitmapCache(env.bitmapCacheFile);
    setBool(FreeRDP_BitmapCachePersistEnabled, persistCache);
    if (persistCache)
        freerdp_settings_set_string(s, FreeRDP_BitmapCachePersistFile, env.bitmapCacheFile.c_str());
    if (applied != nullptr)
        applied->persistentBitmapCache = persistCache;

    // Pipeline gráfico moderno (PRD TEL-12): exige 32 bits por pixel.
    const bool gfx = p.colorDepth == 32;
    setBool(FreeRDP_SupportGraphicsPipeline, gfx);
    setBool(FreeRDP_GfxProgressive, gfx);
    setBool(FreeRDP_RemoteFxCodec, gfx);
    const bool h264 = gfx && h264Supported;
    setBool(FreeRDP_GfxH264, h264);
    setBool(FreeRDP_GfxAVC444, h264);
    setBool(FreeRDP_GfxAVC444v2, h264);

    setBool(FreeRDP_SupportDisplayControl, true);
    setBool(FreeRDP_DynamicResolutionUpdate, p.dynamicResolution);
    setBool(FreeRDP_AutoReconnectionEnabled, p.autoReconnect);
    freerdp_settings_set_uint32(s, FreeRDP_AutoReconnectMaxRetries, p.autoReconnectMaxRetries);
    setBool(FreeRDP_HasHorizontalWheel, true);
    setBool(FreeRDP_HasExtendedMouseEvent, true);
    setBool(FreeRDP_UnicodeInput, true);

    // --- Gateway (PRD RDP-05, ENT-01) --------------------------------
    if (p.gatewayInUse()) {
        freerdp_settings_set_string(s, FreeRDP_GatewayHostname, p.gatewayHost.c_str());
        freerdp_set_gateway_usage_method(s, p.gatewayUsageMethod); // 2 = ignorar endereços locais
        setBool(FreeRDP_GatewayHttpTransport, true);
        setBool(FreeRDP_GatewayRpcTransport, true);
        setBool(FreeRDP_GatewayUseSameCredentials, p.promptCredentialOnce);
    } else {
        freerdp_set_gateway_usage_method(s, 0);
    }

    // Cookie de balanceamento de farms RDS (bytes do .rdp, sem UTF-16).
    if (!p.loadBalanceInfo.empty())
        freerdp_settings_set_pointer_len(s, FreeRDP_LoadBalanceInfo, p.loadBalanceInfo.data(),
                                         p.loadBalanceInfo.size());

    // RemoteApp sem RAIL: o programa publicado roda dentro da janela da
    // sessão via alternate shell (aliases "||app" exigem RAIL e são
    // barrados antes, na aplicação — PRD ENT-05).
    if (p.remoteApplicationMode && !p.remoteApplicationProgram.empty()) {
        std::string shell = p.remoteApplicationProgram;
        if (!p.remoteApplicationCmdline.empty())
            shell += " " + p.remoteApplicationCmdline;
        freerdp_settings_set_string(s, FreeRDP_AlternateShell, shell.c_str());
    } else if (!p.alternateShell.empty()) {
        freerdp_settings_set_string(s, FreeRDP_AlternateShell, p.alternateShell.c_str());
    }
    if (!p.shellWorkingDirectory.empty())
        freerdp_settings_set_string(s, FreeRDP_ShellWorkingDirectory, p.shellWorkingDirectory.c_str());

    if (env.keyboardLayout != 0)
        freerdp_settings_set_uint32(s, FreeRDP_KeyboardLayout, env.keyboardLayout);
    return true;
}

} // namespace zenor::rdp
