// Abertura do aplicativo de cada jeito (PRD CON-05, RDP-01, RDP-02, RDP-08):
// a janela real (Main.qml) com a última conexão, com um arquivo .rdp (dois
// cliques), com /edit e com /v:, na plataforma "offscreen" e sem servidor.
// Confere que o computador pedido chega ao campo "Computador" e que o
// primeiro diálogo é o certo e aparece.
//
// Regressões cobertas (até a 0.2.1): o campo "Computador" apagava, ao ser
// montado, o endereço carregado antes de a janela existir; e, com dois
// cliques num .rdp, o pedido de credenciais abria na janela ainda oculta.
#include "ztest.h"

#include "AppController.h"
#include "ConnectionListModel.h"
#include "core/CommandLine.h"
#include "core/Paths.h"

#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQml/qqml.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

Q_IMPORT_QML_PLUGIN(ZenorPlugin)

namespace {

QString gRoot; // diretório temporário do teste
int gConfigs = 0;
int gWarnings = 0;
QtMessageHandler gPrevious = nullptr;

// Qualquer aviso do QML (binding quebrado, laço de bindings...) reprova.
void handler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool qml = message.contains(QLatin1String(".qml:")) ||
                     (context.category != nullptr && QByteArray(context.category).startsWith("qt.qml"));
    if (type != QtDebugMsg && type != QtInfoMsg && qml) {
        ++gWarnings;
        std::fprintf(stderr, "AVISO QML: %s\n", message.toLocal8Bit().constData());
    }
    if (gPrevious != nullptr)
        gPrevious(type, context, message);
}

void settle(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Cada caso começa como um usuário novo: sem última conexão, sem histórico
// e sem arquivos próprios.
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

// Uma execução do Zenor com a janela real, como em main.cpp.
struct Startup {
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    AppController* controller = nullptr;

    explicit Startup(const std::vector<std::string>& arguments) {
        AppController::setPendingCommandLine(zenor::core::parseCommandLine(arguments));
        engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Zenor/Main.qml")));
        if (!engine.rootObjects().isEmpty()) {
            window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
            controller = engine.singletonInstance<AppController*>(qmlTypeId("Zenor", 1, 0, "AppController"));
        }
        settle(500); // a conexão automática (Qt.callLater) e a abertura do diálogo
    }

    [[nodiscard]] bool loaded() const { return window != nullptr && controller != nullptr; }

    [[nodiscard]] QString address() const {
        return controller->options()->value(QStringLiteral("address")).toString();
    }

    // Os campos "Computador": o da tela inicial e o do editor (Básico).
    [[nodiscard]] QList<QObject*> computerFields() const {
        return window->findChildren<QObject*>(QStringLiteral("computerField"));
    }

    // Todos os campos mostram exatamente este texto?
    [[nodiscard]] bool fieldsShow(const QString& text) const {
        const auto fields = computerFields();
        if (fields.size() != 2)
            return false;
        for (const QObject* field : fields) {
            const auto* input = field->property("contentItem").value<QQuickItem*>();
            if (field->property("editText").toString() != text || input == nullptr ||
                input->property("text").toString() != text)
                return false;
        }
        return true;
    }

    [[nodiscard]] bool dialogVisible(const char* objectName) const {
        const QObject* dialog = window->findChild<QObject*>(QString::fromLatin1(objectName));
        return dialog != nullptr && dialog->property("visible").toBool();
    }

    [[nodiscard]] int sessionWindows() const {
        int count = 0;
        for (const QWindow* other : QGuiApplication::topLevelWindows())
            if (other != window && other->isVisible() && qobject_cast<const QQuickWindow*>(other) != nullptr)
                ++count;
        return count;
    }
};

} // namespace

ZTEST(ultima_conexao_volta_ao_campo_computador) {
    freshConfig();
    const auto directory = zenor::core::configDirectory();
    std::filesystem::create_directories(directory);
    {
        std::ofstream out(directory / "Default.rdp", std::ios::binary);
        out << "full address:s:servidor01:3390\r\nusername:s:CORP\\maria\r\n";
    }
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK(app.window->isVisible());
    ZCHECK_EQ(app.address(), QStringLiteral("servidor01:3390"));
    ZCHECK(app.fieldsShow(QStringLiteral("servidor01:3390")));
    ZCHECK(!app.dialogVisible("credentialsDialog"));
    ZCHECK(!app.dialogVisible("reviewDialog"));
}

