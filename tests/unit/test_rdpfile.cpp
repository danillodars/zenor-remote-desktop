#include "ztest.h"

#include "core/RdpFile.h"
#include "core/RdpFileMapper.h"

using namespace zenor::core;

ZTEST(parse_utf8_basico) {
    const auto doc = RdpFileDocument::parse("full address:s:servidor.exemplo.com:3390\r\n"
                                            "screen mode id:i:2\r\n"
                                            "username:s:danillo\r\n");
    ZCHECK_EQ(doc.entries().size(), 3u);
    ZCHECK_EQ(doc.getString("full address").value_or(""), "servidor.exemplo.com:3390");
    ZCHECK_EQ(doc.getInt("screen mode id").value_or(0), 2);
    // Busca sem distinção de caixa, como o MSTSC.
    ZCHECK_EQ(doc.getString("USERNAME").value_or(""), "danillo");
}

ZTEST(parse_utf16le_com_bom) {
    // "a:i:1\r\n" em UTF-16LE com BOM.
    const std::string bytes = {'\xFF', '\xFE', 'a', '\0', ':',  '\0', 'i',  '\0',
                               ':',    '\0',   '1', '\0', '\r', '\0', '\n', '\0'};
    const auto doc = RdpFileDocument::parse(bytes);
    ZCHECK_EQ(doc.entries().size(), 1u);
    ZCHECK_EQ(doc.getInt("a").value_or(0), 1);
}

ZTEST(roundtrip_utf16) {
    const std::string original = "endereço çãé 😀";
    ZCHECK_EQ(text::utf16LeToUtf8(text::utf8ToUtf16Le(original)), original);
}

ZTEST(linhas_malformadas_geram_aviso) {
    const auto doc = RdpFileDocument::parse("linha sem formato\r\nfull address:s:h\r\nx:q:1\r\n");
    ZCHECK_EQ(doc.entries().size(), 1u);
    ZCHECK_EQ(doc.warnings().size(), 2u);
}

ZTEST(serializa_preservando_ordem) {
    auto doc = RdpFileDocument::parse("b:i:1\r\na:s:dois\r\n");
    doc.setInt("b", 7);
    const auto out = doc.serialize(RdpFileEncoding::Utf8);
    ZCHECK_EQ(out, "b:i:7\r\na:s:dois\r\n");
}

ZTEST(mapper_importa_campos_principais) {
    const auto doc = RdpFileDocument::parse("full address:s:host.corp:4000\r\n"
                                            "username:s:maria\r\n"
                                            "domain:s:CORP\r\n"
                                            "screen mode id:i:2\r\n"
                                            "use multimon:i:1\r\n"
                                            "selectedmonitors:s:0,2\r\n"
                                            "audiomode:i:2\r\n"
                                            "redirectclipboard:i:0\r\n"
                                            "gatewayhostname:s:gw.corp\r\n"
                                            "chave desconhecida:s:valor\r\n");
    const auto result = RdpFileMapper::toProfile(doc);
    ZCHECK_EQ(result.profile.host, "host.corp");
    ZCHECK_EQ(result.profile.port, 4000);
    ZCHECK_EQ(result.profile.username, "maria");
    ZCHECK_EQ(result.profile.domain, "CORP");
    ZCHECK(result.profile.screenMode == ScreenMode::Fullscreen);
    ZCHECK(result.profile.useMultimon);
    ZCHECK_EQ(result.profile.selectedMonitors.size(), 2u);
    ZCHECK(result.profile.audioMode == AudioMode::DoNotPlay);
    ZCHECK(!result.profile.redirectClipboard);
    ZCHECK_EQ(result.profile.gatewayHost, "gw.corp");
    // Campo não interpretado é reportado (plano §4.1).
    ZCHECK_EQ(result.unrecognizedKeys.size(), 1u);
    ZCHECK_EQ(result.unrecognizedKeys.front(), "chave desconhecida");
}

