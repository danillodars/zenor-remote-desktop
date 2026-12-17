// Teste de fumaça da interface: carrega a tela inicial (vazia e com
// conexões), cada seção do editor, cada diálogo e a janela de sessão (com
// uma conexão que falha de propósito), nos temas claro e escuro, na
// plataforma "offscreen". Falha com qualquer aviso do QML (propriedade
// inexistente, binding quebrado, erro de tipo...) e com contraste abaixo do
// mínimo nos pares de cores do tema (PRD do redesenho, ACE-03). Grava
// capturas de tela em <dir> para revisão visual.
//
// Uso: test_ui_smoke <dir-de-capturas> [en]
//   en: carrega a tradução en-US e exige que ela exista.
#include "AppController.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QTranslator>
#include <QVariantMap>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQml/qqml.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

Q_IMPORT_QML_PLUGIN(ZenorPlugin)

namespace {

int gWarnings = 0;
QtMessageHandler gPrevious = nullptr;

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

void settle(int ms = 120) {
    QTimer t;
    t.setSingleShot(true);
    QEventLoop loop;
    QObject::connect(&t, &QTimer::timeout, &loop, &QEventLoop::quit);
    t.start(ms);
    loop.exec();
}

void snap(QQuickWindow* w, const QString& dir, const QString& name) {
    settle();
    w->grabWindow().save(dir + "/" + name + ".png");
}

QQuickWindow* topWindowOtherThan(QQuickWindow* main) {
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        auto* qw = qobject_cast<QQuickWindow*>(w);
        if (qw != nullptr && qw != main && qw->isVisible())
            return qw;
    }
    return nullptr;
}

