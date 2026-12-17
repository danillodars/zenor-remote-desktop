// A conexão pela janela real (Main.qml e SessionWindow.qml) contra um
// servidor RDP de teste no mesmo computador, na plataforma "offscreen":
// "Conectar", credenciais, aviso de identidade do computador (PRD SEG-04) e
// sessão conectada.
//
// Do PRD de robustez, pela janela real: queda logo depois do logon na
// primeira conexão (ROB-02, ROB-03, ROB-06), reconexão que para depois de
// duas quedas antes do primeiro quadro, com a causa na tela (ROB-04,
// ROB-05), e o log de diagnóstico sem a senha (DIA-02, NFR-08).
//
// Do PRD janela e tela inteira, pela janela real com resolução dinâmica
// (canal de controle de exibição no servidor de teste): o botão "Minimizar"
// mantém o modo, e minimizar e restaurar não mandam nova resolução (JAN-01,
// JAN-06, JAN-12); maximizar fica em janela (JAN-02).
//
// Regressão coberta (até a 0.2.2): o aviso de certificado era um sinal
// emitido da thread da sessão. Quando o servidor respondia antes de a
// janela da sessão ficar pronta (rede local, uns 50 ms), o aviso se perdia
// e a janela ficava em "Conectando..." para sempre, com a sessão parada à
// espera da resposta. O servidor daqui responde em poucos milissegundos.
//
// Uso: test_ui_session_e2e <cert.pem> <key.pem>
#include "ztest.h"

#include "AppController.h"
#include "SessionViewModel.h"
#include "core/CommandLine.h"
#include "core/DiagnosticLog.h"
#include "core/RdpFile.h" // UTF-8 -> UTF-16LE

#include <freerdp/channels/channels.h>
#include <freerdp/channels/wtsvc.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/freerdp.h>
#include <freerdp/listener.h>
#include <freerdp/peer.h>
#include <freerdp/server/disp.h>
#include <freerdp/settings.h>
#include <freerdp/update.h>
#include <winpr/synch.h>
#include <winpr/wtsapi.h>

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJSValue>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQml/qqml.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <pwd.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

Q_IMPORT_QML_PLUGIN(ZenorPlugin)