ZTEST(mapper_ipv6) {
    const auto doc = RdpFileDocument::parse("full address:s:[2001:db8::1]:3391\r\n");
    const auto result = RdpFileMapper::toProfile(doc);
    ZCHECK_EQ(result.profile.host, "2001:db8::1");
    ZCHECK_EQ(result.profile.port, 3391);
}

ZTEST(mapper_export_preserva_desconhecidas) {
    const auto imported = RdpFileDocument::parse("full address:s:h1\r\n"
                                                 "extensao proprietaria:s:xyz\r\n");
    auto result = RdpFileMapper::toProfile(imported);
    result.profile.host = "h2";
    const auto out = RdpFileMapper::fromProfile(result.profile, imported);
    ZCHECK_EQ(out.getString("extensao proprietaria").value_or(""), "xyz");
    ZCHECK_EQ(out.getString("full address").value_or(""), "h2");
}

ZTEST(export_novo_arquivo_minimo) {
    ConnectionProfile p;
    p.host = "10.0.0.5";
    p.username = "admin";
    const auto doc = RdpFileMapper::fromProfile(p);
    ZCHECK_EQ(doc.getString("full address").value_or(""), "10.0.0.5");
    // Como o MSTSC: a porta vai no endereço (e só quando não é 3389).
    ZCHECK(!doc.contains("server port"));
    ZCHECK_EQ(doc.getInt("enablecredsspsupport").value_or(-1), 1);
    ZCHECK_EQ(doc.getInt("screen mode id").value_or(-1), 2);
    ZCHECK_EQ(doc.getInt("keyboardhook").value_or(-1), 2);
    // Round-trip: reimportar devolve o mesmo host.
    const auto back = RdpFileMapper::toProfile(doc);
    ZCHECK_EQ(back.profile.host, "10.0.0.5");
    ZCHECK(back.unrecognizedKeys.empty());
}

ZTEST(campos_enterprise_roundtrip) {
    const auto doc =
        RdpFileDocument::parse("full address:s:farm.corp\r\n"
                               "gatewayhostname:s:gw.corp\r\n"
                               "gatewayusagemethod:i:1\r\n"
                               "loadbalanceinfo:s:tsv://MS Terminal Services Plugin.1.Colecao\r\n"
                               "authentication level:i:1\r\n"
                               "alternate shell:s:C:\\\\apps\\\\erp.exe\r\n"
                               "remoteapplicationmode:i:1\r\n"
                               "remoteapplicationprogram:s:||erp\r\n");
    const auto result = RdpFileMapper::toProfile(doc);
    ZCHECK_EQ(result.profile.gatewayHost, "gw.corp");
    ZCHECK_EQ(result.profile.gatewayUsageMethod, 1u);
    ZCHECK_EQ(result.profile.loadBalanceInfo, "tsv://MS Terminal Services Plugin.1.Colecao");
    ZCHECK_EQ(result.profile.authenticationLevel, 1u);
    ZCHECK(result.profile.remoteApplicationMode);
    ZCHECK_EQ(result.profile.remoteApplicationProgram, "||erp");
    ZCHECK(result.unrecognizedKeys.empty());

    // Round-trip preserva o cookie de farm.
    const auto out = RdpFileMapper::fromProfile(result.profile);
    ZCHECK_EQ(out.getString("loadbalanceinfo").value_or(""), "tsv://MS Terminal Services Plugin.1.Colecao");
    ZCHECK_EQ(out.getInt("gatewayusagemethod").value_or(0), 1);
}

ZTEST(export_ipv6_com_colchetes) {
    ConnectionProfile p;
    p.host = "2001:db8::7";
    p.port = 3390;
    const auto doc = RdpFileMapper::fromProfile(p);
    ZCHECK_EQ(doc.getString("full address").value_or(""), "[2001:db8::7]:3390");
}

ZTEST_MAIN()
