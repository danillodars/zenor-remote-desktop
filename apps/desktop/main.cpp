#include "AppController.h"
#include "DesktopEnvironment.h"
#include "core/CommandLine.h"
#include "ssh/SshConnection.h"

#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QTranslator>
#include <QtQml/QQmlExtensionPlugin>

#include <chrono>
#include <cstdio>

Q_IMPORT_QML_PLUGIN(ZenorPlugin)

namespace {

// Interface em pt-BR (texto-fonte); demais idiomas usam a tradução en-US.
// A escolha das Preferências (PRD do redesenho, PRF-01) vale sobre o idioma
// do sistema.
void installTranslator(QGuiApplication& app) {
    const QString chosen = QSettings().value(QStringLiteral("ui/language")).toString();
    const bool portuguese =
        chosen.isEmpty() ? QLocale().language() == QLocale::Portuguese : chosen == QLatin1String("pt_BR");
    if (portuguese) {
        AppController::setActiveLanguage(QStringLiteral("pt_BR"));
        return;
    }
    auto* translator = new QTranslator(&app);
    if (translator->load(QStringLiteral(":/i18n/zenor_en_US.qm"))) {
        QGuiApplication::installTranslator(translator);
        AppController::setActiveLanguage(QStringLiteral("en_US"));
    }
}

// /l do mstsc: lista os monitores e os identificadores usados em
// "selectedmonitors".
void printMonitors() {
    std::printf("%s\n", QObject::tr("Monitores deste computador:").toLocal8Bit().constData());
    for (const auto& m : desktop::localMonitors()) {
        std::printf("  %u: %dx%d em (%d, %d)%s\n", m.id, m.geometry.width, m.geometry.height, m.geometry.x,
                    m.geometry.y, m.primary ? QObject::tr(" (principal)").toLocal8Bit().constData() : "");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
    QGuiApplication::setOrganizationName(QStringLiteral("Zenor"));
    QGuiApplication::setOrganizationDomain(QStringLiteral("zenor.com"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ZENOR_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("zenor-remote-desktop"));
    QGuiApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("zenor-remote-desktop")));
    installTranslator(app);

    // Opções do mstsc (/v:, /f, /edit...). O Qt já removeu as dele.
    std::vector<std::string> args;
    const QStringList arguments = QGuiApplication::arguments();
    for (int i = 1; i < arguments.size(); ++i)
        args.push_back(arguments[i].toStdString());
    const auto cli = zenor::core::parseCommandLine(args);
    if (cli.help) {
        std::printf("%s", zenor::core::commandLineUsage().c_str());
        return 0;
    }
    if (cli.listMonitors) {
        printMonitors();
        return 0;
    }
    for (const auto& e : cli.errors)
        std::fprintf(stderr, "zenor-remote-desktop: %s\n", e.c_str());
    AppController::setPendingCommandLine(cli);

    // Os componentes do Zenor (qml/components) se desenham sobre o estilo
    // Basic, igual em qualquer desktop (PRD do redesenho, VIS-02).
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    int result = 1;
    {
        QQmlApplicationEngine engine;
        engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Zenor/Main.qml")));
        if (!engine.rootObjects().isEmpty())
            result = QGuiApplication::exec();
    }
    // As threads das conexões SSH só avisam que pararam: espera por elas.
    zenor::ssh::SshConnection::shutdownAll(std::chrono::seconds(3));
    return result;
}