namespace {

// --- Servidor de teste (só TLS; canal de controle de exibição) -----------

std::string gCertFile;
std::string gKeyFile;
std::atomic<bool> gStopServer{false};
std::mutex gPeersMutex;
std::vector<std::thread> gPeers;

// Próximas ativações que caem sem quadro (como o Windows com a lista de
// chaves recusada) e geração que derruba as conexões abertas (rede caiu).
std::atomic<int> gEarlyDrops{0};
std::atomic<int> gDropGeneration{0};
thread_local std::chrono::steady_clock::time_point tDropAt{};

// Pedidos de resolução (layout de monitores) recebidos e o último tamanho.
std::atomic<int> gLayouts{0};
std::atomic<int> gLastLayoutWidth{0};
std::atomic<int> gLastLayoutHeight{0};

UINT onMonitorLayout(DispServerContext* /*context*/, const DISPLAY_CONTROL_MONITOR_LAYOUT_PDU* pdu) {
    if (pdu->NumMonitors > 0) {
        gLastLayoutWidth = static_cast<int>(pdu->Monitors[0].Width);
        gLastLayoutHeight = static_cast<int>(pdu->Monitors[0].Height);
    }
    ++gLayouts;
    return CHANNEL_RC_OK;
}

// Abre o canal de controle de exibição quando o canal dinâmico está pronto,
// como o Windows (a resolução dinâmica do cliente só liga com ele).
DispServerContext* startDisplayControl(HANDLE vcm, rdpContext* context) {
    DispServerContext* disp = disp_server_context_new(vcm);
    if (disp == nullptr)
        return nullptr;
    disp->rdpcontext = context;
    disp->MaxNumMonitors = 16;
    disp->MaxMonitorAreaFactorA = 8192;
    disp->MaxMonitorAreaFactorB = 8192;
    disp->DispMonitorLayout = onMonitorLayout;
    if (disp->Open(disp) != CHANNEL_RC_OK || disp->DisplayControlCaps(disp) != CHANNEL_RC_OK) {
        disp_server_context_free(disp);
        return nullptr;
    }
    return disp;
}

BOOL acceptEverything(freerdp_peer* /*client*/) {
    return TRUE;
}

// Um retângulo de 64x64: a sessão só conta como estabelecida com o
// primeiro quadro (ROB-01).
void sendFrame(freerdp_peer* client) {
    std::vector<BYTE> pixels(64 * 64 * 4, 0x80);
    BITMAP_DATA data = {};
    data.destRight = 63;
    data.destBottom = 63;
    data.width = 64;
    data.height = 64;
    data.bitsPerPixel = 32;
    data.compressed = FALSE;
    data.bitmapLength = static_cast<UINT32>(pixels.size());
    data.bitmapDataStream = pixels.data();
    BITMAP_UPDATE bitmap = {};
    bitmap.number = 1;
    bitmap.rectangles = &data;
    (void)client->context->update->BitmapUpdate(client->context, &bitmap);
}

BOOL onActivate(freerdp_peer* client) {
    int pending = gEarlyDrops.load();
    while (pending > 0 && !gEarlyDrops.compare_exchange_weak(pending, pending - 1)) {
    }
    if (pending > 0)
        tDropAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    else
        sendFrame(client);
    return TRUE;
}

void peerMain(freerdp_peer* client) {
    client->ContextSize = sizeof(rdpContext);
    if (!freerdp_peer_context_new(client)) {
        freerdp_peer_free(client);
        return;
    }
    rdpSettings* s = client->context->settings;
    rdpCertificate* cert = freerdp_certificate_new_from_file(gCertFile.c_str());
    rdpPrivateKey* key = freerdp_key_new_from_file(gKeyFile.c_str());
    freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerCertificate, cert, 1);
    freerdp_settings_set_pointer_len(s, FreeRDP_RdpServerRsaKey, key, 1);
    freerdp_settings_set_bool(s, FreeRDP_RdpSecurity, FALSE);
    freerdp_settings_set_bool(s, FreeRDP_TlsSecurity, TRUE);
    freerdp_settings_set_bool(s, FreeRDP_NlaSecurity, FALSE);
    freerdp_settings_set_bool(s, FreeRDP_ExtSecurity, FALSE);
    freerdp_settings_set_uint32(s, FreeRDP_EncryptionLevel, ENCRYPTION_LEVEL_CLIENT_COMPATIBLE);
    freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32);
    client->PostConnect = acceptEverything;
    client->Activate = onActivate;
    const int generation = gDropGeneration.load();
    tDropAt = {};

    HANDLE vcm = WTSOpenServerA(reinterpret_cast<LPSTR>(client->context));
    DispServerContext* disp = nullptr;
    if (vcm != nullptr && vcm != INVALID_HANDLE_VALUE && client->Initialize(client)) {
        while (!gStopServer.load()) {
            if (gDropGeneration.load() != generation)
                break; // a "rede caiu"
            const bool dropDue = tDropAt != std::chrono::steady_clock::time_point{} &&
                                 std::chrono::steady_clock::now() >= tDropAt;
            if (dropDue)
                break; // logo depois do logon, sem quadro
            HANDLE handles[MAXIMUM_WAIT_OBJECTS] = {};
            DWORD count = client->GetEventHandles(client, handles, MAXIMUM_WAIT_OBJECTS - 1);
            if (count == 0)
                break;
            handles[count++] = WTSVirtualChannelManagerGetEventHandle(vcm);
            WaitForMultipleObjects(count, handles, FALSE, 100);
            if (client->CheckFileDescriptor(client) != TRUE)
                break;
            // O canal dinâmico só abre depois da ativação: aberto antes, quando o
            // canal ainda não foi aceito, o FreeRDP não tenta de novo.
            if (WTSVirtualChannelManagerCheckFileDescriptorEx(vcm, client->activated) != TRUE)
                break;
            if (disp == nullptr && client->activated &&
                WTSVirtualChannelManagerGetDrdynvcState(vcm) == DRDYNVC_STATE_READY)
                disp = startDisplayControl(vcm, client->context);
        }
    }
    if (disp != nullptr) {
        (void)disp->Close(disp);
        disp_server_context_free(disp);
    }
    client->Disconnect(client);
    if (vcm != nullptr && vcm != INVALID_HANDLE_VALUE)
        WTSCloseServer(vcm);
    freerdp_peer_context_free(client);
    freerdp_peer_free(client);
}

BOOL onPeerAccepted(freerdp_listener* /*listener*/, freerdp_peer* client) {
    const std::lock_guard<std::mutex> lock(gPeersMutex);
    gPeers.emplace_back(peerMain, client);
    return TRUE;
}

