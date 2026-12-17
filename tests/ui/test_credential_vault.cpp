// O cofre de senhas fora da thread da interface (CredentialVault) e o
// caminho do AppController até ele, com o secret-tool falso dos testes
// unitários. Com o chaveiro bloqueado (o arquivo "hang"), nada na interface
// pode esperar: até a 0.4.2 a janela congelava.
#include "ztest.h"

#include "AppController.h"
#include "ConnectionListModel.h"
#include "CredentialVault.h"
#include "core/CommandLine.h"
#include "security/SecretToolStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QThread>

#include <memory>
#include <string>

using zenor::security::SecretToolStore;

namespace {

QString gRoot;
int gCases = 0;
QString gKeyring;

// Cada caso começa com a configuração e o chaveiro vazios.
void freshUser() {
    const QString base = QStringLiteral("%1/caso-%2").arg(gRoot).arg(++gCases);
    gKeyring = base + QStringLiteral("/chaveiro");
    QDir().mkpath(gKeyring);
    qputenv("XDG_CONFIG_HOME", (base + QStringLiteral("/config")).toLocal8Bit());
    qputenv("FAKE_KEYRING", gKeyring.toLocal8Bit());
}

void lockKeyring(bool locked) {
    QFile file(gKeyring + QStringLiteral("/hang"));
    if (locked)
        ZCHECK(file.open(QIODevice::WriteOnly));
    else
        file.remove();
}

template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs = 10000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return predicate();
}

std::unique_ptr<AppController> launch() {
    AppController::setPendingCommandLine(zenor::core::parseCommandLine({}));
    return std::make_unique<AppController>();
}

void addFavorite(AppController& app, const QString& address) {
    app.options()->insert(QStringLiteral("address"), address);
    app.options()->insert(QStringLiteral("name"), address);
    app.saveFavorite();
}

} // namespace

ZTEST(respostas_na_ordem_e_na_thread_da_interface) {
    freshUser();
    CredentialVault vault(std::make_unique<SecretToolStore>());
    ZCHECK(!vault.unavailable()); // ainda não se sabe
    bool stored = false;
    QString secret;
    QThread* thread = nullptr;
    // Sem esperar nada: a leitura vem depois da gravação.
    vault.store("srv:3389", "maria", "senha", [&](bool ok) { stored = ok; });
    vault.lookup("srv:3389", [&](const CredentialVault::Credential& found) {
        thread = QThread::currentThread();
        secret = found ? QString::fromStdString(found->secret) : QStringLiteral("nada");
    });
    ZCHECK(waitFor([&] { return !secret.isEmpty(); }));
    ZCHECK(stored);
    ZCHECK(vault.available());
    ZCHECK_EQ(secret, QStringLiteral("senha"));
    ZCHECK(thread == QCoreApplication::instance()->thread());
    ZCHECK_EQ(vault.savedUser("srv:3389").value_or(QString()), QStringLiteral("maria"));

    // Apagar vale mesmo com uma consulta anterior ainda na fila.
    vault.query("srv:3389", true);
    vault.erase("srv:3389");
    ZCHECK(waitFor([&] { return !vault.savedUser("srv:3389").has_value(); }));
}

ZTEST(fechar_o_programa_grava_o_pendente_e_nao_espera_o_chaveiro) {
    freshUser();
    {
        CredentialVault vault(std::make_unique<SecretToolStore>());
        vault.store("srv:3389", "maria", "senha");
    }
    SecretToolStore direct;
    ZCHECK_EQ(direct.lookupUsername("srv:3389").value_or(""), std::string("maria"));

    lockKeyring(true);
    QElapsedTimer timer;
    timer.start();
    {
        CredentialVault vault(std::make_unique<SecretToolStore>());
        vault.lookup("srv:3389", [](const CredentialVault::Credential&) {});
        QThread::msleep(300);
    }
    ZCHECK(timer.elapsed() < 5000);
    lockKeyring(false);
}

