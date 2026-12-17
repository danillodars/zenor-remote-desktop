// Aviso de confiança de arquivos .rdp (PRD SEG-06, SEG-07, SEG-08) pelo
// caminho real do aplicativo: o AppController decide, para cada arquivo
// aberto, se o aviso aparece antes de conectar. Sem servidor e sem janela.
//
// Regressão coberta: até a 0.2.1, a linha "zenor reviewed:i:1" dentro de
// qualquer .rdp dispensava o aviso, e "Salvar" também. Agora só dispensa o
// que fica fora do arquivo: a aprovação por computador ("Não perguntar
// novamente") e o registro dos arquivos gravados pelo próprio usuário.
#include "ztest.h"

#include "AppController.h"
#include "core/CommandLine.h"
#include "core/Paths.h"
#include "core/ProfileStore.h"
#include "core/RdpTrust.h"

#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QUrl>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

// Um arquivo como o que um atacante mandaria por e-mail: compartilha todas
// as unidades e a pasta pessoal e desliga a verificação de identidade e a
// NLA. A porta 9 local recusa a conexão na hora, caso alguma sessão chegue
// a começar.
const char* kRequests = "full address:s:127.0.0.1:9\r\n"
                        "drivestoredirect:s:*;%\r\n"
                        "redirectclipboard:i:1\r\n"
                        "authentication level:i:0\r\n"
                        "enablecredsspsupport:i:0\r\n";
// A marca que, dentro do arquivo, dispensava o aviso até a 0.2.1.
const char* kLegacyMark = "zenor reviewed:i:1\r\n";

QByteArray hostileFile() {
    return QByteArray(kRequests) + kLegacyMark;
}

QString gRoot; // diretório temporário do teste
int gConfigs = 0;

// Cada caso começa como um usuário novo: nada aprovado, nenhum arquivo próprio.
void freshConfig() {
    qputenv("XDG_CONFIG_HOME", QStringLiteral("%1/config-%2").arg(gRoot).arg(++gConfigs).toLocal8Bit());
}

QString writeFile(const QString& name, const QByteArray& content) {
    const QString path = gRoot + QLatin1Char('/') + name;
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
    return path;
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Uma execução do Zenor. Com o caminho de um arquivo, é o que acontece com
// dois cliques num .rdp no gerenciador de arquivos.
std::unique_ptr<AppController> launch(const std::vector<std::string>& arguments = {}) {
    AppController::setPendingCommandLine(zenor::core::parseCommandLine(arguments));
    return std::make_unique<AppController>();
}

std::unique_ptr<AppController> launchWithFile(const QString& path) {
    return launch({path.toStdString()});
}

bool asksReview(AppController& app) {
    const QVariantMap result = app.prepareConnection();
    return result.value(QStringLiteral("ok")).toBool() &&
           result.value(QStringLiteral("needsReview")).toBool();
}

bool connectsWithoutReview(AppController& app) {
    const QVariantMap result = app.prepareConnection();
    return result.value(QStringLiteral("ok")).toBool() &&
           !result.value(QStringLiteral("needsReview")).toBool();
}

zenor::core::ConnectionProfile profileOf(AppController& app) {
    return static_cast<ConnectionOptions*>(app.options())->profile();
}

} // namespace

ZTEST(marca_no_arquivo_nao_dispensa_o_aviso) {
    freshConfig();
    const auto app = launchWithFile(writeFile(QStringLiteral("hostil.rdp"), hostileFile()));
    ZCHECK_EQ(app->startupAction(), QStringLiteral("connect"));

    const QVariantMap result = app->prepareConnection();
    ZCHECK(result.value(QStringLiteral("ok")).toBool());
    ZCHECK(result.value(QStringLiteral("needsReview")).toBool());
    // O aviso mostra o que o arquivo pede.
    const QVariantMap review = result.value(QStringLiteral("review")).toMap();
    ZCHECK(review.value(QStringLiteral("disablesServerAuth")).toBool());
    bool asksDrives = false;
    for (const QVariant& item : review.value(QStringLiteral("resources")).toList())
        asksDrives =
            asksDrives || item.toMap().value(QStringLiteral("bit")).toUInt() == zenor::core::ResourceDrives;
    ZCHECK(asksDrives);

    // Sem a resposta ao aviso, nenhuma sessão começa.
    SessionViewModel* session =
        app->connectSession(QStringLiteral("usuario"), QStringLiteral("senha"), false);
    ZCHECK(session == nullptr);
    if (session != nullptr)
        app->disposeSession(session);
}

