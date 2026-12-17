// Fidelidade dos arquivos .rdp (PRD RDP-03 a RDP-11).
#include "ztest.h"

#include "core/ProfileStore.h"
#include "core/RdpFile.h"
#include "core/RdpFileMapper.h"

#include <filesystem>
#include <sstream>

using namespace zenor::core;

namespace {

// Default.rdp de um Windows 11 recém-instalado (conteúdo usual).
const char* kWindowsDefaultRdp = "screen mode id:i:2\r\n"
                                 "use multimon:i:0\r\n"
                                 "desktopwidth:i:1920\r\n"
                                 "desktopheight:i:1080\r\n"
                                 "session bpp:i:32\r\n"
                                 "winposstr:s:0,3,0,0,800,600\r\n"
                                 "compression:i:1\r\n"
                                 "keyboardhook:i:2\r\n"
                                 "audiocapturemode:i:0\r\n"
                                 "videoplaybackmode:i:1\r\n"
                                 "connection type:i:7\r\n"
                                 "networkautodetect:i:1\r\n"
                                 "bandwidthautodetect:i:1\r\n"
                                 "displayconnectionbar:i:1\r\n"
                                 "enableworkspacereconnect:i:0\r\n"
                                 "disable wallpaper:i:0\r\n"
                                 "allow font smoothing:i:0\r\n"
                                 "allow desktop composition:i:0\r\n"
                                 "disable full window drag:i:1\r\n"
                                 "disable menu anims:i:1\r\n"
                                 "disable themes:i:0\r\n"
                                 "disable cursor setting:i:0\r\n"
                                 "bitmapcachepersistenable:i:1\r\n"
                                 "full address:s:servidor01\r\n"
                                 "audiomode:i:0\r\n"
                                 "redirectprinters:i:1\r\n"
                                 "redirectcomports:i:0\r\n"
                                 "redirectsmartcards:i:1\r\n"
                                 "redirectwebauthn:i:1\r\n"
                                 "redirectclipboard:i:1\r\n"
                                 "redirectposdevices:i:0\r\n"
                                 "autoreconnection enabled:i:1\r\n"
                                 "authentication level:i:2\r\n"
                                 "prompt for credentials:i:0\r\n"
                                 "negotiate security layer:i:1\r\n"
                                 "remoteapplicationmode:i:0\r\n"
                                 "alternate shell:s:\r\n"
                                 "shell working directory:s:\r\n"
                                 "gatewayhostname:s:\r\n"
                                 "gatewayusagemethod:i:4\r\n"
                                 "gatewaycredentialssource:i:4\r\n"
                                 "gatewayprofileusagemethod:i:0\r\n"
                                 "promptcredentialonce:i:0\r\n"
                                 "gatewaybrokeringtype:i:0\r\n"
                                 "use redirection server name:i:0\r\n"
                                 "rdgiskdcproxy:i:0\r\n"
                                 "kdcproxyname:s:\r\n"
                                 "enablerdsaadauth:i:0\r\n"
                                 "drivestoredirect:s:\r\n"
                                 "username:s:CORP\\maria\r\n";

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
        out.push_back(line);
    return out;
}

// Quantas linhas diferem (mesma posição) entre dois documentos.
std::size_t changedLines(const std::string& a, const std::string& b) {
    const auto la = lines(a);
    const auto lb = lines(b);
    std::size_t diff = la.size() > lb.size() ? la.size() - lb.size() : lb.size() - la.size();
    for (std::size_t i = 0; i < std::min(la.size(), lb.size()); ++i)
        if (la[i] != lb[i])
            ++diff;
    return diff;
}

} // namespace

ZTEST(default_rdp_do_windows_volta_identico) {
    const auto doc = RdpFileDocument::parse(kWindowsDefaultRdp);
    const auto imported = RdpFileMapper::toProfile(doc);
    ZCHECK_EQ(imported.profile.host, "servidor01");
    ZCHECK(imported.profile.screenMode == ScreenMode::Fullscreen);
    ZCHECK(imported.profile.keyboardHook == KeyboardHook::FullscreenOnly);
    ZCHECK(imported.profile.redirectPrinters); // o arquivo pede; o aviso de confiança decide
    const auto out = RdpFileMapper::fromProfile(imported.profile, doc);
    ZCHECK_EQ(out.serialize(), doc.serialize());
}