ZTEST(lista_editor_e_preferencias_seguem_o_cofre) {
    freshUser();
    const auto app = launch();
    ZCHECK(waitFor([&] { return app->credentialVaultAvailable(); }));
    addFavorite(*app, QStringLiteral("srv.teste"));
    app->saveCredentials(QStringLiteral("maria"), QStringLiteral("senha"));
    ZCHECK(waitFor([&] { return app->hasSavedCredentials(); }));
    ZCHECK_EQ(app->savedCredentialUser(), QStringLiteral("maria"));
    ZCHECK(app->connections()->get(0).value(QStringLiteral("savedPassword")).toBool());
    ZCHECK_EQ(app->savedPasswords().size(), 1);

    // Outra execução: o ícone aparece sem ninguém pedir.
    const auto again = launch();
    ZCHECK(waitFor(
        [&] { return again->connections()->get(0).value(QStringLiteral("savedPassword")).toBool(); }));

    app->forgetSavedPassword(app->savedPasswords().value(0).toMap().value(QStringLiteral("target")).toString());
    ZCHECK(waitFor([&] { return !app->hasSavedCredentials(); }));
    ZCHECK_EQ(app->savedPasswords().size(), 0);
    ZCHECK(!app->connections()->get(0).value(QStringLiteral("savedPassword")).toBool());

    // A outra janela não sabe que a senha foi apagada; abrir as Preferências confere.
    ZCHECK_EQ(again->savedPasswords().size(), 1);
    again->refreshSavedPasswords();
    ZCHECK(waitFor([&] { return again->savedPasswords().isEmpty(); }));
}

ZTEST(conectar_com_o_chaveiro_bloqueado_nao_trava) {
    freshUser();
    {
        SecretToolStore direct;
        ZCHECK(direct.store("srv.teste:3389", "maria", "senha"));
    }
    lockKeyring(true);
    QElapsedTimer timer;
    timer.start();
    const auto app = launch();
    addFavorite(*app, QStringLiteral("srv.teste"));
    int waiting = 0;
    int abandoned = 0;
    QVariantList ready;
    QObject::connect(app.get(), &AppController::credentialsWaiting, app.get(), [&] { ++waiting; });
    QObject::connect(app.get(), &AppController::credentialsAbandoned, app.get(), [&] { ++abandoned; });
    QObject::connect(app.get(), &AppController::credentialsReady, app.get(),
                     [&](const QVariantMap& info) { ready << info; });
    app->requestCredentials();
    ZCHECK(timer.elapsed() < 2000); // nenhuma chamada esperou o cofre
    ZCHECK(waitFor([&] { return waiting == 1; }, 3000));
    ZCHECK(ready.isEmpty());

    // "Conectar como outro usuário" não depende do cofre e substitui o pedido.
    app->requestCredentials(true);
    ZCHECK_EQ(ready.size(), 1);
    ZCHECK(!ready.value(0).toMap().value(QStringLiteral("useSaved")).toBool());
    ZCHECK(app->connectWithSavedCredentials() == nullptr);
    lockKeyring(false);
}

ZTEST(conectar_usa_a_senha_salva_do_computador_certo) {
    freshUser();
    {
        SecretToolStore direct;
        ZCHECK(direct.store("127.0.0.1:9", "maria", "senha"));
    }
    const auto app = launch();
    app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
    int abandoned = 0;
    QVariantList ready;
    QObject::connect(app.get(), &AppController::credentialsAbandoned, app.get(), [&] { ++abandoned; });
    QObject::connect(app.get(), &AppController::credentialsReady, app.get(),
                     [&](const QVariantMap& info) { ready << info; });

    // Trocar de computador na espera cancela o pedido.
    app->requestCredentials();
    app->options()->insert(QStringLiteral("address"), QStringLiteral("outro:9"));
    ZCHECK(waitFor([&] { return abandoned == 1; }));
    ZCHECK(ready.isEmpty());

    app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
    app->requestCredentials();
    ZCHECK(waitFor([&] { return ready.size() == 1; }));
    ZCHECK(ready.value(0).toMap().value(QStringLiteral("useSaved")).toBool());
    ZCHECK_EQ(ready.value(0).toMap().value(QStringLiteral("username")).toString(), QStringLiteral("maria"));

    // Depois da resposta, a senha de um computador não serve a outro.
    app->options()->insert(QStringLiteral("address"), QStringLiteral("outro:9"));
    ZCHECK(app->connectWithSavedCredentials() == nullptr);

    app->options()->insert(QStringLiteral("address"), QStringLiteral("127.0.0.1:9"));
    app->requestCredentials();
    ZCHECK(waitFor([&] { return ready.size() == 2; }));
    SessionViewModel* session = app->connectWithSavedCredentials();
    ZCHECK(session != nullptr);
    app->disposeSession(session);
}

int main(int argc, char** argv) {
    const QTemporaryDir root;
    gRoot = root.path();
    if (argc < 2)
        return 2;
    qputenv("PATH", QByteArray(argv[1]) + ":" + qgetenv("PATH"));
    qputenv("XDG_CACHE_HOME", (gRoot + "/cache").toLocal8Bit());
    qputenv("XDG_DATA_HOME", (gRoot + "/data").toLocal8Bit());
    const QGuiApplication app(argc, argv);
    return ztest::runAll();
}
