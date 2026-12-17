// Confiança em arquivos .rdp (PRD SEG-06): o que dispensa o aviso fica fora
// do arquivo. Cobre a impressão digital do conteúdo, os arquivos próprios no
// RdpTrustStore e a chave antiga "zenor reviewed", que não tem mais efeito.
// O caminho completo do aplicativo está em tests/ui/test_rdp_review.cpp.
#include "ztest.h"

#include "core/RdpFile.h"
#include "core/RdpFileMapper.h"
#include "core/RdpTrust.h"
#include "core/Sha256.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

using namespace zenor::core;
namespace fs = std::filesystem;

namespace {

// Um arquivo como o que um atacante mandaria: pede as unidades e desliga a
// verificação de identidade e a NLA.
const char* kHostile = "full address:s:servidor-desconhecido.example\r\n"
                       "drivestoredirect:s:*;%\r\n"
                       "authentication level:i:0\r\n"
                       "enablecredsspsupport:i:0\r\n";
// A marca que as versões até a 0.2.1 aceitavam como "já revisado".
const char* kLegacyMark = "zenor reviewed:i:1\r\n";

fs::path freshFile(const char* name) {
    const auto file = fs::temp_directory_path() / name;
    fs::remove(file);
    return file;
}

RdpFileDocument hostDocument(std::size_t n) {
    return RdpFileDocument::parse("full address:s:host" + std::to_string(n) + "\r\n");
}

} // namespace