ZTEST(salvar_um_arquivo_de_fora_nao_dispensa_o_aviso) {
    freshConfig();
    // Sem a marca antiga: aqui o que se testa é o botão "Salvar".
    const QString file = writeFile(QStringLiteral("recebido.rdp"), kRequests);
    const auto app = launch();
    ZCHECK(app->openRdpFile(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
    ZCHECK(asksReview(*app));

    // "Salvar" regrava o arquivo, mas não é uma resposta ao aviso.
    ZCHECK(app->saveRdpFile().value(QStringLiteral("ok")).toBool());
    ZCHECK(asksReview(*app));
    ZCHECK(asksReview(*launchWithFile(file)));

    // Com a marca antiga é igual, e ela sai do arquivo ao salvar.
    const QString marked = writeFile(QStringLiteral("recebido-com-marca.rdp"), hostileFile());
    ZCHECK(app->openRdpFile(QUrl::fromLocalFile(marked)).value(QStringLiteral("ok")).toBool());
    ZCHECK(asksReview(*app));
    ZCHECK(app->saveRdpFile().value(QStringLiteral("ok")).toBool());
    ZCHECK(asksReview(*app));
    ZCHECK(!readFile(marked).contains("zenor reviewed"));
    ZCHECK(asksReview(*launchWithFile(marked)));
}

ZTEST(arquivo_gravado_pelo_zenor_nao_repete_o_aviso) {
    freshConfig();
    const QString file = gRoot + QStringLiteral("/meu-servidor.rdp");
    {
        // Opções escolhidas pelo usuário na janela, com a pasta pessoal.
        const auto app = launch();
        app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
        app->options()->insert(QStringLiteral("redirectedDrives"), QStringList{QStringLiteral("%")});
        ZCHECK(connectsWithoutReview(*app));
        // "Salvar como" grava em UTF-16LE, como o MSTSC.
        ZCHECK(app->saveRdpFileAs(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
    }

    // Reaberto com dois cliques: é um arquivo próprio, com as mesmas opções.
    {
        const auto app = launchWithFile(file);
        ZCHECK(connectsWithoutReview(*app));
        ZCHECK_EQ(profileOf(*app).redirectedDrives.size(), 1u);
    }
    // Copiado ou renomeado, o conteúdo é o mesmo.
    const QString copy = gRoot + QStringLiteral("/copia.rdp");
    ZCHECK(QFile::copy(file, copy));
    ZCHECK(connectsWithoutReview(*launchWithFile(copy)));

    // Alterado fora do Zenor (um gateway a mais): volta a pedir o aviso.
    auto document = zenor::core::ProfileStore::readDocument(file.toStdString());
    ZCHECK(document.has_value());
    if (document) {
        document->setString("gatewayhostname", "gw.example");
        document->setInt("gatewayusagemethod", 1);
        ZCHECK(zenor::core::ProfileStore::writeDocument(file.toStdString(), *document,
                                                        zenor::core::RdpFileEncoding::Utf16Le));
    }
    ZCHECK(asksReview(*launchWithFile(file)));

    // Para outro usuário, o mesmo arquivo (a cópia intacta) é de fora.
    freshConfig();
    ZCHECK(asksReview(*launchWithFile(copy)));
}

ZTEST(revisar_e_salvar_torna_o_arquivo_proprio) {
    freshConfig();
    const QString file = writeFile(QStringLiteral("revisado.rdp"), hostileFile());
    {
        const auto app = launch();
        ZCHECK(app->openRdpFile(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
        ZCHECK(asksReview(*app));
        // O usuário desmarca todos os recursos e não aceita reduzir a segurança.
        app->applyReview(0, false, false, false);
        ZCHECK(connectsWithoutReview(*app));
        ZCHECK(app->saveRdpFile().value(QStringLiteral("ok")).toBool());
    }

    // O arquivo regravado tem o que foi aceito, e não pergunta de novo.
    const auto app = launchWithFile(file);
    ZCHECK(connectsWithoutReview(*app));
    const auto profile = profileOf(*app);
    ZCHECK(profile.redirectedDrives.empty());
    ZCHECK(!profile.redirectClipboard);
    ZCHECK_EQ(profile.authenticationLevel, 2u);
}

ZTEST(nao_perguntar_novamente_vale_pelo_computador) {
    freshConfig();
    const QString file = writeFile(QStringLiteral("aprovado.rdp"), hostileFile());
    {
        const auto app = launchWithFile(file);
        const QVariantMap result = app->prepareConnection();
        ZCHECK(result.value(QStringLiteral("needsReview")).toBool());
        int everything = 0;
        for (const QVariant& item :
             result.value(QStringLiteral("review")).toMap().value(QStringLiteral("resources")).toList())
            everything |= item.toMap().value(QStringLiteral("bit")).toInt();
        // Aceita tudo o que o arquivo pede e marca "Não perguntar novamente".
        app->applyReview(everything, true, false, true);
    }
    // O mesmo pedido para o mesmo computador: sem aviso.
    ZCHECK(connectsWithoutReview(*launchWithFile(file)));
    // Um arquivo que pede mais (o microfone): pergunta de novo.
    const QString more =
        writeFile(QStringLiteral("pede-mais.rdp"), hostileFile() + "audiocapturemode:i:1\r\n");
    ZCHECK(asksReview(*launchWithFile(more)));
    // Os mesmos recursos, mas por um gateway que não foi aceito, ou com uma
    // pasta que não estava na lista: pergunta de novo.
    const QString gateway = writeFile(QStringLiteral("outro-gateway.rdp"),
                                      hostileFile() + "gatewayhostname:s:gw.desconhecido.example\r\n"
                                                      "gatewayusagemethod:i:1\r\n");
    ZCHECK(asksReview(*launchWithFile(gateway)));
    const QString folder = writeFile(QStringLiteral("outra-pasta.rdp"),
                                     hostileFile().replace("*;%", "*;%;/var/tmp"));
    ZCHECK(asksReview(*launchWithFile(folder)));
}

ZTEST(favorito_gravado_pelo_zenor_e_arquivo_posto_na_pasta) {
    freshConfig();
    {
        const auto app = launch();
        app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
        app->options()->insert(QStringLiteral("name"), QStringLiteral("Meu servidor"));
        app->saveFavorite();
        ZCHECK_EQ(app->profiles()->rowCount(), 1);
    }
    // Um .rdp posto à mão na pasta de favoritos, com a marca antiga.
    {
        std::ofstream out(zenor::core::configDirectory() / "connections" / "posto-a-mao.rdp",
                          std::ios::binary);
        out << kRequests << kLegacyMark;
    }

    const auto app = launch();
    ProfilesModel* favorites = app->profiles();
    ZCHECK_EQ(favorites->rowCount(), 2);
    const auto rowOf = [&](const QString& name) {
        for (int row = 0; row < favorites->rowCount(); ++row)
            if (favorites->data(favorites->index(row), ProfilesModel::NameRole).toString() == name)
                return row;
        return -1;
    };
    app->loadFavorite(rowOf(QStringLiteral("Meu servidor")));
    ZCHECK(connectsWithoutReview(*app));
    app->loadFavorite(rowOf(QStringLiteral("posto-a-mao")));
    ZCHECK(asksReview(*app));
}

ZTEST(modo_publico_nao_registra_arquivos_proprios) {
    freshConfig();
    const QString file = gRoot + QStringLiteral("/publico.rdp");
    {
        const auto app = launch({"/public"});
        ZCHECK(app->publicMode());
        app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
        ZCHECK(app->saveRdpFileAs(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
    }
    // /public não deixa decisões guardadas: o arquivo volta como de fora.
    ZCHECK(asksReview(*launchWithFile(file)));
}

ZTEST(default_rdp_nao_passa_pelo_aviso) {
    freshConfig();
    // As opções da última conexão, gravadas pelo próprio Zenor na pasta de
    // configuração dele: voltam na abertura, sem aviso.
    const auto directory = zenor::core::configDirectory();
    std::filesystem::create_directories(directory);
    {
        std::ofstream out(directory / "Default.rdp", std::ios::binary);
        out << "full address:s:127.0.0.1:9\r\ndrivestoredirect:s:%\r\n";
    }
    const auto app = launch();
    ZCHECK_EQ(app->options()->value(QStringLiteral("address")).toString(), QStringLiteral("127.0.0.1:9"));
    ZCHECK(connectsWithoutReview(*app));
}

int main(int argc, char** argv) {
    // Sem janela e sem nada do usuário: configuração, dados e cofre isolados.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir home;
    qputenv("HOME", home.path().toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (home.path() + QStringLiteral("/data")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toLocal8Bit());
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
    QGuiApplication::setOrganizationName(QStringLiteral("ZenorTest"));
    gRoot = home.path();
    return ztest::runAll();
}
