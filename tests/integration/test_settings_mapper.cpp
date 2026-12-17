// Perfil + ambiente -> configurações do FreeRDP, sem servidor (PRD de
// robustez, ENG-04): cada grupo de opções do perfil e cada regra da tabela
// de contornos (CMP-01) tem um caso.
#include "ztest.h"

#include "core/FreeRdpCompat.h"
#include "rdp/SettingsMapper.h"

#include <freerdp/freerdp.h>
#include <freerdp/settings.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include <unistd.h>

using namespace zenor;
namespace fs = std::filesystem;

namespace {

const core::LibraryVersion kBefore{3, 32, 2}; // lista de chaves ainda correta
const core::LibraryVersion kBroken{3, 33, 1}; // lista de chaves recusada pelo Windows

fs::path scratch() {
    static const fs::path dir = fs::temp_directory_path() / ("zenor-mapper-" + std::to_string(::getpid()));
    fs::create_directories(dir);
    return dir;
}

// Um rdpSettings novo de cliente, liberado no fim do escopo.
struct Settings {
    rdpSettings* s = freerdp_settings_new(0);
    Settings() = default;
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;
    ~Settings() { freerdp_settings_free(s); }
    [[nodiscard]] bool b(FreeRDP_Settings_Keys_Bool key) const {
        return freerdp_settings_get_bool(s, key) != 0;
    }
    [[nodiscard]] UINT32 u(FreeRDP_Settings_Keys_UInt32 key) const {
        return freerdp_settings_get_uint32(s, key);
    }
    [[nodiscard]] std::string str(FreeRDP_Settings_Keys_String key) const {
        const char* v = freerdp_settings_get_string(s, key);
        return v != nullptr ? v : "";
    }
};

core::ConnectionProfile baseProfile() {
    core::ConnectionProfile p;
    p.host = "servidor01";
    p.port = 3390;
    p.desktopWidth = 1280;
    p.desktopHeight = 720;
    return p;
}

bool apply(Settings& settings, const core::ConnectionProfile& p, const rdp::SessionEnvironment& env = {},
           const core::LibraryVersion& version = kBefore, bool h264 = false,
           rdp::AppliedSettings* applied = nullptr) {
    const rdp::SessionCredentials credentials{"maria", "CORP", "segredo"};
    return rdp::applySessionSettings(settings.s, p, env, credentials, version, h264, applied);
}

} // namespace

ZTEST(sem_settings_falha) {
    ZCHECK(!rdp::applySessionSettings(nullptr, baseProfile(), {}, {}, kBefore, false));
}

ZTEST(destino_e_credenciais) {
    Settings st;
    ZCHECK(apply(st, baseProfile()));
    ZCHECK_EQ(st.str(FreeRDP_ServerHostname), "servidor01");
    ZCHECK_EQ(st.u(FreeRDP_ServerPort), 3390u);
    ZCHECK_EQ(st.str(FreeRDP_Username), "maria");
    ZCHECK_EQ(st.str(FreeRDP_Domain), "CORP");
    ZCHECK_EQ(st.str(FreeRDP_Password), "segredo");
}

ZTEST(tela_e_escala) {
    Settings st;
    auto p = baseProfile();
    p.colorDepth = 16;
    rdp::SessionEnvironment env;
    env.desktopScale = 150;
    env.deviceScale = 140;
    ZCHECK(apply(st, p, env));
    ZCHECK_EQ(st.u(FreeRDP_DesktopWidth), 1280u);
    ZCHECK_EQ(st.u(FreeRDP_DesktopHeight), 720u);
    ZCHECK_EQ(st.u(FreeRDP_ColorDepth), 16u);
    ZCHECK_EQ(st.u(FreeRDP_DesktopScaleFactor), 150u);
    ZCHECK_EQ(st.u(FreeRDP_DeviceScaleFactor), 140u);
    ZCHECK(!st.b(FreeRDP_UseMultimon));
    // Sem 32 bits, sem pipeline gráfico.
    ZCHECK(!st.b(FreeRDP_SupportGraphicsPipeline));
    ZCHECK(!st.b(FreeRDP_GfxH264));
}