ZTEST(alterar_um_campo_muda_so_uma_linha) {
    const auto doc = RdpFileDocument::parse(kWindowsDefaultRdp);
    auto imported = RdpFileMapper::toProfile(doc);
    imported.profile.smartSizing = true; // chave ausente: entra uma linha
    auto out = RdpFileMapper::fromProfile(imported.profile, doc);
    ZCHECK_EQ(changedLines(doc.serialize(), out.serialize()), 1u);
    ZCHECK_EQ(out.getInt("smart sizing").value_or(-1), 1);

    imported = RdpFileMapper::toProfile(doc);
    imported.profile.audioMode = AudioMode::DoNotPlay; // chave presente: troca a linha
    out = RdpFileMapper::fromProfile(imported.profile, doc);
    ZCHECK_EQ(changedLines(doc.serialize(), out.serialize()), 1u);
    ZCHECK_EQ(out.getInt("audiomode").value_or(-1), 2);
}

ZTEST(chaves_desconhecidas_sao_preservadas) {
    const auto doc = RdpFileDocument::parse(kWindowsDefaultRdp);
    const auto imported = RdpFileMapper::toProfile(doc);
    bool sawKdc = false;
    for (const auto& k : imported.unrecognizedKeys)
        sawKdc = sawKdc || k == "kdcproxyname";
    ZCHECK(sawKdc);
    const auto out = RdpFileMapper::fromProfile(imported.profile, doc);
    ZCHECK(out.contains("videoplaybackmode"));
    ZCHECK(out.contains("gatewaybrokeringtype"));
}

ZTEST(campo_apagado_sai_do_arquivo) {
    const auto doc = RdpFileDocument::parse(
        "full address:s:h\r\nalternate shell:s:cmd.exe\r\nloadbalanceinfo:s:tsv://x\r\n"
        "zenor group:s:Trabalho\r\n");
    auto p = RdpFileMapper::toProfile(doc).profile;
    p.alternateShell.clear();
    p.loadBalanceInfo.clear();
    p.group.clear();
    const auto out = RdpFileMapper::fromProfile(p, doc);
    ZCHECK(!out.contains("alternate shell"));
    ZCHECK(!out.contains("loadbalanceinfo"));
    ZCHECK(!out.contains("zenor group"));
    // E não reaparecem ao relermos.
    const auto back = RdpFileMapper::toProfile(out).profile;
    ZCHECK(back.alternateShell.empty());
    ZCHECK(back.loadBalanceInfo.empty());
}

ZTEST(porta_no_endereco_prevalece) {
    auto doc = RdpFileDocument::parse("full address:s:host:4000\r\nserver port:i:3389\r\n");
    ZCHECK_EQ(RdpFileMapper::toProfile(doc).profile.port, 4000);
    doc = RdpFileDocument::parse("full address:s:host\r\nserver port:i:3390\r\n");
    const auto p = RdpFileMapper::toProfile(doc).profile;
    ZCHECK_EQ(p.port, 3390);
    // Sem mudanças, nem o endereço nem "server port" são reescritos.
    ZCHECK_EQ(RdpFileMapper::fromProfile(p, doc).serialize(), doc.serialize());
}

ZTEST(gateway_semantica_do_mstsc) {
    ConnectionProfile p;
    p.gatewayHost = "gw.corp";
    p.gatewayUsageMethod = 4;
    ZCHECK(!p.gatewayInUse()); // 4 = não usar
    p.gatewayUsageMethod = 0;
    ZCHECK(!p.gatewayInUse());
    p.gatewayUsageMethod = 1;
    ZCHECK(p.gatewayInUse());
    ZCHECK(!p.gatewayBypassLocal());
    p.gatewayUsageMethod = 2;
    ZCHECK(p.gatewayInUse());
    ZCHECK(p.gatewayBypassLocal());
    p.gatewayHost.clear();
    ZCHECK(!p.gatewayInUse());
}