class TestServer {
  public:
    bool start() {
        // Canais virtuais do servidor (controle de exibição).
        if (!WTSRegisterWtsApiFunctionTable(FreeRDP_InitWtsApi()))
            return false;
        listener_ = freerdp_listener_new();
        if (listener_ == nullptr)
            return false;
        listener_->PeerAccepted = onPeerAccepted;
        // Faixa diferente da do test_session_e2e: os dois podem rodar juntos.
        for (port_ = 34500; port_ < 34600; ++port_)
            if (listener_->Open(listener_, "127.0.0.1", port_))
                break;
        if (port_ >= 34600)
            return false;
        thread_ = std::thread([this] {
            while (!gStopServer.load()) {
                HANDLE handles[32] = {};
                const DWORD count = listener_->GetEventHandles(listener_, handles, 32);
                if (count == 0)
                    break;
                WaitForMultipleObjects(count, handles, FALSE, 100);
                if (!listener_->CheckFileDescriptor(listener_))
                    break;
            }
        });
        return true;
    }
    void stop() {
        gStopServer = true;
        if (thread_.joinable())
            thread_.join();
        {
            const std::lock_guard<std::mutex> lock(gPeersMutex);
            for (auto& peer : gPeers)
                if (peer.joinable())
                    peer.join();
            gPeers.clear();
        }
        if (listener_ != nullptr) {
            listener_->Close(listener_);
            freerdp_listener_free(listener_);
        }
        listener_ = nullptr;
    }
    [[nodiscard]] QString address() const { return QStringLiteral("127.0.0.1:%1").arg(port_); }

  private:
    freerdp_listener* listener_ = nullptr;
    std::thread thread_;
    std::uint16_t port_ = 0;
};

TestServer gServer;

// --- Aplicativo -------------------------------------------------------------

QString gRoot; // diretório temporário do teste
QString gSshd; // vazio: o caso do servidor SSH é pulado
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

template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs = 10000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
        if (timer.elapsed() > timeoutMs)
            return false;
        settle(20);
    }
    return true;
}

// Cada caso começa como um usuário novo: nenhum certificado já aceito.
void freshConfig() {
    qputenv("XDG_CONFIG_HOME", QStringLiteral("%1/config-%2").arg(gRoot).arg(++gConfigs).toLocal8Bit());
}

bool visible(const QObject* object) {
    return object != nullptr && object->property("visible").toBool();
}

// Uma execução do Zenor com a janela real, como em main.cpp.
struct Application {
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    AppController* controller = nullptr;

    Application() {
        AppController::setPendingCommandLine(zenor::core::parseCommandLine({}));
        engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Zenor/Main.qml")));
        if (!engine.rootObjects().isEmpty()) {
            window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
            controller = engine.singletonInstance<AppController*>(qmlTypeId("Zenor", 1, 0, "AppController"));
        }
        settle(300);
    }

    [[nodiscard]] bool loaded() const { return window != nullptr && controller != nullptr; }

    [[nodiscard]] QQuickWindow* sessionWindow() const {
        for (QWindow* other : QGuiApplication::topLevelWindows()) {
            auto* quick = qobject_cast<QQuickWindow*>(other);
            if (quick != nullptr && quick != window && quick->isVisible() &&
                quick->property("session").isValid())
                return quick;
        }
        return nullptr;
    }

    // Como o usuário: digita o computador, "Conectar", credenciais e OK.
    // Devolve a janela da sessão.
    [[nodiscard]] QQuickWindow* connectThroughTheWindow() const {
        controller->options()->insert(QStringLiteral("address"), gServer.address());
        QMetaObject::invokeMethod(window, "startConnection");
        QObject* credentials = window->findChild<QObject*>(QStringLiteral("credentialsDialog"));
        if (!waitFor([&] { return visible(credentials); }, 3000))
            return nullptr;
        credentials->setProperty("username", QStringLiteral("maria"));
        credentials->setProperty("password", QStringLiteral("segredo"));
        QMetaObject::invokeMethod(credentials, "accept");
        QQuickWindow* session = nullptr;
        waitFor([&] { return (session = sessionWindow()) != nullptr; }, 3000);
        return session;
    }
};

SessionViewModel* viewModelOf(const QQuickWindow* session) {
    return session->property("session").value<SessionViewModel*>();
}

QVariantMap certificateShownBy(const QObject* dialog) {
    const QVariant value = dialog->property("certificate");
    return value.canConvert<QJSValue>() ? value.value<QJSValue>().toVariant().toMap() : value.toMap();
}

void click(QObject* parent, const char* button) {
    QObject* target = parent->findChild<QObject*>(QString::fromLatin1(button));
    ZCHECK(target != nullptr);
    if (target != nullptr)
        QMetaObject::invokeMethod(target, "clicked");
}

void closeSession(QQuickWindow* session) {
    session->setProperty("closeConfirmed", true);
    session->close();
    settle(300);
}

} // namespace