ZTEST(varios_monitores) {
    Settings st;
    rdp::SessionEnvironment env;
    env.monitors = {
        {{-1920, 0, 1920, 1080}, false, 100, 100},
        {{0, 0, 2560, 1440}, true, 100, 100},
    };
    ZCHECK(apply(st, baseProfile(), env));
    ZCHECK(st.b(FreeRDP_UseMultimon));
    ZCHECK_EQ(st.u(FreeRDP_MonitorCount), 2u);
    const auto* defs =
        static_cast<const rdpMonitor*>(freerdp_settings_get_pointer(st.s, FreeRDP_MonitorDefArray));
    ZCHECK(defs != nullptr);
    if (defs != nullptr) {
        ZCHECK_EQ(defs[0].x, -1920); // relativo ao principal
        ZCHECK_EQ(defs[0].is_primary, 0u);
        ZCHECK_EQ(defs[1].x, 0);
        ZCHECK_EQ(defs[1].is_primary, 1u);
    }
    ZCHECK_EQ(st.u(FreeRDP_DesktopWidth), 2560u); // retângulo envolvente a partir de (0,0)
    ZCHECK_EQ(st.u(FreeRDP_DesktopHeight), 1440u);
}

ZTEST(seguranca) {
    {
        Settings st;
        ZCHECK(apply(st, baseProfile()));
        ZCHECK(st.b(FreeRDP_NlaSecurity));
        ZCHECK(st.b(FreeRDP_ExtSecurity));
        ZCHECK(st.b(FreeRDP_TlsSecurity));
        ZCHECK(!st.b(FreeRDP_RdpSecurity)); // segurança antiga só se permitida
        ZCHECK_EQ(st.u(FreeRDP_AuthenticationLevel), 2u);
        ZCHECK(!st.b(FreeRDP_ConsoleSession));
    }
    {
        Settings st;
        auto p = baseProfile();
        p.enableNla = false;
        p.allowLegacyRdpSecurity = true;
        p.restrictedAdmin = true;
        ZCHECK(apply(st, p));
        ZCHECK(!st.b(FreeRDP_NlaSecurity));
        ZCHECK(!st.b(FreeRDP_ExtSecurity));
        ZCHECK(st.b(FreeRDP_RdpSecurity));
        ZCHECK(st.b(FreeRDP_ConsoleSession));
        ZCHECK(st.b(FreeRDP_RestrictedAdminModeRequired));
    }
}

ZTEST(recursos_locais) {
    Settings st;
    auto p = baseProfile();
    p.redirectClipboard = true;
    p.audioMode = core::AudioMode::PlayRemote;
    p.audioCapture = true;
    rdp::SessionEnvironment env;
    env.drives = {{"Pessoal", scratch().string()}}; // o FreeRDP só aceita pasta que existe
    ZCHECK(apply(st, p, env));
    ZCHECK(st.b(FreeRDP_RedirectClipboard));
    ZCHECK(!st.b(FreeRDP_AudioPlayback));
    ZCHECK(st.b(FreeRDP_RemoteConsoleAudio));
    ZCHECK(st.b(FreeRDP_AudioCapture));
    ZCHECK(freerdp_dynamic_channel_collection_find(st.s, "audin") != nullptr);
    ZCHECK(freerdp_device_collection_find(st.s, "Pessoal") != nullptr);
    ZCHECK(freerdp_device_collection_find(st.s, "hotplug") == nullptr);

    Settings off;
    p.redirectClipboard = false;
    p.audioMode = core::AudioMode::DoNotPlay;
    p.audioCapture = false;
    ZCHECK(apply(off, p));
    ZCHECK(!off.b(FreeRDP_RedirectClipboard));
    ZCHECK(!off.b(FreeRDP_AudioPlayback));
    ZCHECK(!off.b(FreeRDP_RemoteConsoleAudio));
    ZCHECK(freerdp_dynamic_channel_collection_find(off.s, "audin") == nullptr);
}

ZTEST(experiencia_e_graficos) {
    Settings st;
    auto p = baseProfile();
    p.connectionType = static_cast<std::uint32_t>(core::ConnectionType::Modem);
    p.disableWallpaper = true;
    p.compression = false;
    p.dynamicResolution = true;
    p.autoReconnect = false;
    ZCHECK(apply(st, p, {}, kBefore, true));
    ZCHECK_EQ(st.u(FreeRDP_ConnectionType), 1u);
    ZCHECK(st.b(FreeRDP_DisableWallpaper));
    ZCHECK(!st.b(FreeRDP_CompressionEnabled));
    ZCHECK(st.b(FreeRDP_DynamicResolutionUpdate));
    ZCHECK(!st.b(FreeRDP_AutoReconnectionEnabled));
    ZCHECK(st.b(FreeRDP_SupportGraphicsPipeline)); // 32 bits (padrão)
    ZCHECK(st.b(FreeRDP_GfxH264));                 // o FreeRDP decodifica H.264
    ZCHECK(st.b(FreeRDP_GfxAVC444));

    Settings noH264;
    ZCHECK(apply(noH264, baseProfile(), {}, kBefore, false));
    ZCHECK(noH264.b(FreeRDP_SupportGraphicsPipeline));
    ZCHECK(!noH264.b(FreeRDP_GfxH264));
}