ZTEST(campo_e_opcoes_andam_juntos) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK(app.fieldsShow(QString()));

    // Digitar no campo (o texto do campo de edição muda) chega às opções e
    // ao outro campo.
    const auto fields = app.computerFields();
    ZCHECK_EQ(fields.size(), 2);
    if (fields.size() != 2)
        return;
    auto* input = fields.first()->property("contentItem").value<QQuickItem*>();
    ZCHECK(input != nullptr);
    if (input == nullptr)
        return;
    input->setProperty("text", QStringLiteral("servidor02:3391"));
    ZCHECK_EQ(app.address(), QStringLiteral("servidor02:3391"));
    ZCHECK(app.fieldsShow(QStringLiteral("servidor02:3391")));

    // Abrir um arquivo ("Abrir...") e começar uma conexão nova chegam aos campos.
    const QString file = writeFile(QStringLiteral("terceiro.rdp"), "full address:s:servidor03\r\n");
    ZCHECK(app.controller->openRdpFile(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
    ZCHECK_EQ(app.address(), QStringLiteral("servidor03"));
    ZCHECK(app.fieldsShow(QStringLiteral("servidor03")));
    app.controller->newConnection();
    ZCHECK_EQ(app.address(), QString());
    ZCHECK(app.fieldsShow(QString()));
}

ZTEST(editar_um_arquivo_mantem_o_computador) {
    freshConfig();
    const QString file = writeFile(QStringLiteral("editar.rdp"), "full address:s:servidor04:3392\r\n");
    const Startup app({"/edit", file.toStdString()});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    // Abre nas opções, sem conectar e sem diálogo.
    ZCHECK(app.window->isVisible());
    ZCHECK(app.window->property("showOptions").toBool());
    ZCHECK_EQ(app.address(), QStringLiteral("servidor04:3392"));
    ZCHECK(app.fieldsShow(QStringLiteral("servidor04:3392")));
    ZCHECK(!app.dialogVisible("credentialsDialog"));
    ZCHECK(!app.dialogVisible("reviewDialog"));
    ZCHECK_EQ(app.sessionWindows(), 0);
}

ZTEST(dois_cliques_num_arquivo_de_fora_mostram_o_aviso) {
    freshConfig();
    // Como o de um atacante, com a marca que dispensava o aviso até a 0.2.1.
    const QString file = writeFile(QStringLiteral("de-fora.rdp"), "full address:s:127.0.0.1:9\r\n"
                                                                  "drivestoredirect:s:*;%\r\n"
                                                                  "authentication level:i:0\r\n"
                                                                  "zenor reviewed:i:1\r\n");
    const Startup app({file.toStdString()});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK_EQ(app.address(), QStringLiteral("127.0.0.1:9"));
    // O aviso de confiança, na janela (que começa oculta) agora visível.
    ZCHECK(app.dialogVisible("reviewDialog"));
    ZCHECK(app.window->isVisible());
    ZCHECK(!app.dialogVisible("credentialsDialog"));
    ZCHECK_EQ(app.sessionWindows(), 0);
}

ZTEST(dois_cliques_num_arquivo_proprio_pedem_as_credenciais) {
    freshConfig();
    const QString file = gRoot + QStringLiteral("/proprio.rdp");
    {
        // Gravado pelo usuário no Zenor, numa execução anterior.
        AppController::setPendingCommandLine(zenor::core::parseCommandLine({}));
        AppController earlier;
        earlier.options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
        ZCHECK(earlier.saveRdpFileAs(QUrl::fromLocalFile(file)).value(QStringLiteral("ok")).toBool());
    }
    const Startup app({file.toStdString()});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK_EQ(app.address(), QStringLiteral("127.0.0.1:9"));
    // Sem aviso; o pedido de credenciais, com a janela visível.
    ZCHECK(!app.dialogVisible("reviewDialog"));
    ZCHECK(app.dialogVisible("credentialsDialog"));
    ZCHECK(app.window->isVisible());
    const QObject* credentials = app.window->findChild<QObject*>(QStringLiteral("credentialsDialog"));
    ZCHECK(credentials != nullptr &&
           credentials->property("computer").toString() == QStringLiteral("127.0.0.1:9"));
    ZCHECK_EQ(app.sessionWindows(), 0);
}

ZTEST(opcao_v_preenche_o_computador_e_pede_as_credenciais) {
    freshConfig();
    const Startup app({"/v:127.0.0.1:9"});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK_EQ(app.address(), QStringLiteral("127.0.0.1:9"));
    ZCHECK(app.fieldsShow(QStringLiteral("127.0.0.1:9")));
    ZCHECK(app.dialogVisible("credentialsDialog"));
    ZCHECK(app.window->isVisible());
    ZCHECK_EQ(app.sessionWindows(), 0);
}

ZTEST(dois_cliques_num_remoteapp_mostram_o_aviso_de_remoteapp) {
    freshConfig();
    const QString file =
        writeFile(QStringLiteral("remoteapp.rdp"), "full address:s:127.0.0.1:9\r\n"
                                                   "remoteapplicationmode:i:1\r\n"
                                                   "remoteapplicationprogram:s:||contabilidade\r\n");
    const Startup app({file.toStdString()});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    ZCHECK(app.dialogVisible("remoteAppDialog"));
    ZCHECK(app.window->isVisible());
    ZCHECK(!app.dialogVisible("credentialsDialog"));
    ZCHECK_EQ(app.sessionWindows(), 0);
}

// --- Tela inicial e editor (PRD do redesenho) -------------------------------

namespace {

// Guarda uma conexão na lista, como o usuário que dá um nome a ela.
void addFavorite(AppController* controller, const QString& name, const QString& address,
                 const QString& group = {}) {
    controller->newConnection();
    auto* opts = controller->options();
    opts->setProperty("address", address);
    opts->setProperty("name", name);
    opts->setProperty("group", group);
    controller->saveFavorite();
    controller->newConnection();
}

QString credentialsComputer(const Startup& app) {
    const QObject* dialog = app.window->findChild<QObject*>(QStringLiteral("credentialsDialog"));
    return dialog != nullptr ? dialog->property("computer").toString() : QString();
}

} // namespace

// T1 do PRD: digitar o computador e Enter leva direto ao pedido de senha.
ZTEST(inicio_enter_conecta_ao_endereco_digitado) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    QObject* home = app.window->findChild<QObject*>(QStringLiteral("homePage"));
    ZCHECK(home != nullptr);
    if (home == nullptr)
        return;
    app.controller->options()->setProperty("address", QStringLiteral("servidor09"));
    QMetaObject::invokeMethod(home, "submit");
    settle(300);
    ZCHECK(app.dialogVisible("credentialsDialog"));
    ZCHECK_EQ(credentialsComputer(app), QStringLiteral("servidor09"));
}