double luminance(const QColor& c) {
    const auto channel = [](double v) {
        return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
}

double contrast(const QColor& a, const QColor& b) {
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// Pares do tema: texto 4,5:1; contorno de controles e foco 3:1 (WCAG AA).
void checkContrast(QObject* theme, const char* mode) {
    struct Pair {
        const char* fg;
        const char* bg;
        double min;
    };
    const Pair pairs[] = {
        {"text", "background", 4.5},
        {"text", "surface", 4.5},
        {"text", "surfaceAlt", 4.5},
        {"text", "surfaceHover", 4.5},
        {"text", "selection", 4.5},
        {"text", "infoSurface", 4.5},
        {"text", "dangerSurface", 4.5},
        {"text", "warningSurface", 4.5},
        {"textMuted", "surface", 4.5},
        {"textMuted", "background", 4.5},
        {"textMuted", "surfaceAlt", 4.5},
        {"accent", "surface", 4.5},
        {"accent", "background", 4.5},
        {"accent", "infoSurface", 4.5},
        {"textOnAccent", "accent", 4.5},
        {"textOnAccent", "accentHover", 4.5},
        {"textOnAccent", "accentPressed", 4.5},
        {"danger", "surface", 4.5},
        {"danger", "dangerSurface", 4.5},
        {"warning", "surface", 4.5},
        {"warning", "warningSurface", 4.5},
        {"success", "surface", 4.5},
        {"success", "successSurface", 4.5},
        {"sessionText", "sessionBackground", 4.5},
        {"borderStrong", "surface", 3.0},
        {"borderStrong", "background", 3.0},
        {"focus", "surface", 3.0},
    };
    for (const auto& p : pairs) {
        const QColor fg = theme->property(p.fg).value<QColor>();
        const QColor bg = theme->property(p.bg).value<QColor>();
        if (!fg.isValid() || !bg.isValid()) {
            std::fprintf(stderr, "cor do tema inexistente: %s / %s\n", p.fg, p.bg);
            ++gWarnings;
            continue;
        }
        const double ratio = contrast(fg, bg);
        if (ratio < p.min) {
            std::fprintf(stderr, "contraste baixo no tema %s: %s sobre %s = %.2f (mínimo %.1f)\n", mode, p.fg,
                         p.bg, ratio, p.min);
            ++gWarnings;
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    // Configuração isolada: nada do usuário (favoritos, Default.rdp, cofre).
    QTemporaryDir home;
    qputenv("HOME", home.path().toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", (home.path() + "/config").toLocal8Bit());
    qputenv("XDG_DATA_HOME", (home.path() + "/data").toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (home.path() + "/cache").toLocal8Bit());
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); // sem cofre real

    gPrevious = qInstallMessageHandler(handler);
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
    QGuiApplication::setOrganizationName(QStringLiteral("ZenorTest"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("ui-snapshots");
    QDir().mkpath(dir);
    QTranslator translator;
    if (argc > 2 && QByteArray(argv[2]) == "en") {
        if (!translator.load(QStringLiteral(":/i18n/zenor_en_US.qm"))) {
            // 77: o ctest trata como pulado quando o build não tem lrelease
            // (SKIP_RETURN_CODE só é ligado nesse caso); senão, é falha.
            std::fprintf(stderr, "tradução en-US não embutida (lrelease, pacote qt6-l10n-tools)\n");
            return 77;
        }
        QGuiApplication::installTranslator(&translator);
    }

    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Zenor/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "Main.qml não carregou\n");
        return 1;
    }
    auto* main = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    auto* controller = engine.singletonInstance<AppController*>(qmlTypeId("Zenor", 1, 0, "AppController"));
    QObject* theme = qvariant_cast<QObject*>(main->property("theme"));
    if (controller == nullptr || theme == nullptr) {
        std::fprintf(stderr, "AppController ou Theme indisponível\n");
        return 1;
    }
    controller->setThemeMode(AppController::ThemeLight);
    main->resize(1100, 720);
    snap(main, dir, "01-inicio-vazio");
    checkContrast(theme, "claro");

    QObject* opts = qvariant_cast<QObject*>(main->property("opts"));
    opts->setProperty("address", QStringLiteral("servidor01:3390"));
    opts->setProperty("username", QStringLiteral("CORP\\maria"));
    snap(main, dir, "02-inicio-preenchido");

    // Conexões na lista: duas favoritas (uma num grupo).
    opts->setProperty("name", QStringLiteral("Servidor do escritório"));
    controller->saveFavorite();
    controller->newConnection();
    opts->setProperty("address", QStringLiteral("10.0.0.20"));
    opts->setProperty("username", QStringLiteral(".\\admin"));
    opts->setProperty("name", QStringLiteral("Financeiro"));
    opts->setProperty("group", QStringLiteral("Trabalho"));
    opts->setProperty("gatewayHost", QStringLiteral("gw.corp"));
    opts->setProperty("gatewayUsageMethod", 1);
    controller->saveFavorite();
    controller->newConnection();
    main->setProperty("showOptions", false);
    snap(main, dir, "03-inicio-com-conexoes");

    // Editor: cada seção, ao lado da lista.
    controller->loadConnection(0);
    main->setProperty("showOptions", true);
    QObject* editor = main->findChild<QObject*>(QStringLiteral("connectionEditor"));
    if (editor == nullptr) {
        std::fprintf(stderr, "editor não encontrado\n");
        return 1;
    }
    const char* sections[] = {"04-editor-basico",     "05-editor-tela",      "06-editor-recursos",
                              "07-editor-desempenho", "08-editor-seguranca", "09-editor-avancado"};
    for (int i = 0; i < 6; ++i) {
        editor->setProperty("currentSection", i);
        snap(main, dir, QString::fromLatin1(sections[i]));
    }
    if (QObject* search = main->findChild<QObject*>(QStringLiteral("optionSearch"))) {
        search->setProperty("text", QStringLiteral("cache"));
        snap(main, dir, "10-editor-busca");
        search->setProperty("text", QString());
    }
    // Janela estreita: o editor ocupa a janela.
    main->resize(600, 720);
    editor->setProperty("currentSection", 0);
    snap(main, dir, "11-editor-estreito");
    main->setProperty("showOptions", false);
    snap(main, dir, "12-inicio-estreito");
    main->resize(1100, 720);

    const auto openDialog = [&](const char* objectName, const QString& shot) {
        QObject* d = main->findChild<QObject*>(QString::fromLatin1(objectName));
        if (d == nullptr) {
            std::fprintf(stderr, "diálogo %s não encontrado\n", objectName);
            ++gWarnings;
            return;
        }
        QMetaObject::invokeMethod(d, "open");
        snap(main, dir, shot);
        QMetaObject::invokeMethod(d, "close");
        settle();
    };
    const auto openSections = [&](const char* objectName, const QString& prefix, int count) {
        QObject* d = main->findChild<QObject*>(QString::fromLatin1(objectName));
        if (d == nullptr) {
            std::fprintf(stderr, "diálogo %s não encontrado\n", objectName);
            ++gWarnings;
            return;
        }
        QMetaObject::invokeMethod(d, "open");
        for (int i = 0; i < count; ++i) {
            d->setProperty("currentSection", i);
            snap(main, dir, prefix + QString::number(i + 1));
        }
        QMetaObject::invokeMethod(d, "close");
        settle();
    };
    openSections("helpDialog", QStringLiteral("13-ajuda-"), 4);
    openSections("preferencesDialog", QStringLiteral("14-preferencias-"), 5);
    if (QObject* cred = main->findChild<QObject*>(QStringLiteral("credentialsDialog"))) {
        cred->setProperty("computer", QStringLiteral("servidor01"));
        cred->setProperty("username", QStringLiteral("CORP\\maria"));
    }
    openDialog("credentialsDialog", "15-dialogo-senha");
    if (QObject* review = main->findChild<QObject*>(QStringLiteral("reviewDialog"))) {
        QVariantMap drives{{"bit", 1},
                           {"label", QStringLiteral("Unidades")},
                           {"detail", QStringLiteral("Todas as unidades e volumes montados")}};
        QVariantMap clip{{"bit", 2}, {"label", QStringLiteral("Área de transferência")}};
        QVariantMap info{{"computer", QStringLiteral("srv.corp")},  {"gateway", QStringLiteral("gw.corp")},
                         {"file", QStringLiteral("app.rdp")},       {"signed", false},
                         {"resources", QVariantList{drives, clip}}, {"disablesServerAuth", true},
                         {"requestsLegacySecurity", false}};
        QMetaObject::invokeMethod(review, "load", Q_ARG(QVariant, QVariant(info)));
    }
    openDialog("reviewDialog", "16-aviso-arquivo-rdp");
    openDialog("remoteAppDialog", "17-aviso-remoteapp");

    // Tema escuro: mesmas telas principais e o contraste.
    controller->setThemeMode(AppController::ThemeDark);
    settle();
    checkContrast(theme, "escuro");
    snap(main, dir, "20-escuro-inicio");
    controller->loadConnection(0);
    main->setProperty("showOptions", true);
    editor->setProperty("currentSection", 2);
    snap(main, dir, "21-escuro-editor-recursos");
    openDialog("credentialsDialog", "22-escuro-dialogo-senha");
    openSections("preferencesDialog", QStringLiteral("23-escuro-preferencias-"), 1);
    controller->setThemeMode(AppController::ThemeLight);
    main->setProperty("showOptions", false);

    // Janela de sessão: conexão recusada de propósito (porta 9 local).
    controller->newConnection();
    opts->setProperty("address", QStringLiteral("127.0.0.1:9"));
    opts->setProperty("fullscreen", false);
    // Pelo caminho real: credenciais -> sessão.
    if (QObject* cred = main->findChild<QObject*>(QStringLiteral("credentialsDialog"))) {
        cred->setProperty("mode", QStringLiteral("computer"));
        cred->setProperty("username", QStringLiteral("teste"));
        cred->setProperty("password", QStringLiteral("x"));
        QMetaObject::invokeMethod(cred, "accept");
    }
    QQuickWindow* session = nullptr;
    for (int i = 0; i < 50 && session == nullptr; ++i) {
        settle(100);
        session = topWindowOtherThan(main);
    }
    if (session != nullptr) {
        settle(1500);
        snap(session, dir, "30-sessao-falhou");
        if (QObject* toggle = session->findChild<QObject*>(QStringLiteral("errorDetailsToggle"))) {
            toggle->setProperty("checked", true);
            snap(session, dir, "31-sessao-falhou-detalhes");
        }
        session->setProperty("closeConfirmed", true);
        session->close();
        settle(300);
        // A janela some, e a sessão só é liberada depois dela: nenhum
        // binding lê uma sessão destruída (seriam avisos "of null").
        if (topWindowOtherThan(main) != nullptr) {
            std::fprintf(stderr, "a janela de sessão continuou aberta depois de fechar\n");
            ++gWarnings;
        }
    } else {
        std::fprintf(stderr, "janela de sessão não abriu\n");
        ++gWarnings;
    }

    std::printf("%d aviso(s) do QML; capturas em %s\n", gWarnings, dir.toLocal8Bit().constData());
    return gWarnings == 0 ? 0 : 1;
}