ZTEST(gateway_remoteapp_e_teclado) {
    Settings st;
    auto p = baseProfile();
    p.gatewayHost = "gw.corp";
    p.gatewayUsageMethod = 1;
    p.remoteApplicationMode = true;
    p.remoteApplicationProgram = "C:\\app.exe";
    p.remoteApplicationCmdline = "/x";
    p.loadBalanceInfo = "tsv://MS Terminal Services Plugin.1.Farm";
    rdp::SessionEnvironment env;
    env.keyboardLayout = 0x00010416; // português (Brasil ABNT2)
    ZCHECK(apply(st, p, env));
    ZCHECK_EQ(st.str(FreeRDP_GatewayHostname), "gw.corp");
    ZCHECK(st.b(FreeRDP_GatewayEnabled));
    ZCHECK_EQ(st.str(FreeRDP_AlternateShell), "C:\\app.exe /x");
    ZCHECK_EQ(st.u(FreeRDP_LoadBalanceInfoLength), static_cast<UINT32>(p.loadBalanceInfo.size()));
    ZCHECK_EQ(st.u(FreeRDP_KeyboardLayout), 0x00010416u);

    Settings direct;
    ZCHECK(apply(direct, baseProfile()));
    ZCHECK(!direct.b(FreeRDP_GatewayEnabled));
}

// CMP-01: o cache persistente segue a tabela de contornos, pela versão
// carregada.
ZTEST(cache_persistente_e_contorno_da_lista_de_chaves) {
    auto p = baseProfile();
    p.bitmapCache = true;
    rdp::SessionEnvironment env;
    env.bitmapCacheFile = (scratch() / "cache.bmc").string();

    {
        Settings st;
        rdp::AppliedSettings applied;
        ZCHECK(apply(st, p, env, kBefore, false, &applied));
        ZCHECK(st.b(FreeRDP_BitmapCachePersistEnabled));
        ZCHECK_EQ(st.str(FreeRDP_BitmapCachePersistFile), env.bitmapCacheFile);
        ZCHECK(applied.persistentBitmapCache);
        ZCHECK(applied.workarounds.empty());
        ZCHECK(fs::exists(env.bitmapCacheFile)); // preparado para a conexão
    }
    {
        Settings st;
        rdp::AppliedSettings applied;
        ZCHECK(apply(st, p, env, kBroken, false, &applied));
        ZCHECK(!st.b(FreeRDP_BitmapCachePersistEnabled));
        ZCHECK(!applied.persistentBitmapCache);
        ZCHECK_EQ(applied.workarounds.size(), 1u);
        if (!applied.workarounds.empty())
            ZCHECK_EQ(applied.workarounds.front(), "freerdp-persistent-key-list");
    }
    {
        // Só nos testes que conferem a tabela: sem contornos.
        Settings st;
        rdp::AppliedSettings applied;
        auto raw = env;
        raw.applyCompatWorkarounds = false;
        ZCHECK(apply(st, p, raw, kBroken, false, &applied));
        ZCHECK(st.b(FreeRDP_BitmapCachePersistEnabled));
        ZCHECK(applied.workarounds.empty());
    }
    {
        // Sem pedir o cache: nada a contornar, nada a avisar.
        Settings st;
        rdp::AppliedSettings applied;
        auto off = p;
        off.bitmapCache = false;
        ZCHECK(apply(st, off, env, kBroken, false, &applied));
        ZCHECK(!st.b(FreeRDP_BitmapCachePersistEnabled));
        ZCHECK(applied.workarounds.empty());
    }
    {
        // Modo público: nunca cache em disco.
        Settings st;
        rdp::AppliedSettings applied;
        auto pub = p;
        pub.publicMode = true;
        ZCHECK(apply(st, pub, env, kBefore, false, &applied));
        ZCHECK(!st.b(FreeRDP_BitmapCachePersistEnabled));
        ZCHECK(!applied.persistentBitmapCache);
    }
    std::error_code ec;
    fs::remove_all(scratch(), ec);
}

ZTEST_MAIN()
