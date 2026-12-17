// As telas de SSH (PRD SSH) pelo caminho de quem usa: a janela principal, o
// editor, a janela de terminais, arquivos, túneis, grupo, chaves e
// importação, contra o sshd do OpenSSH sem privilégios. Falha com qualquer
// aviso do QML. Grava capturas de tela em <dir>.
//
// Uso: test_ui_ssh <dir> <sshd> <sftp-server> [caso]
// Sem sshd sai com 77 (pulado).
#include "ztest.h"

#include "AppController.h"
#include "ConnectionListModel.h"
#include "RemoteFiles.h"
#include "TerminalItem.h"
#include "TerminalSession.h"
#include "TerminalTabs.h"
#include "core/CommandLine.h"
#include "terminal/Terminal.h"

#include <QClipboard>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQml/qqml.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <functional>
#include <memory>

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

Q_IMPORT_QML_PLUGIN(ZenorPlugin)

// Como o ZCHECK, com o que se viu na hora da falha.
#define ZCHECK_MSG(cond, message)                                                                            \
    do {                                                                                                     \
        ++ztest::checks;                                                                                     \
        if (!(cond))                                                                                         \
            ztest::reportFailure(__FILE__, __LINE__, std::string(#cond) + ": " + std::string(message));      \
    } while (false)

namespace {

QString gShots;
QString gSshd;
QString gSftp;
QString gRoot; // pasta temporária deste teste
int gConfigs = 0;
int gWarnings = 0;
QtMessageHandler gPrevious = nullptr;

void handler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool qml = message.contains(QLatin1String(".qml:")) ||
                     (context.category != nullptr && QByteArray(context.category).startsWith("qt.qml"));
    if (type != QtDebugMsg && type != QtInfoMsg && qml) {
        ++gWarnings;
        std::fprintf(stderr, "AVISO QML [%s]: %s\n", ztest::currentCase, message.toLocal8Bit().constData());
    }
    if (gPrevious != nullptr)
        gPrevious(type, context, message);
}

void writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    (void)f.open(QIODevice::WriteOnly);
    f.write(content);
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

quint16 freePort() {
    QTcpServer s;
    s.listen(QHostAddress::LocalHost);
    return s.serverPort();
}

void run(const QString& program, const QStringList& arguments) {
    QProcess::execute(program, arguments);
}

// O servidor: pasta pessoal, tmux e chaves próprios, fora dos da pessoa.
struct Server {
    QString home;
    QProcess process;
    quint16 port = freePort();

    explicit Server(const QString& name) : home(gRoot + "/servidores/" + name) {
        QDir().mkpath(home + "/.ssh");
        const QString key = gRoot + "/servidores/" + name + "_host";
        if (!QFile::exists(key))
            run("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-f", key});
        QString environment;
        for (const char* v : {"PATH", "LD_LIBRARY_PATH"})
            if (qEnvironmentVariableIsSet(v))
                environment += QStringLiteral(" \"%1=%2\"").arg(QLatin1String(v), qEnvironmentVariable(v));
        writeFile(home + "/.bashrc", "PS1='$ '\n");
        QFile::copy(gRoot + "/cliente.pub", home + "/.ssh/authorized_keys");
        const QString config = key + ".conf";
        writeFile(
            config,
            QStringLiteral(
                "ListenAddress 127.0.0.1\nPort %1\nHostKey %2\nAuthorizedKeysFile %3/.ssh/authorized_keys\n"
                "PidFile none\nStrictModes no\nAcceptEnv LANG LC_*\nUsePAM no\nPasswordAuthentication no\n"
                "KbdInteractiveAuthentication no\nSubsystem sftp %4\n"
                "SetEnv \"HOME=%3\" \"TMUX_TMPDIR=%3\" \"SHELL=/bin/bash\" \"HISTFILE=/dev/null\"%5\n"
                "ForceCommand cd \"$HOME\"; if [ -n \"$SSH_ORIGINAL_COMMAND\" ]; then eval "
                "\"$SSH_ORIGINAL_COMMAND\"; else exec bash --norc --noprofile -i; fi\n")
                .arg(port)
                .arg(key, home, gSftp, environment)
                .toUtf8());
        process.setStandardErrorFile(gRoot + "/sshd.log", QIODevice::Append);
        process.start(gSshd, {"-D", "-e", "-f", config});
        process.waitForStarted();
        for (int i = 0; i < 100; ++i) {
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, port);
            if (s.waitForConnected(50))
                return;
            QTest::qWait(30);
        }
    }
    // Derruba as conexões abertas, como uma queda de rede.
    void dropConnections() const {
        run("bash",
            {"-c",
             QStringLiteral("for p in $(pgrep -P %1); do pkill -KILL -P $p; kill -KILL $p; done 2>/dev/null")
                 .arg(process.processId())});
    }
    void stop() {
        dropConnections();
        process.kill();
        process.waitForFinished();
    }
    ~Server() {
        run("bash",
            {"-c", QStringLiteral("TMUX_TMPDIR='%1' tmux -L zenor kill-server 2>/dev/null").arg(home)});
        stop();
    }
};

bool waitFor(const std::function<bool()>& f, int ms = 12000) {
    return QTest::qWaitFor(f, ms);
}

// Um Zenor novo: configuração vazia e a janela de verdade.
struct App {
    QString config = QStringLiteral("%1/app-%2").arg(gRoot).arg(++gConfigs);
    std::unique_ptr<QQmlApplicationEngine> engine;
    AppController* app = nullptr;
    SshController* ssh = nullptr;
    QQuickWindow* main = nullptr;

    explicit App(const zenor::core::CommandLineOptions& cli = {}, const QString& reuse = {}) {
        if (!reuse.isEmpty())
            config = reuse;
        // ~/.ssh/known_hosts e as chaves também são deste teste.
        qputenv("HOME", (config + "/home").toLocal8Bit());
        qputenv("XDG_CONFIG_HOME", (config + "/config").toLocal8Bit());
        qputenv("XDG_DATA_HOME", (config + "/data").toLocal8Bit());
        qputenv("XDG_CACHE_HOME", (config + "/cache").toLocal8Bit());
        qputenv("XDG_STATE_HOME", (config + "/state").toLocal8Bit());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, config + "/config");
        QDir().mkpath(config + "/home/.ssh");
        AppController::setPendingCommandLine(cli);
        engine = std::make_unique<QQmlApplicationEngine>();
        engine->load(QUrl(QStringLiteral("qrc:/qt/qml/Zenor/Main.qml")));
        main = qobject_cast<QQuickWindow*>(engine->rootObjects().value(0));
        app = engine->singletonInstance<AppController*>(qmlTypeId("Zenor", 1, 0, "AppController"));
        ssh = app->ssh();
        app->setThemeMode(AppController::ThemeLight);
        main->resize(1100, 720);
        QTest::qWait(60);
    }
    // As ferramentas e o editor só existem depois do primeiro uso (NFR-23).
    QObject* tool(const char* name) const {
        QMetaObject::invokeMethod(main, "sshTools");
        return main->findChild<QObject*>(QString::fromLatin1(name));
    }
    ~App() {
        for (auto* w : terminals())
            for (const auto& s : tabs(w)->sessions())
                s.value<TerminalSession*>()->close(true);
        waitFor([&] { return terminals().empty(); }, 5000);
        engine.reset();
        QTest::qWait(20);
        zenor::ssh::SshConnection::shutdownAll(std::chrono::seconds(3));
    }

    void save(const QString& name, quint16 port, QVariantMap extra = {}) {
        ssh->newConnection();
        auto* o = ssh->options();
        extra.insert({{"name", name},
                      {"host", "127.0.0.1"},
                      {"port", port},
                      {"username", qEnvironmentVariable("USER")},
                      {"identityFile", gRoot + "/cliente"},
                      {"useAgent", false}});
        for (auto it = extra.cbegin(); it != extra.cend(); ++it)
            o->insert(it.key(), it.value());
        const QString problem = ssh->save();
        ZCHECK_MSG(problem.isEmpty(), problem.toStdString());
    }
    // Como se a identidade já tivesse sido aceita.
    static void trust(const Server& s) {
        const QByteArray key = readFile(gRoot + "/servidores/" + QFileInfo(s.home).fileName() + "_host.pub");
        QFile f(qEnvironmentVariable("HOME") + "/.ssh/known_hosts");
        (void)f.open(QIODevice::Append);
        f.write(QStringLiteral("[127.0.0.1]:%1 ").arg(s.port).toUtf8() + key.split(' ').mid(0, 2).join(' ') +
                "\n");
    }

    [[nodiscard]] QList<QQuickWindow*> terminals() const {
        QList<QQuickWindow*> out;
        const auto all = QGuiApplication::allWindows();
        for (QWindow* w : all)
            if (auto* q = qobject_cast<QQuickWindow*>(w);
                q != nullptr && q != main && q->property("sidePanel").isValid())
                out << q;
        return out;
    }
    static TerminalTabs* tabs(QQuickWindow* w) { return qvariant_cast<TerminalTabs*>(w->property("tabs")); }

    void connectRow(const QString& name) {
        auto* model = app->connections();
        for (int i = 0; i < model->count(); ++i)
            if (model->get(i).value("name") == name) {
                QMetaObject::invokeMethod(main, "connectRow", Q_ARG(QVariant, i), Q_ARG(QVariant, false));
                return;
            }
        ZCHECK_MSG(false, "conexão ausente: " + name.toStdString());
    }
    // Abre e espera o terminal estar pronto.
    TerminalSession* open(const QString& name) {
        connectRow(name);
        if (!waitFor([&] {
                return !terminals().empty() && tabs(terminals().last())->current() != nullptr &&
                       tabs(terminals().last())->current()->connectionName() == name;
            }))
            return nullptr;
        auto* s = tabs(terminals().last())->current();
        waitFor([&] { return s->active() && (s->filesOnly() || qtext(s).contains("$")); });
        ZCHECK_MSG(s->active(), name.toStdString() + ": " + s->statusText().toStdString());
        return s;
    }
    static std::string text(TerminalSession* s) { return s->terminal().allText(); }
    static QString qtext(TerminalSession* s) { return QString::fromStdString(text(s)); }
};