ZTEST(chaves_novas_interpretadas) {
    const auto doc = RdpFileDocument::parse(
        "full address:s:h\r\nkeyboardhook:i:1\r\npinconnectionbar:i:0\r\ndesktop size id:i:2\r\n"
        "administrative session:i:1\r\npromptcredentialonce:i:1\r\nautoreconnect max retries:i:5\r\n"
        "compression:i:0\r\nsinglemoninwindowedmode:i:1\r\nredirectwebauthn:i:0\r\n"
        "camerastoredirect:s:*\r\nusbdevicestoredirect:s:*\r\nremoteapplicationfile:s:C:\\a.txt\r\n");
    const auto r = RdpFileMapper::toProfile(doc);
    const auto& p = r.profile;
    ZCHECK(p.keyboardHook == KeyboardHook::Remote);
    ZCHECK(!p.pinConnectionBar);
    ZCHECK_EQ(p.desktopWidth, 1024u);
    ZCHECK_EQ(p.desktopHeight, 768u);
    ZCHECK(p.administrativeSession);
    ZCHECK(p.promptCredentialOnce);
    ZCHECK_EQ(p.autoReconnectMaxRetries, 5u);
    ZCHECK(!p.compression);
    ZCHECK(p.singleMonInWindowedMode);
    ZCHECK(!p.redirectWebAuthn);
    ZCHECK_EQ(p.cameraStoreDirect, "*");
    ZCHECK_EQ(p.usbDeviceStoreDirect, "*");
    ZCHECK_EQ(p.remoteApplicationFile, "C:\\a.txt");
    ZCHECK(r.unrecognizedKeys.empty());
    // "desktop size id" sem largura/altura: não acrescenta linhas ao regravar.
    ZCHECK_EQ(RdpFileMapper::fromProfile(p, doc).serialize(), doc.serialize());
}

ZTEST(migracao_zenor_capture_mode) {
    // 0 (automática) -> 1, 1 (só tela cheia) -> 2, 2 (manual) -> 0.
    const auto hook = [](int old) {
        const auto doc = RdpFileDocument::parse(
            "full address:s:h\r\nzenor capture mode:i:" + std::to_string(old) + "\r\n");
        return RdpFileMapper::toProfile(doc).profile.keyboardHook;
    };
    ZCHECK(hook(0) == KeyboardHook::Remote);
    ZCHECK(hook(1) == KeyboardHook::FullscreenOnly);
    ZCHECK(hook(2) == KeyboardHook::Local);
    // A chave antiga deixa de ser gravada.
    const auto doc = RdpFileDocument::parse("full address:s:h\r\nzenor capture mode:i:0\r\n");
    const auto out = RdpFileMapper::fromProfile(RdpFileMapper::toProfile(doc).profile, doc);
    ZCHECK(!out.contains("zenor capture mode"));
    ZCHECK_EQ(out.getInt("keyboardhook").value_or(-1), 1);
}

ZTEST(padroes_do_mstsc_para_chaves_ausentes) {
    const auto p = RdpFileMapper::toProfile(RdpFileDocument::parse("full address:s:h\r\n")).profile;
    ZCHECK(p.screenMode == ScreenMode::Fullscreen);
    ZCHECK(p.keyboardHook == KeyboardHook::FullscreenOnly);
    ZCHECK(p.redirectClipboard);
    ZCHECK(!p.smartSizing);
    ZCHECK(p.dynamicResolution);
    ZCHECK_EQ(p.connectionType, 7u);
    ZCHECK_EQ(p.gatewayUsageMethod, 4u);
    ZCHECK_EQ(p.authenticationLevel, 2u);
    ZCHECK(p.autoReconnect);
    // Desvios documentados (PRD seção 9).
    ZCHECK(!p.redirectPrinters);
    ZCHECK(!p.redirectSmartcards);
}

ZTEST(velocidade_define_padrao_da_experiencia) {
    const auto p =
        RdpFileMapper::toProfile(RdpFileDocument::parse("full address:s:h\r\nconnection type:i:1\r\n"))
            .profile;
    ZCHECK(p.disableWallpaper);
    ZCHECK(!p.allowFontSmoothing);
    ZCHECK(p.disableThemes);
    const auto lan = experiencePreset(6);
    ZCHECK(!lan.disableWallpaper && lan.allowFontSmoothing && !lan.disableThemes);
    const auto high = experiencePreset(4);
    ZCHECK(high.disableWallpaper && !high.allowFontSmoothing && high.allowDesktopComposition);
    ZCHECK(!high.disableFullWindowDrag && !high.disableMenuAnims && !high.disableThemes);
}