ZTEST(aviso_de_certificado_aparece_e_sim_conecta) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    QQuickWindow* session = app.connectThroughTheWindow();
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;

    // O aviso aparece, com o certificado do servidor.
    QObject* dialog = session->findChild<QObject*>(QStringLiteral("certificateDialog"));
    ZCHECK(dialog != nullptr);
    ZCHECK(waitFor([&] { return visible(dialog); }, 5000));
    if (!visible(dialog)) {
        closeSession(session);
        return;
    }
    const QVariantMap certificate = certificateShownBy(dialog);
    ZCHECK_EQ(certificate.value(QStringLiteral("commonName")).toString(), QStringLiteral("zenor-teste"));
    ZCHECK(certificate.value(QStringLiteral("untrustedIssuer")).toBool());
    ZCHECK(!certificate.value(QStringLiteral("changed")).toBool());

    // "Sim": o diálogo fecha e a sessão conecta.
    click(dialog, "certificateYes");
    SessionViewModel* viewModel = viewModelOf(session);
    ZCHECK(viewModel != nullptr);
    if (viewModel != nullptr)
        ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    ZCHECK(waitFor([&] { return !visible(dialog); }, 2000));
    closeSession(session);
}

ZTEST(nao_no_aviso_de_certificado_encerra_a_tentativa) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    QQuickWindow* session = app.connectThroughTheWindow();
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    QObject* dialog = session->findChild<QObject*>(QStringLiteral("certificateDialog"));
    ZCHECK(waitFor([&] { return visible(dialog); }, 5000));
    if (!visible(dialog)) {
        closeSession(session);
        return;
    }

    click(dialog, "certificateNo");
    SessionViewModel* viewModel = viewModelOf(session);
    ZCHECK(viewModel != nullptr);
    if (viewModel != nullptr) {
        ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Disconnected; }));
        ZCHECK(!viewModel->errorMessage().isEmpty());
    }
    closeSession(session);
}

ZTEST(aviso_que_chega_antes_da_janela_espera_por_ela) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    // A sessão começa, o servidor responde e o aviso é pedido; só depois a
    // janela da sessão é criada.
    app.controller->options()->insert(QStringLiteral("address"), gServer.address());
    SessionViewModel* viewModel =
        app.controller->connectSession(QStringLiteral("maria"), QStringLiteral("segredo"), false);
    ZCHECK(viewModel != nullptr);
    if (viewModel == nullptr)
        return;
    settle(700);
    ZCHECK(app.sessionWindow() == nullptr);

    QMetaObject::invokeMethod(app.window, "openSession", Q_ARG(QVariant, QVariant::fromValue(viewModel)));
    QQuickWindow* session = nullptr;
    ZCHECK(waitFor([&] { return (session = app.sessionWindow()) != nullptr; }, 3000));
    if (session == nullptr)
        return;
    QObject* dialog = session->findChild<QObject*>(QStringLiteral("certificateDialog"));
    ZCHECK(waitFor([&] { return visible(dialog); }, 5000));
    if (visible(dialog)) {
        click(dialog, "certificateYes");
        ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    }
    closeSession(session);
}

// Estados por que a sessão passou (para provar que algo não aconteceu).
struct StateTrail {
    std::vector<int> states;
    QMetaObject::Connection connection;
    explicit StateTrail(SessionViewModel* viewModel) {
        connection = QObject::connect(viewModel, &SessionViewModel::stateChanged, viewModel,
                                      [this, viewModel] { states.push_back(viewModel->state()); });
    }
    ~StateTrail() { QObject::disconnect(connection); }
    StateTrail(const StateTrail&) = delete;
    StateTrail& operator=(const StateTrail&) = delete;
    [[nodiscard]] bool saw(int state) const {
        return std::find(states.begin(), states.end(), state) != states.end();
    }
};

// Conecta pela janela e aceita o certificado. Devolve a janela da sessão.
QQuickWindow* connectAndAccept(const Application& app) {
    QQuickWindow* session = app.connectThroughTheWindow();
    if (session == nullptr)
        return nullptr;
    QObject* dialog = session->findChild<QObject*>(QStringLiteral("certificateDialog"));
    if (!waitFor([&] { return visible(dialog); }, 5000)) {
        closeSession(session);
        return nullptr;
    }
    click(dialog, "certificateYes");
    return session;
}