QObject* find(QObject* root, const char* name) {
    if (auto* o = root->findChild<QObject*>(QString::fromLatin1(name)))
        return o;
    // O que vem de Repeater e ListView não é filho na árvore de QObject.
    std::function<QObject*(QQuickItem*)> walk = [&](QQuickItem* item) -> QObject* {
        if (item->objectName() == QLatin1String(name))
            return item;
        if (auto* o = item->findChild<QObject*>(QString::fromLatin1(name)))
            return o;
        const auto children = item->childItems();
        for (auto* c : children)
            if (auto* o = walk(c))
                return o;
        return nullptr;
    };
    auto* w = qobject_cast<QQuickWindow*>(root);
    return w != nullptr ? walk(w->contentItem()->parentItem() != nullptr ? w->contentItem()->parentItem()
                                                                         : w->contentItem())
           : qobject_cast<QQuickItem*>(root) != nullptr ? walk(qobject_cast<QQuickItem*>(root))
                                                        : nullptr;
}

bool opened(QObject* root, const char* dialog) {
    auto* d = find(root, dialog);
    return d != nullptr && d->property("opened").toBool();
}

void click(QObject* root, const char* name) {
    auto* b = find(root, name);
    ZCHECK_MSG(b != nullptr, std::string("botão ausente: ") + name);
    if (b == nullptr)
        return;
    ZCHECK_MSG(b->property("enabled").toBool(), std::string("botão desligado: ") + name);
    QMetaObject::invokeMethod(b, "clicked");
    QTest::qWait(30);
}

// Nenhum controle pode ficar por cima de outro do mesmo layout.
static void checkOverlaps(QQuickItem* item, const QString& shot) {
    if (!item->isVisible())
        return;
    const auto children = item->childItems();
    if (QByteArray(item->metaObject()->className()).contains("Layout"))
        for (int i = 0; i < children.size(); ++i)
            for (int j = i + 1; j < children.size(); ++j) {
                const auto* a = children[i];
                const auto* b = children[j];
                if (!a->isVisible() || !b->isVisible() || a->width() <= 0 || b->width() <= 0)
                    continue;
                const QRectF both = QRectF(a->position(), a->size()) & QRectF(b->position(), b->size());
                ZCHECK_MSG(both.width() <= 1 || both.height() <= 1,
                           (shot + ": " + a->metaObject()->className() + " [" +
                            a->property("text").toString() + "] x " + b->metaObject()->className() + " [" +
                            b->property("text").toString() + b->property("label").toString() + "]")
                               .toStdString());
            }
    for (auto* c : children)
        checkOverlaps(c, shot);
}

void snap(QQuickWindow* w, const char* name) {
    QTest::qWait(250);
    w->grabWindow().save(gShots + "/" + QLatin1String(name) + ".png");
    checkOverlaps(w->contentItem(), QLatin1String(name));
}

// Digita na janela, pelo mesmo caminho do teclado.
void type(QQuickWindow* w, const QString& text) {
    for (const QChar c : text)
        if (c == QLatin1Char('\n'))
            QTest::keyClick(w, Qt::Key_Return);
        else
            QTest::sendKeyEvent(QTest::Click, w, Qt::Key_unknown, QString(c), Qt::NoModifier);
}

void focusWindow(QQuickWindow* w) {
    w->requestActivate();
    waitFor([&] { return w->isActive(); }, 2000);
    QMetaObject::invokeMethod(w, "focusCurrent");
    QTest::qWait(20);
}

int rowOf(RemoteFiles* f, const QString& name) {
    for (int i = 0; i < f->count(); ++i)
        if (f->get(i).value("name") == name)
            return i;
    return -1;
}

} // namespace