// INI-01: o texto digitado filtra a lista; com uma conexão só, Enter
// conecta a ela (e não a um computador chamado "fin").
ZTEST(inicio_filtro_com_uma_conexao_e_enter_conecta_a_ela) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    addFavorite(app.controller, QStringLiteral("Escritório"), QStringLiteral("servidor01"));
    addFavorite(app.controller, QStringLiteral("Financeiro"), QStringLiteral("10.0.0.20"),
                QStringLiteral("Trabalho"));
    auto* list = app.controller->connections();
    ZCHECK_EQ(list->totalCount(), 2);
    app.controller->options()->setProperty("address", QStringLiteral("fin"));
    list->setFilter(QStringLiteral("fin"));
    ZCHECK_EQ(list->count(), 1);
    QObject* home = app.window->findChild<QObject*>(QStringLiteral("homePage"));
    QMetaObject::invokeMethod(home, "submit");
    settle(300);
    ZCHECK(app.dialogVisible("credentialsDialog"));
    ZCHECK_EQ(credentialsComputer(app), QStringLiteral("10.0.0.20"));
    ZCHECK_EQ(app.address(), QStringLiteral("10.0.0.20"));
    ZCHECK(list->filter().isEmpty());
}

// INI-05: remover mostra "Desfazer", e desfazer devolve a conexão.
ZTEST(inicio_remover_e_desfazer) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    addFavorite(app.controller, QStringLiteral("Escritório"), QStringLiteral("servidor01"));
    auto* list = app.controller->connections();
    ZCHECK_EQ(list->totalCount(), 1);
    QMetaObject::invokeMethod(app.window, "removeRow", Q_ARG(QVariant, QVariant(0)));
    settle(200);
    ZCHECK_EQ(list->totalCount(), 0);
    QObject* toast = app.window->findChild<QObject*>(QStringLiteral("toast"));
    ZCHECK(toast != nullptr && toast->property("visible").toBool());
    if (toast == nullptr)
        return;
    QMetaObject::invokeMethod(toast, "actionTriggered");
    settle(200);
    ZCHECK_EQ(list->totalCount(), 1);
    ZCHECK_EQ(list->get(0).value(QStringLiteral("name")).toString(), QStringLiteral("Escritório"));
}