// ROB-02, ROB-03, ROB-06: a primeira conexão cai logo depois do logon. Erro
// próprio em até 10 s, nenhuma tentativa de reconexão e "Copiar detalhes"
// com categoria, código, computador e versões.
ZTEST(primeira_conexao_que_cai_logo_depois_do_logon_mostra_erro) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    gEarlyDrops = 1;
    QQuickWindow* session = connectAndAccept(app);
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    SessionViewModel* viewModel = viewModelOf(session);
    const StateTrail trail(viewModel);
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Disconnected; }, 10000));
    ZCHECK(!trail.saw(SessionViewModel::Reconnecting));
    ZCHECK(!trail.saw(SessionViewModel::Connected));
    ZCHECK(viewModel->errorMessage().contains(QStringLiteral("logo depois do logon")));
    ZCHECK(viewModel->errorAdvice().contains(QStringLiteral("Cache de bitmaps persistente")));
    ZCHECK(viewModel->errorDetail().startsWith(QStringLiteral("dropped-after-logon")));
    const QString details = viewModel->errorDetails();
    ZCHECK(details.contains(QStringLiteral("dropped-after-logon")));
    ZCHECK(details.contains(gServer.address()));
    ZCHECK(details.contains(QStringLiteral("FreeRDP ")));
    ZCHECK(details.contains(QStringLiteral("Qt ")));
    ZCHECK(!details.contains(QStringLiteral("segredo")));
    QObject* copy = session->findChild<QObject*>(QStringLiteral("copyErrorDetails"));
    ZCHECK(visible(copy));
    gEarlyDrops = 0;
    closeSession(session);
}

// ROB-04, ROB-05: a sessão funcionava, a rede cai e as reconexões caem
// logo depois do logon. A tela mostra a causa, e duas quedas seguidas
// encerram as tentativas com a mensagem de ROB-03, bem antes das 20.
ZTEST(reconexao_para_depois_de_duas_quedas_logo_depois_do_logon) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    QQuickWindow* session = connectAndAccept(app);
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    SessionViewModel* viewModel = viewModelOf(session);
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    const StateTrail trail(viewModel);
    QStringList reasons;
    QObject::connect(viewModel, &SessionViewModel::stateChanged, viewModel, [&] {
        if (!viewModel->reconnectReason().isEmpty())
            reasons << viewModel->reconnectReason();
    });

    gEarlyDrops = 10;
    ++gDropGeneration; // a rede cai
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Disconnected; }, 20000));
    ZCHECK(trail.saw(SessionViewModel::Reconnecting));
    ZCHECK(!reasons.isEmpty());
    ZCHECK(std::any_of(reasons.begin(), reasons.end(), [](const QString& r) {
        return r.startsWith(QStringLiteral("A conexão com ")) && r.endsWith(QStringLiteral(" caiu."));
    }));
    ZCHECK(std::any_of(reasons.begin(), reasons.end(),
                       [](const QString& r) { return r.contains(QStringLiteral("Cache de bitmaps")); }));
    ZCHECK(viewModel->errorMessage().contains(QStringLiteral("logo depois do logon")));
    ZCHECK(viewModel->errorDetail().startsWith(QStringLiteral("dropped-after-logon")));
    // Só duas reconexões chegaram a ser feitas (ROB-05).
    ZCHECK_EQ(gEarlyDrops.load(), 10 - 2);
    gEarlyDrops = 0;
    closeSession(session);
}

// DIA-02 e NFR-08: o log de diagnóstico ligado pela ajuda grava o FreeRDP
// em depuração e o Zenor, por tentativa, e nunca a senha (nem em UTF-16,
// nem no relatório). Desligado, nenhum arquivo.
ZTEST(log_de_diagnostico_sem_senha) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    const QString dir = app.controller->logDirectory();
    ZCHECK(dir.endsWith(QStringLiteral("zenor-remote-desktop/logs")));
    ZCHECK(!QDir(dir).exists()); // desligado até aqui: nada gravado
    app.controller->setDiagnosticLogMode(AppController::LogAlways);
    ZCHECK(app.controller->diagnosticLogActive());

    QQuickWindow* session = connectAndAccept(app);
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    SessionViewModel* viewModel = viewModelOf(session);
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    closeSession(session);
    const QString report = app.controller->diagnosticReport();
    app.controller->setDiagnosticLogMode(AppController::LogOff);
    ZCHECK(!app.controller->diagnosticLogActive());

    const QByteArray plain("segredo");
    const QByteArray wide = QByteArray::fromStdString(zenor::core::text::utf8ToUtf16Le("segredo"));
    QByteArray all;
    QDirIterator it(dir, QDir::Files);
    while (it.hasNext()) {
        QFile file(it.next());
        ZCHECK(file.permissions() == (QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                      QFileDevice::ReadUser | QFileDevice::WriteUser));
        if (file.open(QIODevice::ReadOnly))
            all += file.readAll();
    }
    ZCHECK(!all.isEmpty());
    ZCHECK(all.contains("[DEBUG][com.freerdp")); // o FreeRDP em depuração
    ZCHECK(all.contains("INFO sessao: " + gServer.address().toUtf8().split(':').first()));
    // Identificador da tentativa (DIA-05) nas linhas da sessão.
    const QRegularExpression attemptTag(QStringLiteral(R"(\.\d{3} \[t[1-9]\d*\] INFO sessao)"));
    ZCHECK(QString::fromUtf8(all).contains(attemptTag));
    ZCHECK(!all.contains(plain));
    ZCHECK(!all.contains(wide));
    ZCHECK(!report.contains(QStringLiteral("segredo")));
    ZCHECK(report.contains(QStringLiteral("FreeRDP ")));
    ZCHECK(report.contains(QStringLiteral("Últimas")));
}