ZTEST(editor_e_dialogos) {
    App a;
    a.save("Banco de dados", 22, {{"group", "Clientes/Norte"}, {"production", true}, {"color", "#1e88e5"}});
    a.save("Site", 2222, {{"group", "Clientes/Norte"}, {"jumps", QStringList{"Banco de dados"}}});
    a.save("Roteador", 22, {{"legacyAlgorithms", true}, {"proxyKind", 1}, {"proxyHost", "proxy"}});
    a.app->options()->setProperty("address", "servidor01");
    a.app->options()->setProperty("name", "Servidor do escritório");
    a.app->saveFavorite();
    a.app->newConnection();
    QTest::qWait(50);
    auto* model = a.app->connections();
    ZCHECK_EQ(model->count(), 4);
    ZCHECK(model->hasBothProtocols());
    // Cabeçalhos: cada grupo com o próprio nome, mesmo reaproveitados.
    QStringList headings;
    QTest::qWait(100);
    const auto items =
        find(a.main, "connectionList")->property("contentItem").value<QQuickItem*>()->childItems();
    for (auto* i : items)
        if (i->property("heading").isValid() && i->isVisible())
            headings << i->property("heading").toString();
    headings.sort();
    ZCHECK_MSG(headings == QStringList({"Clientes › Norte", "Favoritas"}), headings.join("|").toStdString());
    snap(a.main, "01-inicio");
    model->setProtocol("ssh");
    ZCHECK_EQ(model->count(), 3);
    model->setProtocol({});

    // Editor: cada seção, com a conexão que usa mais opções.
    for (int i = 0; i < model->count(); ++i)
        if (model->get(i).value("name") == "Roteador")
            QMetaObject::invokeMethod(a.main, "editRow", Q_ARG(QVariant, i));
    auto* editor = find(a.main, "sshEditor");
    ZCHECK(editor != nullptr && editor->property("visible").toBool());
    for (int i = 0; i < 6; ++i) {
        editor->setProperty("currentSection", i);
        snap(a.main, qPrintable(QStringLiteral("02-editor-%1").arg(i + 1)));
    }
    // Busca pelo nome do MobaXterm (LST-03).
    if (auto* search = find(a.main, "sshOptionSearch")) {
        search->setProperty("text", "adapt locales");
        QTest::qWait(30);
        ZCHECK_EQ(find(a.main, "sshOptionSearchResults")->property("count").toInt(), 1);
        search->setProperty("text", "");
    }
    // Mudar uma opção grava sozinho.
    a.ssh->options()->setProperty("compression", true);
    ZCHECK(waitFor(
        [&] {
            QDirIterator it(a.config + "/config", {"*.conf"}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                if (readFile(it.next()).contains("compression"))
                    return true;
            return false;
        },
        4000));
    a.main->setProperty("showOptions", false);

    // "ssh usuario@servidor" no campo é SSH; um endereço comum, não.
    ZCHECK(a.ssh->isSsh("ssh maria@srv"));
    ZCHECK(a.ssh->isSsh("ssh://maria@srv:2200"));
    ZCHECK(!a.ssh->isSsh("servidor01"));

    const auto dialog = [&](const char* name, const char* shot) {
        auto* d = find(a.main, name);
        ZCHECK_MSG(d != nullptr, name);
        if (d == nullptr)
            return;
        QMetaObject::invokeMethod(d, "open");
        snap(a.main, shot);
        QMetaObject::invokeMethod(d, "close");
        QTest::qWait(30);
    };
    ZCHECK(a.main->findChild<QObject*>("tunnelsDialog") == nullptr); // NFR-23
    ZCHECK(a.tool("tunnelsDialog") != nullptr);
    dialog("tunnelsDialog", "03-tuneis");
    auto* prefs = find(a.main, "preferencesDialog");
    prefs->setProperty("currentSection", 4);
    dialog("preferencesDialog", "04-preferencias-terminal");
    a.app->setThemeMode(AppController::ThemeDark);
    snap(a.main, "05-inicio-escuro");
    dialog("preferencesDialog", "05-preferencias-escuro");
    a.app->setThemeMode(AppController::ThemeLight);

    // Endereço inválido e link com mais do que o endereço.
    ZCHECK(!a.ssh->prepare("ssh://srv/;rm", true).value("ok").toBool());
    ZCHECK(a.ssh->prepare("ssh://maria@srv", true).value("confirm").toBool());
}

ZTEST(primeira_conexao_digitar_e_fechar) {
    App a;
    Server s("um");
    a.save("um", s.port);
    a.connectRow("um");
    ZCHECK(waitFor([&] { return !a.terminals().empty(); }));
    auto* w = a.terminals().first();
    w->resize(1000, 640);
    ZCHECK(waitFor([&] { return opened(w, "sshPromptDialog"); }));
    snap(w, "10-identidade");
    const QString print = find(w, "hostKeyFingerprint")->property("text").toString();
    ZCHECK(print.startsWith("SHA256:"));
    click(w, "hostKeySave");
    auto* tabs = App::tabs(w);
    auto* t = tabs->current();
    ZCHECK(waitFor([&] { return t->active() && App::text(t).find_first_of("$#") != std::string::npos; }));
    ZCHECK(readFile(a.config + "/home/.ssh/known_hosts").contains("[127.0.0.1]:"));
    // O campo da tela inicial não se preenche sozinho com o endereço novo.
    ZCHECK_EQ(a.app->options()->value("address").toString().toStdString(), "");

    focusWindow(w);
    type(w, "echo $((40+2))x\n");
    ZCHECK(waitFor([&] { return App::text(t).find("42x") != std::string::npos; }));
    snap(w, "11-terminal");
    // Ctrl+C num teclado cirílico: a tecla é C, mas o texto é outra letra.
    type(w, "sleep 60\n");
    QTest::qWait(200);
    QTest::sendKeyEvent(QTest::Click, w, Qt::Key_C, QStringLiteral("с"), Qt::ControlModifier);
    type(w, "echo $((40+3))y\n");
    ZCHECK(waitFor([&] { return App::qtext(t).contains("\n43y"); }, 5000));

    // Busca no histórico.
    QTest::keyClick(w, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::qWait(50);
    auto* field = find(w, "terminalSearchField");
    ZCHECK(field != nullptr && field->property("visible").toBool());
    type(w, "42x");
    auto* item = qobject_cast<TerminalItem*>(find(w, "terminalItem"));
    ZCHECK(waitFor([&] { return item->searchState() == "found"; }));
    snap(w, "12-busca");
    QTest::keyClick(w, Qt::Key_Escape);

    // Colar várias linhas pergunta antes; cancelar não envia nada.
    QGuiApplication::clipboard()->setText("echo linha-um\necho linha-dois\n");
    focusWindow(w);
    QTest::keyClick(w, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    ZCHECK(waitFor([&] { return opened(w, "pasteDialog"); }, 3000));
    ZCHECK(find(w, "pasteDialog")->property("title").toString().contains("2 linhas"));
    snap(w, "13-colar");
    QMetaObject::invokeMethod(find(w, "pasteDialog"), "close");
    QTest::qWait(150);
    ZCHECK(App::text(t).find("linha-um") == std::string::npos);
    focusWindow(w);
    QTest::keyClick(w, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    ZCHECK(waitFor([&] { return opened(w, "pasteDialog"); }, 3000));
    click(w, "confirmPaste");
    // O bash espera o Enter: a colagem chega marcada como colagem.
    ZCHECK(waitFor([&] { return App::qtext(t).contains("echo linha-dois"); }));
    focusWindow(w);
    type(w, "\n");
    ZCHECK(waitFor([&] { return App::qtext(t).count("linha-dois") >= 2; }));

    // Duplicar, dividir, renomear, separar e juntar.
    focusWindow(w);
    QTest::keyClick(w, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    ZCHECK(waitFor([&] { return tabs->count() == 2 && tabs->current() != t && tabs->current()->active(); }));
    auto* second = tabs->current();
    tabs->setLayout(TerminalTabs::SideBySide);
    second->setName("segunda");
    snap(w, "14-dividida");
    QMetaObject::invokeMethod(w, "detachRequested", Q_ARG(TerminalSession*, second));
    ZCHECK(waitFor([&] { return a.terminals().size() == 2; }));
    ZCHECK_EQ(tabs->count(), 1);
    auto* other = a.terminals().first() == w ? a.terminals().last() : a.terminals().first();
    ZCHECK(second->active());
    QMetaObject::invokeMethod(other, "joinRequested", Q_ARG(TerminalSession*, second));
    ZCHECK(waitFor([&] { return a.terminals().size() == 1 && tabs->count() == 2; }));
    ZCHECK(second->active());

    // Fechar a janela: uma pergunta só, com as duas sessões.
    w->close();
    ZCHECK(waitFor([&] { return opened(w, "closeSessionsDialog"); }, 3000));
    snap(w, "15-fechar");
    click(w, "confirmCloseSessions");
    ZCHECK(waitFor([&] { return a.terminals().empty(); }));
}

ZTEST(identidade_trocada_nao_conecta_por_padrao) {
    App a;
    Server s("troca");
    a.save("troca", s.port);
    // Outra chave guardada para o mesmo endereço.
    run("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-f", a.config + "/outra"});
    const auto parts = readFile(a.config + "/outra.pub").split(' ');
    writeFile(a.config + "/home/.ssh/known_hosts",
              QStringLiteral("[127.0.0.1]:%1 ").arg(s.port).toUtf8() + parts.mid(0, 2).join(' ') + "\n");
    a.connectRow("troca");
    ZCHECK(
        waitFor([&] { return !a.terminals().empty() && opened(a.terminals().first(), "sshPromptDialog"); }));
    auto* w = a.terminals().first();
    snap(w, "20-identidade-trocada");
    ZCHECK(!find(w, "hostKeySave")->property("enabled").toBool());
    ZCHECK(find(w, "sshPromptCancel")->property("activeFocus").toBool());
    QTest::keyClick(w, Qt::Key_Return); // o Enter fica no "Não conectar"
    auto* t = App::tabs(w)->current();
    ZCHECK(waitFor([&] { return t->status() == "lost"; }));
    snap(w, "21-nao-conectou");
}

ZTEST(queda_e_retomada_com_tmux) {
    App a;
    Server s("persiste");
    App::trust(s);
    a.save("persiste", s.port, {{"persistentSession", true}, {"autoReconnect", true}});
    auto* t = a.open("persiste");
    if (t == nullptr)
        return;
    auto* w = a.terminals().first();
    ZCHECK(waitFor([&] { return t->persistent(); }));
    focusWindow(w);
    type(w, "MARCA=viva-$((1+1))\n");
    QTest::qWait(300);
    s.dropConnections();
    ZCHECK(waitFor([&] { return !t->active(); }));
    ZCHECK(waitFor([&] { return t->active(); }, 20000));
    QTest::qWait(500);
    focusWindow(w);
    type(w, "echo achei-$MARCA\n");
    ZCHECK_MSG(waitFor([&] { return App::text(t).find("achei-viva-2") != std::string::npos; }), App::text(t));
    // Deixar rodando e voltar.
    QMetaObject::invokeMethod(w, "requestClose", Q_ARG(QVariant, QVariantList{QVariant::fromValue(t)}),
                              Q_ARG(QVariant, true));
    ZCHECK(waitFor([&] { return opened(w, "closeSessionsDialog"); }, 3000));
    snap(w, "30-deixar-rodando");
    click(w, "keepOnServer");
    ZCHECK(waitFor([&] { return a.terminals().empty(); }));
    a.connectRow("persiste");
    ZCHECK(
        waitFor([&] { return !a.terminals().empty() && opened(a.terminals().first(), "persistentDialog"); }));
    w = a.terminals().first();
    t = App::tabs(w)->current();
    snap(w, "31-voltar");
    const auto choices = find(w, "persistentDialog")->property("choices").toList();
    ZCHECK_EQ(choices.size(), 1);
    QMetaObject::invokeMethod(find(w, "persistentDialog"), "choose",
                              Q_ARG(QVariant, choices.value(0).toMap().value("id")));
    ZCHECK(waitFor([&] { return App::text(t).find_first_of("$#") != std::string::npos; }));
    QTest::qWait(400);
    focusWindow(w);
    type(w, "echo de-novo-$MARCA\n");
    ZCHECK_MSG(waitFor([&] { return App::text(t).find("de-novo-viva-2") != std::string::npos; }),
               App::text(t));
    // Encerrar no servidor não deixa nada.
    t->close(true);
    ZCHECK(waitFor([&] { return a.terminals().empty(); }));
    QProcess p;
    p.start("bash", {"-c", "TMUX_TMPDIR='" + s.home + "' tmux -L zenor ls 2>/dev/null | wc -l"});
    p.waitForFinished();
    ZCHECK_EQ(p.readAllStandardOutput().trimmed().toStdString(), "0");
}

ZTEST(varios_terminais_producao_macro_e_comando) {
    App a;
    Server s("varios");
    App::trust(s);
    a.save("teste", s.port, {{"filesPanel", false}});
    a.save("loja", s.port, {{"production", true}, {"filesPanel", false}});
    auto* one = a.open("teste");
    auto* two = a.open("loja");
    if (one == nullptr || two == nullptr)
        return;
    auto* w = a.terminals().first();
    auto* tabs = App::tabs(w);
    ZCHECK_EQ(tabs->count(), 2);
    tabs->setLayout(TerminalTabs::Stacked);
    ZCHECK(!tabs->multiExec());
    // Ligar com produção no meio pede confirmação que a nomeia (LST-11).
    click(w, "multiExecButton");
    ZCHECK(waitFor([&] { return opened(w, "productionDialog"); }, 3000));
    ZCHECK(!tabs->multiExec());
    ZCHECK(find(w, "productionDialog")->property("title").toString().contains("loja"));
    snap(w, "40-producao");
    click(w, "confirmProduction");
    ZCHECK(tabs->multiExec());
    ZCHECK_EQ(tabs->participants(), 2);
    focusWindow(w);
    type(w, "echo nos-$((1+1))\n");
    ZCHECK(waitFor([&] { return App::qtext(one).contains("nos-2") && App::qtext(two).contains("nos-2"); }));
    snap(w, "41-varios");
    // Uma linha só também pergunta quando há produção? Não: só mais de uma.
    tabs->setMultiExec(false);

    // Macro: gravar, guardar e repetir.
    tabs->activate(0);
    focusWindow(w);
    tabs->startRecording();
    type(w, "echo macro-$((3+4))\n");
    const QString recorded = tabs->stopRecording();
    ZCHECK_EQ(recorded.toStdString(), "echo macro-$((3+4))<Enter>");
    ZCHECK(
        a.ssh->saveMacro({}, {{"name", "sete"}, {"text", recorded}, {"shortcut", "Ctrl+Alt+1"}}).isEmpty());
    ZCHECK(waitFor([&] { return App::qtext(one).count("macro-7") == 1; }));
    focusWindow(w);
    QTest::keyClick(w, Qt::Key_1, Qt::ControlModifier | Qt::AltModifier);
    ZCHECK(waitFor([&] { return App::qtext(one).count("macro-7") == 2; }));

    // Comando salvo com campo: entra sem executar e com o valor protegido.
    ZCHECK(a.ssh->saveCommand({}, {{"name", "dizer"}, {"command", "echo {texto=oi}"}}).isEmpty());
    focusWindow(w);
    QTest::keyClick(w, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    ZCHECK(waitFor([&] { return opened(w, "commandPalette"); }, 3000));
    type(w, "diz\n");
    QTest::qWait(150);
    snap(w, "42-comando");
    auto* field = find(w, "commandField0");
    ZCHECK(field != nullptr);
    QTest::keyClick(w, Qt::Key_A, Qt::ControlModifier);
    type(w, "a; touch invadido");
    ZCHECK_EQ(find(w, "commandReady")->property("text").toString().toStdString(), "echo 'a; touch invadido'");
    click(w, "commandInsert");
    ZCHECK(waitFor([&] { return App::qtext(one).contains("echo 'a; touch invadido'"); }));
    QTest::qWait(150);
    ZCHECK(!QFile::exists(s.home + "/invadido"));
    focusWindow(w);
    type(w, "\n");
    QTest::qWait(300);
    ZCHECK(!QFile::exists(s.home + "/invadido"));
    ZCHECK(App::qtext(one).contains("\na; touch invadido"));
}

ZTEST(arquivos) {
    App a;
    Server s("arquivos");
    App::trust(s);
    const QString folder = s.home + "/pasta";
    writeFile(folder + "/leia.txt", "remoto\n");
    writeFile(folder + "/nome com 'aspas' e espaço.txt", "x");
    writeFile(folder + "/sub/dentro.txt", "dentro\n");
    a.save("arquivos", s.port);
    auto* t = a.open("arquivos");
    if (t == nullptr)
        return;
    auto* w = a.terminals().first();
    ZCHECK_EQ(w->property("sidePanel").toString().toStdString(), "files"); // abre sozinho (ARQ-01)
    auto* f = t->files();
    ZCHECK(waitFor([&] { return f->available(); }));
    f->open(folder);
    ZCHECK(waitFor([&] { return f->path() == folder && f->count() == 3; }));
    snap(w, "50-arquivos");

    // Enviar, com conflito perguntado na tela.
    const QString local = a.config + "/leia.txt";
    writeFile(local, "local\n");
    f->upload({QUrl::fromLocalFile(local)});
    ZCHECK(waitFor([&] { return opened(w, "conflictDialog"); }));
    snap(w, "51-conflito");
    click(w, "conflictReplace");
    ZCHECK(waitFor([&] { return readFile(folder + "/leia.txt") == "local\n"; }));
    // Baixar uma pasta inteira.
    ZCHECK(waitFor([&] { return rowOf(f, "sub") >= 0 && !f->loading(); }));
    QDir().mkpath(a.config + "/baixados");
    f->download({rowOf(f, "sub"), rowOf(f, "nome com 'aspas' e espaço.txt")},
                QUrl::fromLocalFile(a.config + "/baixados"));
    ZCHECK(waitFor([&] {
        return readFile(a.config + "/baixados/sub/dentro.txt") == "dentro\n" &&
               QFile::exists(a.config + "/baixados/nome com 'aspas' e espaço.txt");
    }));
    // Operações.
    f->makeFolder("nova");
    ZCHECK(waitFor([&] { return QDir(folder + "/nova").exists() && rowOf(f, "nova") >= 0; }));
    f->rename(rowOf(f, "nova"), "renomeada");
    ZCHECK(waitFor([&] { return QDir(folder + "/renomeada").exists() && rowOf(f, "renomeada") >= 0; }));
    f->changeMode(rowOf(f, "leia.txt"), "600");
    ZCHECK(waitFor([&] {
        return QFile::permissions(folder + "/leia.txt") ==
               (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
    }));
    // Apagar pergunta antes.
    auto* panel = find(w, "filesPanel");
    QMetaObject::invokeMethod(panel, "selectOnly", Q_ARG(QVariant, rowOf(f, "renomeada")));
    QMetaObject::invokeMethod(panel, "askRemove");
    ZCHECK(waitFor([&] { return opened(w, "remoteRemoveDialog"); }, 3000));
    ZCHECK(QDir(folder + "/renomeada").exists());
    snap(w, "52-apagar");
    click(w, "confirmRemoteRemove");
    ZCHECK(waitFor([&] { return !QDir(folder + "/renomeada").exists(); }));
    snap(w, "53-transferencias");

    // Túneis e portas no mesmo painel, e o monitor.
    w->setProperty("sidePanel", "tunnels");
    t->refreshPorts();
    ZCHECK(waitFor([&] { return !t->ports().isEmpty() || !t->portsMessage().isEmpty(); }));
    int own = -1;
    const auto ports = t->ports();
    for (int i = 0; i < ports.size(); ++i)
        if (ports[i].toMap().value("port").toInt() == s.port)
            own = i;
    ZCHECK(own >= 0);
    if (own >= 0) {
        t->createPortTunnel(own);
        ZCHECK(waitFor([&] {
            return t->tunnels().size() == 1 && t->tunnels().first().toMap().value("active").toBool();
        }));
        QTcpSocket c;
        c.connectToHost(QHostAddress::LocalHost,
                        static_cast<quint16>(t->tunnels().first().toMap().value("port").toInt()));
        ZCHECK(waitFor([&] { return c.bytesAvailable() > 4; }));
        ZCHECK(c.readAll().startsWith("SSH-"));
    }
    t->setMonitorEnabled(true);
    ZCHECK(waitFor([&] { return t->monitor().contains("cpu"); }, 15000));
    snap(w, "54-tuneis-e-monitor");
    // Gravação só do dono (TER-11).
    ZCHECK(t->startLogging(a.config + "/gravado"));
    focusWindow(w);
    type(w, "echo gravou\n");
    ZCHECK(waitFor([&] { return readFile(t->logFile()).contains("gravou"); }));
    ZCHECK((QFile::permissions(t->logFile()) & (QFile::ReadOther | QFile::ReadGroup)) == 0);
    snap(w, "55-gravando");
}

ZTEST(so_arquivos_sem_terminal) {
    App a;
    Server s("sftp");
    App::trust(s);
    writeFile(s.home + "/pasta/a.txt", "a");
    a.save("sftp", s.port, {{"filesOnly", true}});
    auto* t = a.open("sftp");
    if (t == nullptr)
        return;
    t->files()->open(s.home + "/pasta");
    ZCHECK(waitFor([&] { return t->files()->path().endsWith("/pasta") && t->files()->count() == 1; }));
    snap(a.terminals().first(), "56-so-arquivos");
}

ZTEST(grupo_com_falha_identidade_trocada_e_sem_resposta) {
    App a;
    Server good("g1");
    Server alike("g2");
    Server fails("g3");
    Server swapped("g4");
    for (auto* s : {&good, &alike, &fails})
        App::trust(*s);
    QFile hosts(a.config + "/home/.ssh/known_hosts");
    (void)hosts.open(QIODevice::Append);
    hosts.write(QStringLiteral("[127.0.0.1]:%1 ").arg(swapped.port).toUtf8() +
                readFile(gRoot + "/servidores/g1_host.pub").split(' ').mid(0, 2).join(' ') + "\n");
    hosts.close();
    QTcpServer silent; // aceita e não responde
    silent.listen(QHostAddress::LocalHost);
    a.save("bom", good.port, {{"group", "Lojas/Sul"}});
    a.save("igual", alike.port, {{"group", "Lojas"}});
    a.save("falha", fails.port, {{"group", "Lojas"}, {"production", true}});
    a.save("trocado", swapped.port, {{"group", "Lojas"}});
    a.save("mudo", silent.serverPort(), {{"group", "Lojas"}});
    writeFile(fails.home + "/quebra", "");
    ZCHECK_EQ(a.ssh->groupMembers("Lojas").size(), 5);
    QMetaObject::invokeMethod(a.tool("groupRunDialog"), "start", Q_ARG(QVariant, "Lojas"));
    find(a.tool("groupRunDialog"), "groupCommand")
        ->setProperty("text", "test ! -e quebra && echo igual || exit 3");
    snap(a.main, "60-grupo");
    click(a.main, "groupContinue");
    snap(a.main, "61-grupo-confirmar");
    // O tempo máximo da tela é de 30 s ou mais: aqui, pela mesma fila, 4 s.
    auto* r = a.ssh->runner();
    r->run(a.ssh->groupMembers("Lojas"), "test ! -e quebra && echo igual || exit 3", 10, 4);
    a.tool("groupRunDialog")->setProperty("stage", "results");
    ZCHECK(waitFor([&] { return !r->running(); }, 30000));
    std::map<std::string, std::string> states;
    for (int i = 0; i < r->rowCount(); ++i) {
        const auto idx = r->index(i);
        const auto names = r->roleNames();
        states[r->data(idx, names.key("name")).toString().toStdString()] =
            r->data(idx, names.key("state")).toString().toStdString();
    }
    ZCHECK_EQ(states["bom"], "ok");
    ZCHECK_EQ(states["igual"], "ok");
    ZCHECK_EQ(states["falha"], "failed");
    ZCHECK_EQ(states["trocado"], "unreachable");
    ZCHECK_MSG(states["mudo"] == "timeout" || states["mudo"] == "unreachable", states["mudo"]);
    ZCHECK_EQ(r->failed(), 3);
    snap(a.main, "62-grupo-resultado");
    // A identidade trocada não foi aceita em lote.
    ZCHECK(!readFile(a.config + "/home/.ssh/known_hosts")
                .contains(readFile(gRoot + "/servidores/g4_host.pub").split(' ').value(1)));
    // Repetir só nos que falharam.
    QFile::remove(fails.home + "/quebra");
    r->retryFailed();
    ZCHECK(waitFor([&] { return !r->running(); }, 30000));
    ZCHECK_EQ(r->failed(), 2);
    QMetaObject::invokeMethod(a.tool("groupRunDialog"), "close");
}

ZTEST(tuneis_salvos) {
    App a;
    Server s("tunel");
    App::trust(s);
    a.save("tunel", s.port);
    auto* d = a.tool("tunnelsDialog");
    QMetaObject::invokeMethod(d, "open");
    QMetaObject::invokeMethod(d, "edit", Q_ARG(QVariant, -1));
    snap(a.main, "70-tunel-novo");
    const quint16 port = freePort();
    auto* m = a.ssh->tunnels();
    auto values = m->get(-1);
    values.insert({{"name", "eco"},
                   {"connection", "tunel"},
                   {"kind", 0},
                   {"listenPort", port},
                   {"targetHost", "127.0.0.1"},
                   {"targetPort", s.port}});
    ZCHECK_EQ(m->save(-1, values).toStdString(), "");
    d->setProperty("row", -2);
    m->start(0);
    ZCHECK(waitFor([&] { return m->activeCount() == 1; }));
    QTcpSocket c;
    c.connectToHost(QHostAddress::LocalHost, port);
    ZCHECK(waitFor([&] { return c.bytesAvailable() > 4; }));
    snap(a.main, "71-tunel-ativo");
    // A conexão cai: religa sozinho.
    s.dropConnections();
    ZCHECK(waitFor([&] { return m->activeCount() == 0; }));
    ZCHECK(waitFor([&] { return m->activeCount() == 1; }, 20000));
    m->stop(0);
    ZCHECK(waitFor([&] { return m->activeCount() == 0; }));
    QMetaObject::invokeMethod(d, "close");
}

// O diálogo da pergunta nasce com ela: nenhuma ferramenta foi aberta antes.
ZTEST(tunel_com_servidor_desconhecido_pergunta) {
    App a;
    Server s("tunel2");
    a.save("novo", s.port);
    auto* m = a.ssh->tunnels();
    auto values = m->get(-1);
    values.insert({{"name", "eco"},
                   {"connection", "novo"},
                   {"kind", 0},
                   {"listenPort", freePort()},
                   {"targetHost", "127.0.0.1"},
                   {"targetPort", s.port}});
    ZCHECK_EQ(m->save(-1, values).toStdString(), "");
    ZCHECK(a.main->findChild<QObject*>("tunnelPrompt") == nullptr);
    m->start(0);
    ZCHECK(waitFor([&] { return opened(a.main, "tunnelPrompt"); }));
    ZCHECK_EQ(m->activeCount(), 0);
    click(a.main->findChild<QObject*>("tunnelPrompt"), "hostKeySave");
    ZCHECK(waitFor([&] { return m->activeCount() == 1; }));
    ZCHECK(waitFor([&] { return !opened(a.main, "tunnelPrompt"); }));
    m->stop(0);
    ZCHECK(waitFor([&] { return m->activeCount() == 0; }));
}

ZTEST(chaves_instalar_e_importar) {
    App a;
    Server s("chave");
    App::trust(s);
    a.save("chave", s.port);
    auto* t = a.open("chave");
    if (t == nullptr)
        return;
    auto* d = a.tool("keysDialog");
    QMetaObject::invokeMethod(a.main, "sshTool", Q_ARG(QVariant, "keys"));
    d->setProperty("stage", "new");
    snap(a.main, "80-criar-chave");
    QString made;
    QString problem;
    QObject::connect(a.ssh, &SshController::keyReady, a.main, [&](const QString& f, const QString& p) {
        made = f;
        problem = p;
    });
    a.ssh->generateKey("id_ed25519", 0, "frase-secreta", "teste");
    ZCHECK(waitFor([&] { return !made.isEmpty() || !problem.isEmpty(); }, 20000));
    ZCHECK_EQ(problem.toStdString(), "");
    ZCHECK(QFile::permissions(made) ==
           (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
    ZCHECK_EQ(a.ssh->keys().size(), 1);
    d->setProperty("stage", "keys");
    snap(a.main, "81-chaves");
    // A chave vai para a pasta do servidor deste teste, nunca a da pessoa.
    QString stage;
    QObject::connect(a.ssh, &SshController::installProgress, a.main,
                     [&](const QString& st, const QString& m) {
                         stage = st;
                         problem = m;
                     });
    a.ssh->installKey(t, made);
    // Conferir a entrada pede a frase da chave nova.
    ZCHECK(waitFor(
        [&] {
            return stage == "done" || stage == "failed" || opened(a.main, "testPrompt") ||
                   (a.ssh->testLink() && a.ssh->testLink()->hasPrompt());
        },
        20000));
    if (a.ssh->testLink() != nullptr && a.ssh->testLink()->hasPrompt()) {
        snap(a.main, "82-frase");
        a.ssh->testLink()->answerAuth({"frase-secreta"}, false);
    }
    ZCHECK_MSG(waitFor([&] { return stage == "done" || stage == "failed"; }, 20000) && stage == "done",
               stage.toStdString() + " " + problem.toStdString());
    ZCHECK(readFile(s.home + "/.ssh/authorized_keys").count('\n') == 2);
    QMetaObject::invokeMethod(d, "close");

    // Importar: o MobaXterm e o ~/.ssh/config, com a prévia.
    const QString file = a.config + "/sessoes.mxtsessions";
    writeFile(file,
              "[Bookmarks]\r\nSubRep=\r\nImgNum=42\r\n[Bookmarks_1]\r\nSubRep=Lojas\\Sul\r\nImgNum=41\r\n"
              "caixa=#109#0%10.0.0.5%22%maria%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10%0%0%-1%15%"
              "236,236,236%30,30,30%180,180,192%0%-1%0%%xterm%-1%0#0# #-1\r\n"
              "antigo=#98#1%10.0.0.9%23%%%2#MobaFont%10#0# #-1\r\n");
    auto* import = a.tool("importDialog");
    QMetaObject::invokeMethod(import, "start");
    snap(a.main, "83-importar");
    const auto result = a.ssh->previewImport(QUrl::fromLocalFile(file));
    QMetaObject::invokeMethod(import, "show", Q_ARG(QVariant, result));
    snap(a.main, "84-importar-previa");
    ZCHECK_EQ(result.value("items").toList().size(), 2);
    click(a.main, "importConfirm");
    ZCHECK(a.ssh->groupMembers("Lojas").contains("caixa"));
    // Nenhum arquivo de configuração ficou legível por outros.
    QDirIterator it(a.config + "/config/zenor-remote-desktop", QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        ZCHECK_MSG((QFile::permissions(path) & (QFile::ReadOther | QFile::ReadGroup)) == 0,
                   path.toStdString());
    }
}

// NFR-20, NFR-21: nem senha, nem texto do terminal, nem nome de arquivo
// remoto no log de diagnóstico, mesmo no nível mais detalhado.
ZTEST(log_sem_conteudo) {
    App a;
    Server s("log");
    App::trust(s);
    writeFile(s.home + "/pasta/arquivo-sigiloso.txt", "conteudo-sigiloso");
    a.save("log", s.port);
    a.app->setDiagnosticLogMode(AppController::LogAlways);
    auto* t = a.open("log");
    if (t == nullptr)
        return;
    auto* w = a.terminals().first();
    t->files()->open(s.home + "/pasta");
    ZCHECK(waitFor([&] { return t->files()->path().endsWith("/pasta") && t->files()->count() == 1; }));
    QDir().mkpath(a.config + "/baixados");
    t->files()->download({0}, QUrl::fromLocalFile(a.config + "/baixados"));
    ZCHECK(waitFor([&] { return QFile::exists(a.config + "/baixados/arquivo-sigiloso.txt"); }));
    focusWindow(w);
    type(w, "echo texto-digitado; cat pasta/arquivo-sigiloso.txt\n");
    ZCHECK(waitFor([&] { return App::qtext(t).contains("conteudo-sigiloso"); }));
    s.dropConnections();
    ZCHECK(waitFor([&] { return !t->active(); }));
    QTest::qWait(200);
    QByteArray all;
    QDirIterator it(a.app->logDirectory(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        all += readFile(it.next());
    ZCHECK(all.contains("ssh")); // o log existe e fala da conexão
    for (const char* secret : {"texto-digitado", "conteudo-sigiloso", "arquivo-sigiloso"})
        ZCHECK_MSG(!all.contains(secret), secret);
    a.app->setDiagnosticLogMode(AppController::LogOff);
}

// LST-07: aberto por um link, sempre pergunta, com a janela à vista.
ZTEST(aberto_por_link) {
    zenor::core::CommandLineOptions cli;
    cli.sshLink = "ssh://maria@127.0.0.1:9";
    App a(cli);
    ZCHECK(waitFor([&] { return opened(a.main, "sshConfirmDialog"); }, 3000));
    ZCHECK(a.main->isVisible());
    ZCHECK(a.terminals().empty());
    snap(a.main, "90-link");
    click(a.main, "sshConfirmConnect");
    ZCHECK(waitFor([&] { return a.terminals().size() == 1; }));
    auto* t = App::tabs(a.terminals().first())->current();
    ZCHECK(waitFor([&] { return t->status() == "lost"; }));
    snap(a.terminals().first(), "91-porta-fechada");
}

// ABA-09: as abas voltam na vez seguinte.
ZTEST(reabrir_abas) {
    Server s("abas");
    QString config;
    {
        App a;
        config = a.config;
        App::trust(s);
        a.save("abas", s.port, {{"filesPanel", false}});
        a.ssh->settings()->setRestoreTabs(true);
        ZCHECK(a.open("abas") != nullptr);
        auto* w = a.terminals().first();
        a.app->setConfirmDisconnect(false);
        w->close();
        ZCHECK(waitFor([&] { return a.terminals().empty(); }));
    }
    App again({}, config);
    ZCHECK(waitFor([&] { return again.terminals().size() == 1; }));
    ZCHECK(waitFor([&] {
        return !again.terminals().empty() && App::tabs(again.terminals().first())->activeCount() == 1;
    }));
}

ZTEST(terminal_deste_computador) {
    App a;
    QMetaObject::invokeMethod(a.main, "sshTool", Q_ARG(QVariant, "local"));
    ZCHECK(waitFor([&] { return a.terminals().size() == 1; }));
    auto* w = a.terminals().first();
    auto* t = App::tabs(w)->current();
    ZCHECK(waitFor([&] { return t->active(); }));
    QTest::qWait(400);
    focusWindow(w);
    type(w, "echo local-$((2+3))\n");
    ZCHECK(waitFor([&] { return App::qtext(t).contains("local-5"); }));
}

// Programas de tela cheia de verdade (TER-01): as capturas são conferidas a olho.
ZTEST(programas_de_tela) {
    App a;
    Server s("programas");
    App::trust(s);
    writeFile(s.home + "/texto.txt", "primeira linha com acentuação\nsegunda: 漢字 e 😀 no meio\nterceira\n");
    a.save("programas", s.port);
    auto* t = a.open("programas");
    if (t == nullptr)
        return;
    auto* w = a.terminals().first();
    focusWindow(w);
    struct Program {
        const char* command;
        const char* shows;
        const char* quit;
        const char* shot;
    };
    for (const auto& p :
         {Program{"vi texto.txt", "acentua", ":q!\n", "a0-vi"},
          Program{"less texto.txt", "terceira", "q", "a1-less"},
          Program{"nano texto.txt", "terceira", "", "a2-nano"}, Program{"top", "PID", "q", "a3-top"}}) {
        const QString program = QString::fromLatin1(p.command).section(' ', 0, 0);
        if (QStandardPaths::findExecutable(program).isEmpty())
            continue; // o servidor é este computador
        const QString back = QStringLiteral("VOLTOU-") + program;
        type(w, QStringLiteral("clear; ") + p.command + "; echo VOLTOU-$(echo " + program + ")\n");
        const auto screen = [&] { return App::qtext(t); };
        ZCHECK_MSG(waitFor([&] { return t->terminal().alternateScreen() || program == "top"; }), p.command);
        ZCHECK_MSG(waitFor([&] { return screen().contains(p.shows); }), p.command);
        snap(w, p.shot);
        if (*p.quit != 0)
            type(w, p.quit);
        else
            QTest::keyClick(w, Qt::Key_X, Qt::ControlModifier);
        ZCHECK_MSG(waitFor([&] { return screen().contains(back) && !t->terminal().alternateScreen(); }),
                   p.command);
    }
}

// Critério de aceite 7.4, com ZENOR_PERF=1 (precisa de 15 GB livres).
ZTEST(mil_arquivos_e_um_de_5_gb) {
    if (!qEnvironmentVariableIsSet("ZENOR_PERF"))
        return;
    App a;
    Server s("grandes");
    App::trust(s);
    a.save("grandes", s.port);
    auto* t = a.open("grandes");
    if (t == nullptr)
        return;
    const QString source = a.config + "/origem/lote";
    QDir().mkpath(source);
    QDir().mkpath(s.home + "/destino");
    QDir().mkpath(a.config + "/volta");
    run("sh", {"-c", "cd '" + source +
                         "' && for i in $(seq 1000); do head -c $((i * 13)) /dev/urandom > \"f $i\"; done; "
                         "head -c 5368709120 /dev/urandom > grande"});
    const auto sums = [](const QString& folder) {
        QProcess p;
        p.start("sh", {"-c", "cd '" + folder + "' && sha256sum * | sha256sum; ls -A | wc -l"});
        p.waitForFinished(120000);
        return p.readAllStandardOutput();
    };
    const QByteArray expected = sums(source);
    ZCHECK(expected.endsWith("1001\n"));
    auto* f = t->files();
    ZCHECK(waitFor([&] { return f->available(); }));
    f->open(s.home + "/destino");
    ZCHECK(waitFor([&] { return f->path().endsWith("/destino"); }));
    f->upload({QUrl::fromLocalFile(source)});
    const QString there = s.home + "/destino/lote";
    const auto partial = [](const QString& folder, qint64 bytes) {
        const auto all = QDir(folder).entryInfoList(QDir::Files | QDir::Hidden);
        return std::any_of(all.begin(), all.end(), [&](const QFileInfo& i) { return i.size() > bytes; });
    };
    // No meio do arquivo grande, a conexão cai; a pessoa reconecta e continua.
    ZCHECK(waitFor([&] { return partial(there, 1500000000); }, 60000));
    ZCHECK(!QFile::exists(there + "/grande")); // nunca o nome final pela metade
    s.dropConnections();
    ZCHECK(waitFor([&] { return !t->active(); }));
    t->reconnect();
    ZCHECK(waitFor([&] { return QFile::exists(there + "/grande"); }, 120000));
    ZCHECK(waitFor([&] { return QDir(there).entryList(QDir::Files).size() == 1001; }, 60000));
    ZCHECK_EQ(sums(there).toStdString(), expected.toStdString());
    QDir(source).removeRecursively();
    f->open(s.home + "/destino");
    f->refresh();
    ZCHECK(waitFor([&] { return rowOf(f, "lote") >= 0; }));
    f->download({rowOf(f, "lote")}, QUrl::fromLocalFile(a.config + "/volta"));
    const QString back = a.config + "/volta/lote";
    ZCHECK(waitFor([&] { return partial(back, 1500000000); }, 60000));
    ZCHECK(!QFile::exists(back + "/grande"));
    s.dropConnections();
    ZCHECK(waitFor([&] { return !t->active(); }));
    t->reconnect();
    ZCHECK(waitFor([&] { return QFile::exists(back + "/grande"); }, 120000));
    ZCHECK(waitFor([&] { return QDir(back).entryList(QDir::Files).size() == 1001; }, 60000));
    ZCHECK_EQ(sums(back).toStdString(), expected.toStdString());
    QDir(there).removeRecursively();
}

// NFR-17 a NFR-19, medidos na janela real. Só com ZENOR_PERF=1: os números
// dependem da máquina, e não são conferidos no CI.
ZTEST(desempenho) {
    if (!qEnvironmentVariableIsSet("ZENOR_PERF"))
        return;
    App a;
    Server s("desempenho");
    App::trust(s);
    a.save("desempenho", s.port);
    auto* t = a.open("desempenho");
    if (t == nullptr)
        return;
    auto* w = a.terminals().first();
    focusWindow(w);
    const auto status = [](const char* key) {
        for (const QByteArray& line : readFile("/proc/self/status").split('\n'))
            if (line.startsWith(key))
                return line.simplified().split(' ').value(1).toDouble() / 1024;
        return 0.0;
    };
    const auto cpu = [] {
        const auto f = readFile("/proc/self/stat").split(')').last().split(' ');
        return (f.value(12).toDouble() + f.value(13).toDouble()) / static_cast<double>(sysconf(_SC_CLK_TCK));
    };
    // As últimas linhas, sem copiar o histórico.
    const auto ended = [](TerminalSession* session, const char* mark) {
        const auto last = session->terminal().lineRange().second;
        for (auto i = std::max<std::int64_t>(0, last - 60); i <= last; ++i)
            if (session->terminal().lineText(i).starts_with(mark))
                return true;
        return false;
    };
    int frames = 0;
    QObject::connect(w, &QQuickWindow::frameSwapped, w, [&] { ++frames; });
    const auto echo = [&](int keys) {
        std::vector<double> ms;
        type(w, "cat\n");
        QTest::qWait(300);
        for (int i = 0; i < keys; ++i) {
            const auto before = t->terminal().generation();
            QElapsedTimer timer;
            timer.start();
            type(w, "a");
            while (t->terminal().generation() == before && timer.elapsed() < 2000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
            const int seen = frames;
            while (frames == seen && timer.elapsed() < 2000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
            ms.push_back(static_cast<double>(timer.nsecsElapsed()) / 1e6);
            if (i % 50 == 49)
                type(w, "\n");
            QTest::qWait(7);
        }
        QTest::keyClick(w, Qt::Key_C, Qt::ControlModifier);
        QTest::qWait(100);
        std::sort(ms.begin(), ms.end());
        return std::pair(ms[ms.size() / 2], ms[ms.size() * 95 / 100]);
    };
    const auto idle = echo(300);
    std::printf("  eco: mediana %.1f ms, p95 %.1f ms (meta 30)\n", idle.first, idle.second);

    // 200 MB de texto simples, com a interface respondendo.
    run("sh",
        {"-c", "yes 'uma linha comum de texto com uns sessenta caracteres no total' | head -c 200000000 > " +
                   s.home + "/grande.txt"});
    double worst = 0;
    QElapsedTimer gap;
    QTimer pulse;
    QObject::connect(&pulse, &QTimer::timeout, &pulse, [&] {
        worst = std::max(worst, static_cast<double>(gap.nsecsElapsed()) / 1e6);
        gap.restart();
    });
    gap.start();
    pulse.start(1);
    QElapsedTimer timer;
    timer.start();
    type(w, "cat grande.txt; echo; echo FIM-$((1+1))\n");
    ZCHECK(waitFor([&] { return ended(t, "FIM-2"); }, 60000));
    const double seconds = static_cast<double>(timer.elapsed()) / 1000;
    std::printf("  saída: %.0f MB/s (meta 50); maior pausa da interface %.0f ms (meta 100)\n", 200 / seconds,
                worst);

    // SFTP contra o sftp do OpenSSH, e a digitação durante a transferência.
    run("sh", {"-c", "head -c 1500000000 /dev/urandom > " + s.home + "/dados"});
    auto* f = t->files();
    f->open(s.home);
    ZCHECK(waitFor([&] { return rowOf(f, "dados") >= 0; }));
    QDir().mkpath(a.config + "/baixados");
    const QString target = a.config + "/baixados/dados";
    run("sync", {}); // o disco não pode estar gravando o arquivo de origem
    timer.restart();
    f->download({rowOf(f, "dados")}, QUrl::fromLocalFile(a.config + "/baixados"));
    ZCHECK(waitFor([&] { return QFile::exists(target); }, 120000));
    const double ours = 1500.0 / (static_cast<double>(timer.elapsed()) / 1000);
    QFile::remove(target);
    run("sync", {});
    timer.restart();
    run("sftp", {"-q", "-P", QString::number(s.port), "-i", gRoot + "/cliente", "-o",
                 "UserKnownHostsFile=" + qEnvironmentVariable("HOME") + "/.ssh/known_hosts", "-F", "none",
                 "127.0.0.1:" + s.home + "/dados", target});
    const double theirs = 1500.0 / (static_cast<double>(timer.elapsed()) / 1000);
    QFile::remove(target);
    timer.restart();
    f->download({rowOf(f, "dados")}, QUrl::fromLocalFile(a.config + "/baixados"));
    const auto busy = echo(60);
    std::printf("  SFTP: %.0f MB/s; sftp do OpenSSH: %.0f MB/s (meta 80%%: %.0f%%)\n", ours, theirs,
                100 * ours / theirs);
    std::printf("  eco durante a transferência: p95 %.1f ms (meta 100)\n", busy.second);
    QFile::remove(s.home + "/dados");
    QFile::remove(s.home + "/grande.txt");

    // Vinte abas paradas, cada uma com 10.000 linhas.
    const double before = status("VmRSS:");
    for (int i = 0; i < 20; ++i) {
        const int count = App::tabs(w)->count();
        QMetaObject::invokeMethod(w, "duplicateCurrent");
        ZCHECK(waitFor([&] { return App::tabs(w)->count() == count + 1; }));
        auto* n = App::tabs(w)->current();
        waitFor([&] { return n->active() && App::qtext(n).contains("$"); });
        type(w, "seq -f 'linha %.0f com algum texto para ocupar a tela do terminal' 12000; echo PRONTO\n");
        waitFor([&] { return ended(n, "PRONTO"); });
    }
    QTest::qWait(1000);
    std::printf("  memória: %.1f MB por aba com 10.000 linhas (meta 40)\n", (status("VmRSS:") - before) / 20);
    pulse.stop();
    // Um laço de eventos comum: o do QTest acorda a cada 10 ms.
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    const double start = cpu();
    loop.exec();
    std::printf("  20 abas paradas: %.2f%% de CPU (meta 1)\n", (cpu() - start) * 10);
}

int main(int argc, char** argv) {
    if (argc < 4 || !QFile::exists(QString::fromLocal8Bit(argv[2])) ||
        !QFile::exists(QString::fromLocal8Bit(argv[3]))) {
        std::fprintf(stderr, "sem sshd (pacotes openssh-server e openssh-sftp-server): teste pulado\n");
        return 77;
    }
    // Como root (contêiner do CI), o sshd exige a pasta que o serviço criaria.
    if (::geteuid() == 0)
        ::mkdir("/run/sshd", 0755);
    std::setvbuf(stdout, nullptr, _IOLBF, 0); // o que já se sabe, mesmo se travar
    QTemporaryDir root;
    gRoot = root.path();
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); // sem cofre nem avisos reais
    qunsetenv("SSH_AUTH_SOCK");
    if (const passwd* me = ::getpwuid(::geteuid()); me != nullptr && !qEnvironmentVariableIsSet("USER"))
        qputenv("USER", me->pw_name);
    qputenv("SHELL", "/bin/bash");
    gPrevious = qInstallMessageHandler(handler);
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
    QGuiApplication::setOrganizationName(QStringLiteral("ZenorTest"));
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    gShots = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(gShots);
    gSshd = QString::fromLocal8Bit(argv[2]);
    gSftp = QString::fromLocal8Bit(argv[3]);
    run("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-f", gRoot + "/cliente"});
    if (argc > 4)
        std::erase_if(ztest::registry(), [&](const auto& c) { return QByteArray(c.name) != argv[4]; });
    const int failures = ztest::runAll();
    std::printf("%d aviso(s) do QML; capturas em %s\n", gWarnings, gShots.toLocal8Bit().constData());
    if (qEnvironmentVariableIsSet("ZENOR_UI_KEEP"))
        root.setAutoRemove(false);
    return failures == 0 && gWarnings == 0 ? 0 : 1;
}