ZTEST(avisos_de_importacao) {
    const auto r = RdpFileMapper::toProfile(RdpFileDocument::parse(
        "full address:s:h\r\ndrivestoredirect:s:C:\\;E:\\;\r\npassword 51:b:01000000D08C9DDF\r\n"
        "devicestoredirect:s:*\r\n"));
    ZCHECK_EQ(r.warnings.size(), 3u);
    for (const auto& k : r.unrecognizedKeys)
        ZCHECK(k != "password 51");
    ZCHECK_EQ(r.profile.redirectedDrives.size(), 2u); // mantidas para regravação fiel
}

ZTEST(codificacao_preservada_e_assinatura) {
    // UTF-16LE com BOM (formato do MSTSC) é lembrado para regravação.
    const std::string utf16 = {'\xFF', '\xFE', 'a', '\0', ':',  '\0', 'i',  '\0',
                               ':',    '\0',   '1', '\0', '\r', '\0', '\n', '\0'};
    ZCHECK(RdpFileDocument::parse(utf16).sourceEncoding() == RdpFileEncoding::Utf16Le);
    ZCHECK(RdpFileDocument::parse("a:i:1\r\n").sourceEncoding() == RdpFileEncoding::Utf8);

    auto signedDoc =
        RdpFileDocument::parse("full address:s:h\r\nsignscope:s:Full Address\r\nsignature:s:AQABAAEAAAD\r\n");
    ZCHECK(signedDoc.hasSignature());
    ZCHECK(signedDoc.removeSignature());
    ZCHECK(!signedDoc.contains("signature"));
    ZCHECK(!signedDoc.contains("signscope"));
}

ZTEST(endereco_formatos_do_mstsc) {
    auto a = RdpFileMapper::parseAddress("servidor01:3390");
    ZCHECK(a && a->host == "servidor01" && a->port == 3390 && a->hasPort);
    a = RdpFileMapper::parseAddress("  10.0.0.1 ");
    ZCHECK(a && a->host == "10.0.0.1" && !a->hasPort);
    a = RdpFileMapper::parseAddress("[2001:db8::1]:3391");
    ZCHECK(a && a->host == "2001:db8::1" && a->port == 3391);
    a = RdpFileMapper::parseAddress("2001:db8::1");
    ZCHECK(a && a->host == "2001:db8::1" && !a->hasPort);
    ZCHECK(!RdpFileMapper::parseAddress("host:abc"));
    ZCHECK(!RdpFileMapper::parseAddress("host:70000"));
    ZCHECK(!RdpFileMapper::parseAddress(""));
    ZCHECK_EQ(RdpFileMapper::formatAddress("h", 3389), "h");
    ZCHECK_EQ(RdpFileMapper::formatAddress("::1", 4000), "[::1]:4000");
}

ZTEST(favoritos_com_nomes_nao_ascii_nao_colidem) {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "zenor-test-fidelity-store";
    fs::remove_all(dir);
    ProfileStore store(dir);
    ConnectionProfile a;
    a.name = "日本";
    a.host = "tokyo";
    ConnectionProfile b;
    b.name = "中国";
    b.host = "beijing";
    ConnectionProfile c;
    c.name = "a/b";
    c.host = "um";
    ConnectionProfile d;
    d.name = "a_b";
    d.host = "dois";
    for (const auto& p : {a, b, c, d})
        ZCHECK(!store.save(p).empty());
    const auto all = store.listAll();
    ZCHECK_EQ(all.size(), 4u);
    ZCHECK_EQ(store.findByName("日本")->profile.host, "tokyo");
    ZCHECK_EQ(store.findByName("中国")->profile.host, "beijing");
    ZCHECK_EQ(store.findByName("a/b")->profile.host, "um");
    ZCHECK_EQ(store.findByName("a_b")->profile.host, "dois");

    // Favorito salvo a partir de um arquivo importado guarda as chaves dele.
    const auto imported = RdpFileDocument::parse("full address:s:x\r\nchave propria:s:1\r\n");
    auto p = RdpFileMapper::toProfile(imported).profile;
    p.name = "Importado";
    store.save(p, &imported);
    ZCHECK(store.findByName("Importado")->document.contains("chave propria"));
    fs::remove_all(dir);
}

ZTEST_MAIN()