ZTEST(sha256_vetores_conhecidos) {
    // FIPS 180-4.
    ZCHECK_EQ(sha256Hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    ZCHECK_EQ(sha256Hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    ZCHECK_EQ(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    ZCHECK_EQ(sha256Hex(std::string(1000000, 'a')),
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    // Em volta dos limites de bloco: o final ocupa um bloco ou dois.
    const std::pair<std::size_t, const char*> edges[] = {
        {55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
        {56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
        {63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
        {64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
        {65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
        {119, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"},
        {120, "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c"},
    };
    for (const auto& [size, expected] : edges)
        ZCHECK_EQ(sha256Hex(std::string(size, 'a')), expected);
}

ZTEST(marca_dentro_do_arquivo_nao_tem_efeito) {
    const auto plain = RdpFileDocument::parse(kHostile);
    const auto marked = RdpFileDocument::parse(std::string(kHostile) + kLegacyMark);

    // A chave é conhecida (não aparece como "sem efeito no Zenor")...
    ZCHECK(RdpFileMapper::isRecognizedKey("zenor reviewed"));
    ZCHECK(RdpFileMapper::toProfile(marked).unrecognizedKeys.empty());

    // ...mas o perfil lido é o mesmo com ou sem ela...
    const auto fromPlain = RdpFileMapper::toProfile(plain).profile;
    const auto fromMarked = RdpFileMapper::toProfile(marked).profile;
    ZCHECK_EQ(RdpFileMapper::fromProfile(fromMarked).serialize(),
              RdpFileMapper::fromProfile(fromPlain).serialize());

    // ...ela sai do arquivo na regravação, e documentos novos nunca a têm.
    ZCHECK(marked.contains("zenor reviewed"));
    ZCHECK(!RdpFileMapper::fromProfile(fromMarked, marked).contains("zenor reviewed"));
    ZCHECK(!RdpFileMapper::fromProfile(fromMarked).contains("zenor reviewed"));
    // Sem a marca, regravar continua não mexendo em nada.
    ZCHECK_EQ(RdpFileMapper::fromProfile(fromPlain, plain).serialize(), plain.serialize());
}

ZTEST(impressao_digital_segue_o_conteudo) {
    const std::string crlf = "full address:s:servidor01\r\nusername:s:CORP\\maria\r\n";
    const auto doc = RdpFileDocument::parse(crlf);
    // SHA-256 das linhas "chave:tipo:valor\r\n" em UTF-8. Mudar este formato
    // faria todos os arquivos próprios voltarem a pedir o aviso.
    ZCHECK_EQ(documentFingerprint(doc), "80152799559c25c2cdcaaac60cde0ab6b4e2b2b1f8c198b53283cdda67373e5a");
    ZCHECK_EQ(documentFingerprint(doc), sha256Hex(crlf));

    // A mesma conexão com outra quebra de linha ou em outra codificação.
    const std::string lf = "full address:s:servidor01\nusername:s:CORP\\maria\n";
    ZCHECK_EQ(documentFingerprint(RdpFileDocument::parse(lf)), documentFingerprint(doc));
    ZCHECK_EQ(documentFingerprint(RdpFileDocument::parse(doc.serialize(RdpFileEncoding::Utf16Le))),
              documentFingerprint(doc));

    // Qualquer diferença de conteúdo muda a impressão digital.
    const auto differs = [&](const std::string& content) {
        return documentFingerprint(RdpFileDocument::parse(content)) != documentFingerprint(doc);
    };
    ZCHECK(differs("full address:s:servidor02\r\nusername:s:CORP\\maria\r\n")); // valor
    ZCHECK(differs("full address:s:servidor01\r\nusername:b:CORP\\maria\r\n")); // tipo
    ZCHECK(differs("username:s:CORP\\maria\r\nfull address:s:servidor01\r\n")); // ordem
    ZCHECK(differs(crlf + "drivestoredirect:s:*\r\n"));                         // linha a mais
    ZCHECK(differs(crlf + "full address:s:outro\r\n"));                         // chave repetida
}

ZTEST(arquivo_proprio_e_reconhecido_pelo_conteudo) {
    const auto file = freshFile("zenor-test-own-rdp");
    const auto own = RdpFileDocument::parse("full address:s:servidor01\r\ndrivestoredirect:s:*\r\n");
    const auto hostile = RdpFileDocument::parse(std::string(kHostile) + kLegacyMark);
    {
        RdpTrustStore store(file);
        // De saída nada é próprio, diga o arquivo o que disser.
        ZCHECK(!store.isOwnDocument(own));
        ZCHECK(!store.isOwnDocument(hostile));

        store.rememberOwnDocument(own);
        ZCHECK(store.isOwnDocument(own));
        ZCHECK(!store.isOwnDocument(hostile));
        // Alterado fora do Zenor (um gateway a mais): deixa de ser próprio.
        ZCHECK(!store.isOwnDocument(RdpFileDocument::parse(
            "full address:s:servidor01\r\ndrivestoredirect:s:*\r\ngatewayhostname:s:gw.example\r\n")));

        // Um documento vazio nunca é registrado nem reconhecido.
        store.rememberOwnDocument(RdpFileDocument{});
        ZCHECK(!store.isOwnDocument(RdpFileDocument{}));
    }

    // Vale entre execuções e convive com as aprovações por computador.
    RdpReview review;
    review.resources = ResourceDrives | ResourceClipboard;
    {
        RdpTrustStore store(file);
        ZCHECK(store.isOwnDocument(own));
        store.remember("srv:3389", review);
    }
    RdpTrustStore reloaded(file);
    ZCHECK(reloaded.isOwnDocument(own));
    ZCHECK(!reloaded.isOwnDocument(hostile));
    ZCHECK(reloaded.covers("srv:3389", review));
    fs::remove(file);
}

ZTEST(duas_janelas_nao_perdem_o_que_a_outra_gravou) {
    const auto file = freshFile("zenor-test-own-rdp-janelas");
    const auto docA = hostDocument(1);
    const auto docB = hostDocument(2);
    RdpReview review;
    review.resources = ResourceClipboard;

    // Cada .rdp aberto é um processo, com a própria cópia em memória.
    RdpTrustStore first(file);
    RdpTrustStore second(file);
    first.rememberOwnDocument(docA);
    second.remember("srv:3389", review);
    second.rememberOwnDocument(docB);
    first.remember("outro:3389", review);

    RdpTrustStore reloaded(file);
    ZCHECK(reloaded.isOwnDocument(docA));
    ZCHECK(reloaded.isOwnDocument(docB));
    ZCHECK(reloaded.covers("srv:3389", review));
    ZCHECK(reloaded.covers("outro:3389", review));
    fs::remove(file);
}

ZTEST(limite_de_arquivos_proprios) {
    const auto file = freshFile("zenor-test-own-rdp-limite");
    const std::size_t extra = 10;
    const std::size_t total = RdpTrustStore::kMaxOwnDocuments + extra;
    {
        std::ofstream out(file, std::ios::binary);
        out << "srv:3389 3 0 0\n";
        out << "sha256 isto-nao-e-uma-impressao-digital\n";
        for (std::size_t i = 0; i < total; ++i)
            out << "sha256 " << documentFingerprint(hostDocument(i)) << "\n";
    }
    RdpTrustStore store(file);
    // Ficam as mais recentes (as do fim do arquivo).
    ZCHECK(!store.isOwnDocument(hostDocument(0)));
    ZCHECK(!store.isOwnDocument(hostDocument(extra - 1)));
    ZCHECK(store.isOwnDocument(hostDocument(extra)));
    ZCHECK(store.isOwnDocument(hostDocument(total - 1)));

    // Uma nova entra e a mais antiga sai; as aprovações continuam lá.
    const auto newest = RdpFileDocument::parse("full address:s:novo\r\n");
    store.rememberOwnDocument(newest);
    RdpTrustStore reloaded(file);
    ZCHECK(reloaded.isOwnDocument(newest));
    ZCHECK(!reloaded.isOwnDocument(hostDocument(extra)));
    ZCHECK(reloaded.isOwnDocument(hostDocument(extra + 1)));
    RdpReview review;
    review.resources = ResourceDrives | ResourceClipboard;
    ZCHECK(reloaded.covers("srv:3389", review));
    fs::remove(file);
}

ZTEST(aprovacao_vale_para_as_unidades_e_o_gateway_aceitos) {
    const auto file = freshFile("zenor-test-trust-detalhes");
    ConnectionProfile p;
    p.host = "srv";
    p.redirectedDrives = {"/srv/troca", "/mnt/Meus arquivos é 100%"};
    p.gatewayHost = "GW.empresa.example";
    p.gatewayUsageMethod = 1;
    const auto target = p.targetKey();
    RdpTrustStore(file).remember(target, reviewFor(p));

    const RdpTrustStore store(file); // relido do disco
    ZCHECK(store.covers(target, reviewFor(p)));

    auto fewer = p; // pedir menos continua coberto
    fewer.redirectedDrives = {"/mnt/Meus arquivos é 100%"};
    fewer.gatewayUsageMethod = 4;
    ZCHECK(store.covers(target, reviewFor(fewer)));
    auto sameGateway = p;
    sameGateway.gatewayHost = "gw.EMPRESA.example";
    ZCHECK(store.covers(target, reviewFor(sameGateway)));

    auto otherDrive = p;
    otherDrive.redirectedDrives = {"/srv/troca", "%"};
    ZCHECK(!store.covers(target, reviewFor(otherDrive)));
    auto otherGateway = p;
    otherGateway.gatewayHost = "gw.desconhecido.example";
    ZCHECK(!store.covers(target, reviewFor(otherGateway)));
    fs::remove(file);
}

// Gravadas até a 0.4.1: não dizem quais unidades nem qual gateway.
ZTEST(aprovacao_antiga_nao_cobre_unidades_nem_gateway) {
    const auto file = freshFile("zenor-test-trust-antiga");
    std::ofstream(file, std::ios::binary) << "srv:3389 511 0 0\n"; // todos os recursos
    const RdpTrustStore store(file);
    ConnectionProfile p;
    p.host = "srv";
    p.redirectClipboard = true;
    ZCHECK(store.covers("srv:3389", reviewFor(p)));
    auto drives = p;
    drives.redirectedDrives = {"/srv/troca"};
    ZCHECK(!store.covers("srv:3389", reviewFor(drives)));
    auto gateway = p;
    gateway.gatewayHost = "gw.example";
    gateway.gatewayUsageMethod = 2;
    ZCHECK(!store.covers("srv:3389", reviewFor(gateway)));
    fs::remove(file);
}

ZTEST_MAIN()