// DIA-01 pelas Preferências (PRD do redesenho, PRF-01): ligar (na próxima
// conexão), trocar para "Sempre", desligar; o interruptor continua
// seguindo o modo real depois dos cliques.
ZTEST(preferencias_ligam_e_desligam_o_log) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    app.controller->setDiagnosticLogMode(AppController::LogOff);
    QObject* help = app.window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
    ZCHECK(help != nullptr);
    if (help == nullptr)
        return;
    QMetaObject::invokeMethod(help, "open");
    help->setProperty("currentSection", 3);
    settle(200);
    QObject* check = help->findChild<QObject*>(QStringLiteral("diagnosticLogCheck"));
    QObject* always = help->findChild<QObject*>(QStringLiteral("diagnosticLogAlways"));
    ZCHECK(check != nullptr && always != nullptr);
    if (check == nullptr || always == nullptr)
        return;
    // Como um clique: o controle muda e emite "toggled".
    const auto userToggles = [](QObject* control, bool value) {
        control->setProperty("checked", value);
        QMetaObject::invokeMethod(control, "toggled");
        settle(50);
    };
    ZCHECK(!check->property("checked").toBool());
    userToggles(check, true);
    ZCHECK_EQ(app.controller->diagnosticLogMode(), static_cast<int>(AppController::LogNextConnection));
    ZCHECK(app.controller->diagnosticLogActive());
    userToggles(always, true);
    ZCHECK_EQ(app.controller->diagnosticLogMode(), static_cast<int>(AppController::LogAlways));
    userToggles(check, false);
    ZCHECK_EQ(app.controller->diagnosticLogMode(), static_cast<int>(AppController::LogOff));
    ZCHECK(!app.controller->diagnosticLogActive());
    // O vínculo foi refeito: muda junto com o modo.
    app.controller->setDiagnosticLogMode(AppController::LogAlways);
    settle(50);
    ZCHECK(check->property("checked").toBool());
    ZCHECK(always->property("checked").toBool());
    app.controller->setDiagnosticLogMode(AppController::LogOff);
    settle(50);
    ZCHECK(!check->property("checked").toBool());
    QMetaObject::invokeMethod(help, "close");
}