// EDI-01: toda opção das abas antigas tem um controle no editor novo.
ZTEST(editor_tem_controle_para_cada_opcao) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    // Largura e altura ficam na escolha do tamanho (opt_fullscreen).
    const char* keys[] = {
        "address", "administrativeSession", "allowDesktopComposition", "allowFontSmoothing",
        "allowLegacyRdpSecurity", "alternateShell", "audioCapture", "audioMode", "authenticationLevel",
        "autoReconnect", "bitmapCache", "colorDepth", "connectionType", "disableFullWindowDrag",
        "disableMenuAnims", "disableThemes", "disableWallpaper", "displayConnectionBar", "dynamicResolution",
        "enableNla", "fileDropEnabled", "fullscreen", "gatewayCredentialsSource", "gatewayHost",
        "gatewayProfileUsageMethod", "gatewayUsageMethod", "group", "keyboardHook", "name",
        "promptCredentialOnce", "promptForCredentials", "redirectCameras", "redirectClipboard",
        "redirectComPorts", "redirectedDrives", "redirectPrinters", "redirectSmartcards", "redirectUsb",
        "redirectWebAuthn", "selectedMonitors", "shellWorkingDirectory", "smartSizing", "useMultimon",
        "username",
    };
    QObject* editor = app.window->findChild<QObject*>(QStringLiteral("connectionEditor"));
    ZCHECK(editor != nullptr);
    if (editor == nullptr)
        return;
    for (const char* key : keys) {
        const QString name = QStringLiteral("opt_") + QString::fromLatin1(key);
        if (editor->findChild<QObject*>(name) == nullptr) {
            std::fprintf(stderr, "sem controle no editor: %s\n", key);
            ZCHECK(false);
        }
        ZCHECK(app.controller->options()->contains(QString::fromLatin1(key)));
    }
}

// EDI-06: numa conexão da lista, a mudança é salva sozinha, inclusive
// quando vem de uma predefinição (C++).
ZTEST(editor_salva_sozinho) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    addFavorite(app.controller, QStringLiteral("Escritório"), QStringLiteral("servidor01"));
    app.controller->loadConnection(0);
    ZCHECK_EQ(app.controller->editingFavorite(), QStringLiteral("Escritório"));
    auto* opts = app.controller->options();
    const bool printers = opts->value(QStringLiteral("redirectPrinters")).toBool();
    opts->setProperty("redirectPrinters", !printers); // como uma escrita do QML
    QMetaObject::invokeMethod(opts, "applyConnectionTypePreset", Q_ARG(int, 2));
    settle(1200);
    app.controller->newConnection();
    ZCHECK(app.controller->editingFavorite().isEmpty());
    app.controller->loadConnection(0);
    ZCHECK_EQ(opts->value(QStringLiteral("redirectPrinters")).toBool(), !printers);
    ZCHECK_EQ(opts->value(QStringLiteral("connectionType")).toInt(), 2);
    // Conexão fora da lista: nada é salvo sozinho.
    app.controller->newConnection();
    opts->setProperty("address", QStringLiteral("avulso"));
    settle(1200);
    ZCHECK_EQ(app.controller->connections()->totalCount(), 1);
}

// CON-01, mantido no redesenho: Esc fecha o editor e, sem editor, a janela;
// com um diálogo aberto, o Esc fica com ele.
ZTEST(esc_fecha_o_editor_e_depois_a_janela) {
    freshConfig();
    const Startup app({});
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    app.window->requestActivate();
    app.window->setProperty("showOptions", true);
    settle(100);
    QObject* help = app.window->findChild<QObject*>(QStringLiteral("helpDialog"));
    ZCHECK(help != nullptr);
    if (help == nullptr)
        return;
    QMetaObject::invokeMethod(help, "open");
    settle(200);
    QTest::keyClick(app.window, Qt::Key_Escape);
    settle(200);
    ZCHECK(!help->property("visible").toBool());
    ZCHECK(app.window->property("showOptions").toBool());
    ZCHECK(app.window->isVisible());
    QTest::keyClick(app.window, Qt::Key_Escape);
    settle(100);
    ZCHECK(!app.window->property("showOptions").toBool());
    ZCHECK(app.window->isVisible());
    QTest::keyClick(app.window, Qt::Key_Escape);
    settle(100);
    ZCHECK(!app.window->isVisible());
}

// "hoje às 14:05", "ontem" ou a data curta (INI-04).
ZTEST(lista_mostra_quando_foi_usada) {
    const QDateTime now(QDate(2026, 3, 10), QTime(15, 0));
    ZCHECK(ConnectionListModel::relativeTime(QDateTime(QDate(2026, 3, 10), QTime(9, 30)), now)
               .startsWith(QStringLiteral("hoje às ")));
    ZCHECK_EQ(ConnectionListModel::relativeTime(QDateTime(QDate(2026, 3, 9), QTime(23, 0)), now),
              QStringLiteral("ontem"));
    ZCHECK_EQ(ConnectionListModel::relativeTime(QDateTime(QDate(2026, 2, 1), QTime(8, 0)), now),
              QLocale().toString(QDate(2026, 2, 1), QLocale::ShortFormat));
    ZCHECK(ConnectionListModel::relativeTime(QDateTime(), now).isEmpty());
}

// Favoritas sem grupo, por grupo e recentes; o filtro procura em nome,
// endereço, usuário e grupo, sem diferença de maiúsculas.
ZTEST(lista_filtra_e_separa_secoes) {
    ConnectionListModel model;
    std::vector<ConnectionListModel::Item> items(3);
    items[0].favorite = true;
    items[0].name = QStringLiteral("Escritório");
    items[0].address = QStringLiteral("servidor01");
    items[1].favorite = true;
    items[1].name = QStringLiteral("Financeiro");
    items[1].group = QStringLiteral("Trabalho");
    items[1].address = QStringLiteral("10.0.0.20");
    items[1].username = QStringLiteral("CORP\\maria");
    items[2].name = QStringLiteral("laboratorio");
    items[2].address = QStringLiteral("laboratorio");
    model.setItems(items);
    ZCHECK_EQ(model.totalCount(), 3);
    ZCHECK_EQ(model.favoriteCount(), 2);
    const auto section = [&](int row) {
        return model.data(model.index(row), ConnectionListModel::SectionRole).toString();
    };
    ZCHECK_EQ(section(0), QStringLiteral("Favoritas"));
    ZCHECK_EQ(section(1), QStringLiteral("Trabalho"));
    ZCHECK_EQ(section(2), QStringLiteral("Recentes"));
    model.setFilter(QStringLiteral("MARIA"));
    ZCHECK_EQ(model.count(), 1);
    ZCHECK_EQ(model.singleMatch(), 0);
    ZCHECK_EQ(model.get(0).value(QStringLiteral("address")).toString(), QStringLiteral("10.0.0.20"));
    model.setFilter(QStringLiteral("trab"));
    ZCHECK_EQ(model.count(), 1);
    model.setFilter(QStringLiteral("o"));
    ZCHECK_EQ(model.count(), 3);
    ZCHECK_EQ(model.singleMatch(), -1);
    model.setFilter(QString());
    ZCHECK_EQ(model.count(), 3);
}

// Fica por último: vale para todos os casos acima.
ZTEST(nenhum_aviso_do_qml) {
    ZCHECK_EQ(gWarnings, 0);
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

    gPrevious = qInstallMessageHandler(handler);
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
    QGuiApplication::setOrganizationName(QStringLiteral("ZenorTest"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    gRoot = home.path();
    return ztest::runAll();
}