// Fica por último: vale para todos os casos acima.
// PRD janela e tela inteira, pela janela real com resolução dinâmica. A
// plataforma offscreen informa "minimizada" e guarda os estados como um
// gerenciador de janelas; restaurar é o que o sistema faria (barra de
// tarefas), inclusive o que esquece a tela inteira (plano B).
ZTEST(minimizar_mantem_o_modo_e_a_resolucao) {
    freshConfig();
    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    QQuickWindow* session = connectAndAccept(app);
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    SessionViewModel* viewModel = viewModelOf(session);
    QObject* mode = session->findChild<QObject*>(QStringLiteral("windowMode"));
    QObject* toolbar = session->findChild<QObject*>(QStringLiteral("sessionToolbar"));
    ZCHECK(mode != nullptr);
    ZCHECK(toolbar != nullptr);
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    ZCHECK(waitFor([&] { return viewModel->displayControlActive(); }, 5000));
    if (mode == nullptr || toolbar == nullptr || !viewModel->displayControlActive()) {
        closeSession(session);
        return;
    }
    const auto fullscreen = [&] { return mode->property("fullscreen").toBool(); };
    const auto maximized = [&] { return mode->property("maximized").toBool(); };
    const auto minimized = [&] { return mode->property("minimized").toBool(); };
    const auto minimize = [&] { QMetaObject::invokeMethod(toolbar, "minimizeRequested"); };

    // Janela normal do tamanho da área remota: nada a pedir.
    session->showNormal();
    session->resize(viewModel->desktopWidth(), viewModel->desktopHeight());
    settle(700);
    const int baseline = gLayouts.load();

    // JAN-06, JAN-12: minimizar, o sistema mexe no tamanho, restaurar.
    minimize();
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Minimized; }, 2000));
    ZCHECK(minimized());
    ZCHECK(!fullscreen() && !maximized());
    settle(700);
    ZCHECK_EQ(gLayouts.load(), baseline);
    session->setWindowStates(Qt::WindowNoState);
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Windowed; }, 2000));
    settle(700);
    ZCHECK(!minimized());
    ZCHECK_EQ(gLayouts.load(), baseline);

    // O canal funciona: mudar o tamanho com a janela visível pede a resolução.
    session->resize(640, 480);
    ZCHECK(waitFor([&] { return gLayouts.load() == baseline + 1; }, 3000));
    ZCHECK_EQ(gLastLayoutWidth.load(), 640);
    ZCHECK_EQ(gLastLayoutHeight.load(), 480);

    // Tela inteira (do tamanho da área remota, que o servidor de teste não
    // muda): nenhum pedido daqui em diante.
    QMetaObject::invokeMethod(session, "toggleFullscreen");
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::FullScreen; }, 2000));
    ZCHECK(fullscreen());
    settle(700);
    const int inFullscreen = gLayouts.load();

    // JAN-01: o botão "Minimizar" mantém a tela inteira; restaurar volta a ela.
    minimize();
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Minimized; }, 2000));
    ZCHECK(session->windowStates().testFlag(Qt::WindowFullScreen));
    ZCHECK(fullscreen());
    session->setWindowStates(session->windowStates() & ~Qt::WindowMinimized);
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::FullScreen; }, 2000));
    ZCHECK(fullscreen());
    // Plano B: o sistema devolve uma janela comum; a tela inteira volta.
    minimize();
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Minimized; }, 2000));
    session->setWindowStates(Qt::WindowNoState);
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::FullScreen; }, 2000));
    settle(700);
    ZCHECK(fullscreen());
    ZCHECK_EQ(gLayouts.load(), inFullscreen); // JAN-12

    // JAN-04: sai da tela inteira para a janela normal de antes.
    QMetaObject::invokeMethod(session, "toggleFullscreen");
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Windowed; }, 2000));

    // JAN-02, JAN-03, JAN-04: maximizar fica em janela, sobrevive a
    // minimizar e volta depois da tela inteira.
    session->showMaximized();
    settle(300);
    ZCHECK(session->visibility() == QWindow::Maximized);
    ZCHECK(maximized());
    minimize();
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Minimized; }, 2000));
    session->setWindowStates(Qt::WindowNoState); // sistema que esquece a maximização
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Maximized; }, 2000));
    QMetaObject::invokeMethod(session, "toggleFullscreen");
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::FullScreen; }, 2000));
    QMetaObject::invokeMethod(session, "toggleFullscreen");
    ZCHECK(waitFor([&] { return session->visibility() == QWindow::Maximized; }, 2000));
    ZCHECK(maximized());

    // JAN-12: o tamanho que o sistema dá por um instante à janela minimizada
    // (animação) não vira pedido de resolução. A plataforma offscreen não
    // redimensiona uma janela minimizada: o tamanho vai direto à superfície
    // (por último, porque desfaz o vínculo com a janela).
    QQuickItem* surface = session->findChild<QQuickItem*>(QStringLiteral("sessionSurface"));
    ZCHECK(surface != nullptr);
    if (surface != nullptr) {
        settle(700);
        const int beforeMinimize = gLayouts.load();
        minimize();
        ZCHECK(waitFor([&] { return session->visibility() == QWindow::Minimized; }, 2000));
        surface->setSize(QSizeF(700, 500));
        settle(700);
        ZCHECK_EQ(gLayouts.load(), beforeMinimize);
    }
    closeSession(session);
}

// PRD SSH, SSH-09: o RDP passa por dentro de um servidor SSH, e certificado e
// histórico continuam sendo os do computador final.
ZTEST(rdp_por_um_servidor_ssh) {
    if (gSshd.isEmpty() || !QFile::exists(gSshd)) {
        std::fprintf(stderr, "sshd ausente: caso pulado\n");
        return;
    }
    freshConfig();
    const QString ssh = gRoot + QStringLiteral("/.ssh");
    QDir().mkpath(ssh);
    const auto keygen = [](const QString& file) {
        QProcess::execute(QStringLiteral("ssh-keygen"), {"-q", "-t", "ed25519", "-N", "", "-f", file});
    };
    keygen(ssh + "/id_ed25519");
    keygen(gRoot + "/sshd_host");
    quint16 port = 0;
    {
        QTcpServer free;
        free.listen(QHostAddress::LocalHost);
        port = free.serverPort();
    }
    const auto write = [](const QString& path, const QString& text) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        ZCHECK(f.open(QIODevice::WriteOnly));
        f.write(text.toUtf8());
    };
    write(gRoot + "/sshd.conf",
          QStringLiteral("ListenAddress 127.0.0.1\nPort %1\nHostKey %2/sshd_host\nAuthorizedKeysFile "
                         "%2/.ssh/id_ed25519.pub\nPidFile none\nStrictModes no\nUsePAM no\n"
                         "PasswordAuthentication no\nKbdInteractiveAuthentication no\n")
              .arg(port)
              .arg(gRoot));
    const passwd* me = ::getpwuid(::geteuid());
    const QString user = me != nullptr ? QString::fromLocal8Bit(me->pw_name) : QStringLiteral("root");
    write(qEnvironmentVariable("XDG_CONFIG_HOME") + "/zenor-remote-desktop/ssh/ponte.conf",
          QStringLiteral("name=ponte\nhost=127.0.0.1\nport=%1\nusername=%2\n").arg(port).arg(user));
    QProcess sshd;
    sshd.setStandardErrorFile(gRoot + "/sshd.log");
    sshd.start(gSshd, {"-D", "-e", "-f", gRoot + "/sshd.conf"});
    ZCHECK(waitFor([&] {
        QTcpSocket probe;
        probe.connectToHost(QHostAddress::LocalHost, port);
        return probe.waitForConnected(100);
    }));

    const Application app;
    ZCHECK(app.loaded());
    if (!app.loaded())
        return;
    app.controller->options()->insert(QStringLiteral("sshServer"), QStringLiteral("ponte"));
    QQuickWindow* session = app.connectThroughTheWindow();
    ZCHECK(session != nullptr);
    if (session == nullptr)
        return;
    SessionViewModel* viewModel = viewModelOf(session);

    // Primeiro a identidade do servidor SSH...
    QObject* identity = session->findChild<QObject*>(QStringLiteral("sshPromptDialog"));
    ZCHECK(waitFor([&] { return visible(identity); }));
    ZCHECK(viewModel->state() == SessionViewModel::Connecting);
    click(session, "hostKeySave");
    // ...depois o certificado, que é o do computador final.
    QObject* dialog = session->findChild<QObject*>(QStringLiteral("certificateDialog"));
    ZCHECK(waitFor([&] { return visible(dialog); }));
    const QVariantMap certificate = certificateShownBy(dialog);
    ZCHECK_EQ(certificate.value(QStringLiteral("commonName")).toString(), QStringLiteral("zenor-teste"));
    click(dialog, "certificateYes");
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }));
    ZCHECK_EQ(viewModel->host(), QStringLiteral("127.0.0.1"));
    const QStringList recent = app.controller->recentComputers();
    ZCHECK(recent.contains(gServer.address()));

    // Derrubada a ponte, a sessão cai: ela passava mesmo por lá.
    // (O sshd divide cada conexão em dois processos: os dois precisam cair.)
    QProcess::execute(
        QStringLiteral("sh"),
        {"-c", QStringLiteral("for p in $(pgrep -P %1); do pkill -KILL -P $p; kill -KILL $p; done")
                   .arg(sshd.processId())});
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Reconnecting; }));
    // E volta sozinha pela ponte, sem perguntar de novo.
    ZCHECK(waitFor([&] { return viewModel->state() == SessionViewModel::Connected; }, 20000));
    ZCHECK(!visible(identity));
    closeSession(session);
    sshd.kill();
    sshd.waitForFinished();
}

ZTEST(nenhum_aviso_do_qml) {
    ZCHECK_EQ(gWarnings, 0);
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: %s <cert.pem> <key.pem>\n", argv[0]);
        return 2;
    }
    gCertFile = argv[1];
    gKeyFile = argv[2];
    // Como root (contêiner do CI), o sshd exige a pasta que o serviço criaria.
    if (::geteuid() == 0)
        ::mkdir("/run/sshd", 0755);
    gSshd = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();

    // Sem janela e sem nada do usuário: configuração, dados e cofre isolados.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir home;
    qputenv("HOME", home.path().toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (home.path() + QStringLiteral("/data")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toLocal8Bit());
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");

    if (!gServer.start()) {
        std::fprintf(stderr, "o servidor de teste não abriu nenhuma porta\n");
        return 2;
    }
    gPrevious = qInstallMessageHandler(handler);
    int result = 1;
    {
        QGuiApplication app(argc, argv);
        QGuiApplication::setApplicationName(QStringLiteral("Zenor Remote Desktop"));
        QGuiApplication::setOrganizationName(QStringLiteral("ZenorTest"));
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        gRoot = home.path();
        result = ztest::runAll();
    }
    gServer.stop();
    return result;
}
