#include "rdp/FreeRdpSession.h"

#include "input/PointerEncoding.h"
#include "rdp/CliprdrBridge.h"
#include "rdp/ErrorMapping.h"
#include "rdp/SettingsMapper.h"

#include <freerdp/addin.h>
#include <freerdp/channels/audin.h>
#include <freerdp/channels/channels.h>
#include <freerdp/channels/cliprdr.h>
#include <freerdp/channels/disp.h>
#include <freerdp/channels/rdpdr.h>
#include <freerdp/channels/rdpgfx.h>
#include <freerdp/channels/rdpsnd.h>
#include <freerdp/client.h>
#include <freerdp/client/cliprdr.h>
#include <freerdp/client/cmdline.h>
#include <freerdp/client/disp.h>
#include <freerdp/client/rdpgfx.h>
#include <freerdp/codec/color.h>
#include <freerdp/codec/h264.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/error.h>
#include <freerdp/event.h>
#include <freerdp/freerdp.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/gdi/gfx.h>
#include <freerdp/graphics.h>
#include <freerdp/input.h>
#include <freerdp/settings.h>
#include <freerdp/version.h>

// Registro de unidades com a sessão já aberta: FreeRDP 3.16+. Em versões
// anteriores, arrastar arquivos para a sessão fica indisponível (o pedido
// de registro responde com falha e a interface avisa).
#if FREERDP_VERSION_MAJOR > 3 || (FREERDP_VERSION_MAJOR == 3 && FREERDP_VERSION_MINOR >= 16)
#include <freerdp/client/rdpdr.h>
#define ZENOR_HAVE_RDPDR_REGISTER 1
#else
#define ZENOR_HAVE_RDPDR_REGISTER 0
using RdpdrClientContext = void;
#endif
#include <winpr/synch.h>
#include <winpr/wtypes.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace zenor::rdp {

namespace {

using namespace std::chrono_literals;

struct InputEvent {
    enum class Type : std::uint8_t {
        Key,
        Pause,
        Unicode,
        MouseMove,
        MouseButton,
        MouseWheel,
        FocusIn,
        ReleaseKeys,
        ClipboardLocal,
        ClipboardFetch,
        MonitorLayout,
        RegisterDrive,
    };
    Type type = Type::Key;
    std::uint16_t a = 0; // scancode / unidade UTF-16 / x / estado dos locks
    std::uint16_t b = 0; // y
    int c = 0;           // delta da roda
    bool flag1 = false;  // down / horizontal
    bool flag2 = false;  // extended
    MouseButton button = MouseButton::Left;
    clipboard::ClipboardContent clipboardContent;
    clipboard::ClipboardKind clipboardKind = clipboard::ClipboardKind::Text;
    std::uint64_t clipboardSerial = 0;
    CliprdrBridge::Promise clipboardPromise;
    std::vector<SessionMonitor> monitors;
    DriveShare drive;
};

// Forma do cursor no cache do FreeRDP. O FreeRDP aloca 'size' bytes zerados
// e chama Pointer_New; por isso só tipos triviais aqui.
struct ZenorPointer {
    rdpPointer pointer;
    BYTE* bgra;
};

std::string safe(const char* s) {
    return s != nullptr ? s : "";
}

std::string takeString(char* s) {
    std::string out = safe(s);
    free(s);
    return out;
}

} // namespace

struct FreeRdpSession::Impl {
    // Contexto estendido do FreeRDP; 'common' precisa ser o primeiro campo.
    struct ZenorContext {
        rdpClientContext common;
        Impl* impl;
    };

    rdpContext* context = nullptr;
    std::thread thread;
    std::atomic<core::SessionState> state{core::SessionState::Idle};
    SessionCallbacks callbacks;
    core::ConnectionProfile profile;
    SessionEnvironment env;

    std::string username;
    std::string domain;
    std::string password;

    std::mutex inputMutex;
    std::deque<InputEvent> inputQueue;
    HANDLE inputEvent = nullptr;
    HANDLE stopEvent = nullptr;
    std::atomic<bool> stopRequested{false};

    std::mutex pressedMutex;
    std::vector<std::pair<std::uint16_t, bool>> pressedKeys; // (scancode, extended)

    CliprdrBridge cliprdr;
    // Resolução dinâmica: o canal (thread do drdynvc) e a fila de entrada
    // (thread da sessão) mexem nestes campos, sempre sob dispMutex.
    std::mutex dispMutex;
    DispClientContext* disp = nullptr;
    bool dispReady = false;
    std::vector<SessionMonitor> pendingLayout;
    RdpdrClientContext* rdpdr = nullptr;
    // Estado dos canais: muda nas threads da sessão, do cliprdr e do drdynvc.
    std::mutex channelsMutex;
    ChannelStatus channels;
    NetworkStats lastStats;
    bool certificateRejected = false;
    AppliedSettings applied;

    // Conexão estabelecida (PRD de robustez, ROB-01): só com o primeiro
    // quadro, depois de freerdp_connect. Antes disso a sessão nunca chegou
    // a funcionar, e uma queda não é "rede perdida no meio da sessão". O
    // quadro pode chegar pela thread de um canal: tudo sob lifecycleMutex.
    std::mutex lifecycleMutex;
    bool connectReturned = false;
    bool firstFrame = false;
    bool ended = false;
    std::atomic<bool> firstFrameSeen{false};

    ~Impl() { closeHandles(); }

    void closeHandles() {
        if (inputEvent != nullptr)
            CloseHandle(inputEvent);
        if (stopEvent != nullptr)
            CloseHandle(stopEvent);
        inputEvent = nullptr;
        stopEvent = nullptr;
    }

    void setState(core::SessionState next, core::FailureCategory category, const std::string& detail) {
        state.store(next);
        if (callbacks.onStateChanged)
            callbacks.onStateChanged(next, category, detail);
    }

    template <typename Change>
    void updateChannels(Change&& change) {
        ChannelStatus snapshot;
        {
            const std::lock_guard<std::mutex> lock(channelsMutex);
            change(channels);
            snapshot = channels;
        }
        if (callbacks.onChannelStatus)
            callbacks.onChannelStatus(snapshot);
    }

    void enqueue(InputEvent event) {
        {
            const std::lock_guard<std::mutex> lock(inputMutex);
            inputQueue.push_back(std::move(event));
        }
        if (inputEvent != nullptr)
            SetEvent(inputEvent);
    }

    // ------------------------------------------------------------------
    // Callbacks estáticos do FreeRDP (thread da sessão)
    // ------------------------------------------------------------------

    static Impl* implOf(rdpContext* ctx) { return reinterpret_cast<ZenorContext*>(ctx)->impl; }

    static BOOL clientNew(freerdp* instance, rdpContext* /*context*/) {
        instance->PreConnect = preConnect;
        instance->PostConnect = postConnect;
        instance->PostDisconnect = postDisconnect;
        instance->AuthenticateEx = authenticateEx;
        instance->VerifyCertificateEx = verifyCertificateEx;
        instance->VerifyChangedCertificateEx = verifyChangedCertificateEx;
        instance->LoadChannels = loadChannels;
        return TRUE;
    }

    static void clientFree(freerdp* /*instance*/, rdpContext* /*context*/) {}

    static BOOL loadChannels(freerdp* instance) {
        return freerdp_client_load_addins(instance->context->channels, instance->context->settings);
    }

    static BOOL preConnect(freerdp* instance) {
        rdpContext* ctx = instance->context;
        if (PubSub_SubscribeChannelConnected(ctx->pubSub, onChannelConnected) < 0)
            return FALSE;
        if (PubSub_SubscribeChannelDisconnected(ctx->pubSub, onChannelDisconnected) < 0)
            return FALSE;
        return TRUE;
    }

    static BOOL postConnect(freerdp* instance) {
        rdpContext* ctx = instance->context;
        Impl* impl = implOf(ctx);

        if (!gdi_init(instance, PIXEL_FORMAT_BGRX32))
            return FALSE;

        // Cursor remoto desenhado pelo cursor local (PRD MOU-01).
        rdpPointer pointer = {};
        pointer.size = sizeof(ZenorPointer);
        pointer.New = pointerNew;
        pointer.Free = pointerFree;
        pointer.Set = pointerSet;
        pointer.SetNull = pointerSetNull;
        pointer.SetDefault = pointerSetDefault;
        pointer.SetPosition = pointerSetPosition;
        graphics_register_pointer(ctx->graphics, &pointer);

        ctx->update->BeginPaint = beginPaint;
        ctx->update->EndPaint = endPaint;
        ctx->update->DesktopResize = desktopResize;

        const auto width = freerdp_settings_get_uint32(ctx->settings, FreeRDP_DesktopWidth);
        const auto height = freerdp_settings_get_uint32(ctx->settings, FreeRDP_DesktopHeight);
        if (impl->callbacks.onDesktopResized)
            impl->callbacks.onDesktopResized(width, height);
        return TRUE;
    }

    static void postDisconnect(freerdp* instance) {
        if (instance == nullptr || instance->context == nullptr)
            return;
        gdi_free(instance);
    }

    // --- Cursor ---------------------------------------------------------

    static BOOL pointerNew(rdpContext* ctx, rdpPointer* pointer) {
        auto* zp = reinterpret_cast<ZenorPointer*>(pointer);
        zp->bgra = nullptr;
        if (pointer->width == 0 || pointer->height == 0)
            return TRUE;
        const std::size_t size = static_cast<std::size_t>(pointer->width) * pointer->height * 4;
        zp->bgra = static_cast<BYTE*>(calloc(1, size));
        if (zp->bgra == nullptr)
            return FALSE;
        if (!freerdp_image_copy_from_pointer_data(
                zp->bgra, PIXEL_FORMAT_BGRA32, pointer->width * 4, 0, 0, pointer->width, pointer->height,
                pointer->xorMaskData, pointer->lengthXorMask, pointer->andMaskData, pointer->lengthAndMask,
                pointer->xorBpp, ctx->gdi != nullptr ? &ctx->gdi->palette : nullptr)) {
            free(zp->bgra);
            zp->bgra = nullptr;
            return FALSE;
        }
        return TRUE;
    }

    static void pointerFree(rdpContext* /*ctx*/, rdpPointer* pointer) {
        auto* zp = reinterpret_cast<ZenorPointer*>(pointer);
        free(zp->bgra);
        zp->bgra = nullptr;
    }

    static BOOL pointerSet(rdpContext* ctx, rdpPointer* pointer) {
        Impl* impl = implOf(ctx);
        if (!impl->callbacks.onPointer)
            return TRUE;
        auto* zp = reinterpret_cast<ZenorPointer*>(pointer);
        if (zp->bgra == nullptr) {
            impl->callbacks.onPointer(PointerKind::Hidden, nullptr);
            return TRUE;
        }
        PointerShape shape;
        shape.width = pointer->width;
        shape.height = pointer->height;
        shape.hotspotX = pointer->xPos;
        shape.hotspotY = pointer->yPos;
        shape.bgra.assign(zp->bgra,
                          zp->bgra + static_cast<std::size_t>(pointer->width) * pointer->height * 4);
        impl->callbacks.onPointer(PointerKind::Shape, &shape);
        return TRUE;
    }

    static BOOL pointerSetNull(rdpContext* ctx) {
        Impl* impl = implOf(ctx);
        if (impl->callbacks.onPointer)
            impl->callbacks.onPointer(PointerKind::Hidden, nullptr);
        return TRUE;
    }

    static BOOL pointerSetDefault(rdpContext* ctx) {
        Impl* impl = implOf(ctx);
        if (impl->callbacks.onPointer)
            impl->callbacks.onPointer(PointerKind::SystemDefault, nullptr);
        return TRUE;
    }

    static BOOL pointerSetPosition(rdpContext* ctx, UINT32 x, UINT32 y) {
        Impl* impl = implOf(ctx);
        if (impl->callbacks.onPointerPosition)
            impl->callbacks.onPointerPosition(x, y);
        return TRUE;
    }

    // --- Quadros --------------------------------------------------------

    static BOOL beginPaint(rdpContext* ctx) {
        rdpGdi* gdi = ctx->gdi;
        if (gdi == nullptr || gdi->primary == nullptr || gdi->primary->hdc == nullptr ||
            gdi->primary->hdc->hwnd == nullptr)
            return TRUE;
        HGDI_WND hwnd = gdi->primary->hdc->hwnd;
        hwnd->invalid->null = TRUE;
        hwnd->ninvalid = 0;
        return TRUE;
    }

    static BOOL endPaint(rdpContext* ctx) {
        Impl* impl = implOf(ctx);
        rdpGdi* gdi = ctx->gdi;
        if (gdi == nullptr || gdi->primary == nullptr || gdi->primary->hdc == nullptr ||
            gdi->primary->hdc->hwnd == nullptr || gdi->primary_buffer == nullptr)
            return TRUE;
        HGDI_WND hwnd = gdi->primary->hdc->hwnd;
        if (hwnd->invalid->null)
            return TRUE;

        FrameView frame;
        frame.data = gdi->primary_buffer;
        frame.width = gdi->width;
        frame.height = gdi->height;
        frame.stride = gdi->stride;
        const auto clip = [&](INT32 x, INT32 y, INT32 w, INT32 h) {
            DirtyRect r;
            r.x = std::max<INT32>(0, x);
            r.y = std::max<INT32>(0, y);
            r.width = std::min<INT32>(x + w, static_cast<INT32>(gdi->width)) - r.x;
            r.height = std::min<INT32>(y + h, static_cast<INT32>(gdi->height)) - r.y;
            if (r.width > 0 && r.height > 0)
                frame.dirty.push_back(r);
        };
        // Regiões individuais quando são poucas; senão, o retângulo que as
        // envolve (cópia e envio à GPU só do que mudou — PRD TEL-12).
        if (hwnd->ninvalid > 0 && hwnd->ninvalid <= 32 && hwnd->cinvalid != nullptr) {
            for (INT32 i = 0; i < hwnd->ninvalid; ++i) {
                const auto& r = hwnd->cinvalid[i];
                clip(r.x, r.y, r.w, r.h);
            }
        } else {
            clip(hwnd->invalid->x, hwnd->invalid->y, hwnd->invalid->w, hwnd->invalid->h);
        }
        if (impl->callbacks.onFrame && !frame.dirty.empty())
            impl->callbacks.onFrame(frame);
        if (!frame.dirty.empty() && !impl->firstFrameSeen.load())
            impl->noteFirstFrame();

        hwnd->invalid->null = TRUE;
        hwnd->ninvalid = 0;
        return TRUE;
    }

    static BOOL desktopResize(rdpContext* ctx) {
        Impl* impl = implOf(ctx);
        const auto width = freerdp_settings_get_uint32(ctx->settings, FreeRDP_DesktopWidth);
        const auto height = freerdp_settings_get_uint32(ctx->settings, FreeRDP_DesktopHeight);
        if (!gdi_resize(ctx->gdi, width, height))
            return FALSE;
        if (impl->callbacks.onDesktopResized)
            impl->callbacks.onDesktopResized(width, height);
        return TRUE;
    }

    // --- Credenciais e certificados -------------------------------------

    static BOOL authenticateEx(freerdp* instance, char** user, char** pass, char** dom,
                               rdp_auth_reason reason) {
        Impl* impl = implOf(instance->context);

        // Sem NLA, quem confere a senha é o servidor, depois da conexão. O
        // FreeRDP 3.15 (Debian 13) pergunta aqui mesmo já tendo usuário e
        // senha; as versões mais novas só perguntam quando falta algum.
        if ((reason == AUTH_TLS || reason == AUTH_RDP) && !safe(*user).empty() && !safe(*pass).empty())
            return TRUE;

        AuthRequest request;
        request.username = safe(*user);
        request.domain = safe(*dom);
        switch (reason) {
        case GW_AUTH_HTTP:
        case GW_AUTH_RDG:
        case GW_AUTH_RPC:
            request.purpose = AuthPurpose::Gateway;
            break;
        case AUTH_SMARTCARD_PIN:
            request.purpose = AuthPurpose::SmartcardPin;
            break;
        default:
            request.purpose = AuthPurpose::Computer;
            break;
        }

        if (!impl->callbacks.onAuthenticate || !impl->callbacks.onAuthenticate(request))
            return FALSE; // usuário cancelou

        free(*user);
        free(*pass);
        free(*dom);
        *user = strdup(request.username.c_str());
        *pass = strdup(request.password.c_str());
        *dom = strdup(request.domain.c_str());
        std::fill(request.password.begin(), request.password.end(), '\0');
        return *user != nullptr && *pass != nullptr && *dom != nullptr;
    }

    // Preenche fingerprint e detalhes, aceitando fingerprint ou PEM.
    static void describeCertificate(security::CertificateInfo& info, const char* fingerprintOrPem,
                                    bool isPem) {
        if (fingerprintOrPem == nullptr)
            return;
        if (!isPem) {
            info.fingerprintSha256 = security::CertificatePolicy::normalizeFingerprint(fingerprintOrPem);
            return;
        }
        info.pem = fingerprintOrPem;
        rdpCertificate* cert = freerdp_certificate_new_from_pem(fingerprintOrPem);
        if (cert == nullptr)
            return;
        info.fingerprintSha256 = security::CertificatePolicy::normalizeFingerprint(
            takeString(freerdp_certificate_get_fingerprint_by_hash(cert, "sha256")));
        info.validFrom = takeString(freerdp_certificate_get_validity(cert, TRUE));
        info.validTo = takeString(freerdp_certificate_get_validity(cert, FALSE));
        if (info.subject.empty())
            info.subject = takeString(freerdp_certificate_get_subject(cert));
        if (info.issuer.empty())
            info.issuer = takeString(freerdp_certificate_get_issuer(cert));
        size_t count = 0;
        size_t* lengths = nullptr;
        char** names = freerdp_certificate_get_dns_names(cert, &count, &lengths);
        for (size_t i = 0; names != nullptr && i < count; ++i)
            if (names[i] != nullptr)
                info.dnsNames.emplace_back(names[i], lengths != nullptr ? lengths[i] : std::strlen(names[i]));
        if (names != nullptr)
            freerdp_certificate_free_dns_names(count, lengths, names);
        // A cadeia chega a uma autoridade confiável do sistema?
        info.untrustedIssuer = !freerdp_certificate_verify(cert, nullptr);
        freerdp_certificate_free(cert);
    }

    static DWORD decide(Impl* impl, const security::CertificateInfo& info,
                        security::CertificateVerdict verdict) {
        if (!impl->callbacks.onVerifyCertificate) {
            impl->certificateRejected = true;
            return 0; // sem decisão possível: rejeitar (nunca aceitar às cegas)
        }
        switch (impl->callbacks.onVerifyCertificate(info, verdict)) {
        case security::CertificateDecision::AcceptAndPin:
            return 1; // o FreeRDP grava no próprio known_hosts
        case security::CertificateDecision::AcceptOnce:
            return 2;
        case security::CertificateDecision::Reject:
            break;
        }
        impl->certificateRejected = true;
        return 0;
    }

    static DWORD verifyCertificateEx(freerdp* instance, const char* host, UINT16 port, const char* commonName,
                                     const char* subject, const char* issuer, const char* fingerprint,
                                     DWORD flags) {
        Impl* impl = implOf(instance->context);
        security::CertificateInfo info;
        info.host = safe(host);
        info.port = port;
        info.commonName = safe(commonName);
        info.subject = safe(subject);
        info.issuer = safe(issuer);
        info.forGateway = (flags & VERIFY_CERT_FLAG_GATEWAY) != 0;
        info.hostnameMismatch = (flags & VERIFY_CERT_FLAG_MISMATCH) != 0;
        describeCertificate(info, fingerprint, (flags & VERIFY_CERT_FLAG_FP_IS_PEM) != 0);
        if (!info.hostnameMismatch)
            info.untrustedIssuer = true; // o FreeRDP só pergunta quando algo falhou
        const bool changed = (flags & VERIFY_CERT_FLAG_CHANGED) != 0;
        return decide(impl, info,
                      changed ? security::CertificateVerdict::Mismatch
                              : security::CertificateVerdict::FirstContact);
    }

    static DWORD verifyChangedCertificateEx(freerdp* instance, const char* host, UINT16 port,
                                            const char* commonName, const char* subject, const char* issuer,
                                            const char* newFingerprint, const char* /*oldSubject*/,
                                            const char* /*oldIssuer*/, const char* oldFingerprint,
                                            DWORD flags) {
        Impl* impl = implOf(instance->context);
        security::CertificateInfo info;
        info.host = safe(host);
        info.port = port;
        info.commonName = safe(commonName);
        info.subject = safe(subject);
        info.issuer = safe(issuer);
        info.forGateway = (flags & VERIFY_CERT_FLAG_GATEWAY) != 0;
        info.hostnameMismatch = (flags & VERIFY_CERT_FLAG_MISMATCH) != 0;
        const bool isPem = (flags & VERIFY_CERT_FLAG_FP_IS_PEM) != 0;
        describeCertificate(info, newFingerprint, isPem);
        security::CertificateInfo previous;
        describeCertificate(previous, oldFingerprint, isPem);
        info.previousFingerprint = previous.fingerprintSha256;
        return decide(impl, info, security::CertificateVerdict::Mismatch);
    }

    // --- Canais ---------------------------------------------------------

    static UINT dispCaps(DispClientContext* dispCtx, UINT32 /*maxMonitors*/, UINT32 /*factorA*/,
                         UINT32 /*factorB*/) {
        auto* impl = static_cast<Impl*>(dispCtx->custom);
        if (impl == nullptr)
            return CHANNEL_RC_OK;
        std::vector<SessionMonitor> layout;
        {
            const std::lock_guard<std::mutex> lock(impl->dispMutex);
            impl->dispReady = true;
            layout = std::move(impl->pendingLayout);
            impl->pendingLayout.clear();
        }
        impl->updateChannels([](ChannelStatus& c) { c.displayControl = true; });
        if (!layout.empty())
            impl->sendLayout(layout);
        return CHANNEL_RC_OK;
    }

    // Canais estáticos chegam na thread da sessão; os dinâmicos (gráfico,
    // resolução, áudio por DVC), na thread do drdynvc.
    static void onChannelConnected(void* ctxPtr, const ChannelConnectedEventArgs* e) {
        auto* ctx = static_cast<rdpContext*>(ctxPtr);
        Impl* impl = implOf(ctx);
        const char* name = e->name;
        if (std::strcmp(name, RDPGFX_DVC_CHANNEL_NAME) == 0) {
            gdi_graphics_pipeline_init(ctx->gdi, static_cast<RdpgfxClientContext*>(e->pInterface));
            impl->updateChannels([](ChannelStatus& c) { c.graphicsPipeline = true; });
        } else if (std::strcmp(name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
            auto onFormats = [impl](const clipboard::RemoteClipboardFormats& formats) {
                if (impl->callbacks.onRemoteClipboardFormats)
                    impl->callbacks.onRemoteClipboardFormats(formats);
            };
            auto onReady = [impl](bool ready) {
                impl->updateChannels([ready](ChannelStatus& c) { c.clipboard = ready; });
            };
            impl->cliprdr.attach(static_cast<CliprdrClientContext*>(e->pInterface), std::move(onFormats),
                                 std::move(onReady));
        } else if (std::strcmp(name, DISP_DVC_CHANNEL_NAME) == 0) {
            const std::lock_guard<std::mutex> lock(impl->dispMutex);
            impl->disp = static_cast<DispClientContext*>(e->pInterface);
            if (impl->disp != nullptr) {
                impl->disp->custom = impl;
                impl->disp->DisplayControlCaps = dispCaps;
            }
        } else if (std::strcmp(name, RDPDR_SVC_CHANNEL_NAME) == 0) {
            impl->rdpdr = static_cast<RdpdrClientContext*>(e->pInterface);
            impl->updateChannels([](ChannelStatus& c) { c.deviceRedirection = true; });
        } else if (std::strcmp(name, RDPSND_CHANNEL_NAME) == 0 ||
                   std::strcmp(name, RDPSND_DVC_CHANNEL_NAME) == 0) {
            impl->updateChannels([](ChannelStatus& c) { c.audioPlayback = true; });
        } else if (std::strcmp(name, AUDIN_DVC_CHANNEL_NAME) == 0 ||
                   std::strcmp(name, AUDIN_CHANNEL_NAME) == 0) {
            impl->updateChannels([](ChannelStatus& c) { c.audioCapture = true; });
        }
    }

    static void onChannelDisconnected(void* ctxPtr, const ChannelDisconnectedEventArgs* e) {
        auto* ctx = static_cast<rdpContext*>(ctxPtr);
        Impl* impl = implOf(ctx);
        const char* name = e->name;
        if (std::strcmp(name, RDPGFX_DVC_CHANNEL_NAME) == 0) {
            gdi_graphics_pipeline_uninit(ctx->gdi, static_cast<RdpgfxClientContext*>(e->pInterface));
            impl->updateChannels([](ChannelStatus& c) { c.graphicsPipeline = false; });
        } else if (std::strcmp(name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
            impl->cliprdr.detach();
        } else if (std::strcmp(name, DISP_DVC_CHANNEL_NAME) == 0) {
            {
                const std::lock_guard<std::mutex> lock(impl->dispMutex);
                if (impl->disp != nullptr)
                    impl->disp->custom = nullptr;
                impl->disp = nullptr;
                impl->dispReady = false;
            }
            impl->updateChannels([](ChannelStatus& c) { c.displayControl = false; });
        } else if (std::strcmp(name, RDPDR_SVC_CHANNEL_NAME) == 0) {
            impl->rdpdr = nullptr;
            impl->updateChannels([](ChannelStatus& c) { c.deviceRedirection = false; });
        } else if (std::strcmp(name, RDPSND_CHANNEL_NAME) == 0 ||
                   std::strcmp(name, RDPSND_DVC_CHANNEL_NAME) == 0) {
            impl->updateChannels([](ChannelStatus& c) { c.audioPlayback = false; });
        } else if (std::strcmp(name, AUDIN_DVC_CHANNEL_NAME) == 0 ||
                   std::strcmp(name, AUDIN_CHANNEL_NAME) == 0) {
            impl->updateChannels([](ChannelStatus& c) { c.audioCapture = false; });
        }
    }

    // ------------------------------------------------------------------
    // Configuração e loop da sessão
    // ------------------------------------------------------------------

    void sendLayout(const std::vector<SessionMonitor>& monitors) {
        const std::lock_guard<std::mutex> lock(dispMutex);
        if (disp == nullptr || !dispReady || monitors.empty()) {
            pendingLayout = monitors;
            return;
        }
        // O monitor principal tem o canto superior esquerdo em (0,0).
        std::size_t primaryIndex = 0;
        for (std::size_t i = 0; i < monitors.size(); ++i)
            if (monitors[i].primary)
                primaryIndex = i;
        const auto& origin = monitors[primaryIndex].geometry;
        std::vector<DISPLAY_CONTROL_MONITOR_LAYOUT> layout(monitors.size());
        for (std::size_t i = 0; i < monitors.size(); ++i) {
            const auto& m = monitors[i];
            auto& l = layout[i];
            l = {};
            l.Flags = i == primaryIndex ? DISPLAY_CONTROL_MONITOR_PRIMARY : 0;
            l.Left = m.geometry.x - origin.x;
            l.Top = m.geometry.y - origin.y;
            l.Width = static_cast<UINT32>(std::max(200, m.geometry.width)) & ~1U;
            l.Height = static_cast<UINT32>(std::max(200, m.geometry.height));
            l.PhysicalWidth = 0; // desconhecido: o servidor usa a escala abaixo
            l.PhysicalHeight = 0;
            l.Orientation = ORIENTATION_LANDSCAPE;
            l.DesktopScaleFactor = m.desktopScale;
            l.DeviceScaleFactor = m.deviceScale;
        }
        disp->SendMonitorLayout(disp, static_cast<UINT32>(layout.size()), layout.data());
    }

    bool configure() {
        SessionCredentials credentials{username, domain, password};
        const bool ok =
            applySessionSettings(context->settings, profile, env, credentials,
                                 FreeRdpSession::libraryVersion(), FreeRdpSession::h264Available(), &applied);
        std::fill(credentials.password.begin(), credentials.password.end(), '\0');
        return ok;
    }

    void noteFirstFrame() {
        const std::lock_guard<std::mutex> lock(lifecycleMutex);
        if (firstFrame)
            return;
        firstFrame = true;
        firstFrameSeen = true;
        if (connectReturned && !ended)
            setState(core::SessionState::Connected, core::FailureCategory::None, "");
    }

    void sendKeyNow(rdpInput* input, std::uint16_t code, bool extended, bool down) {
        UINT16 flags = down ? 0 : KBD_FLAGS_RELEASE;
        if (extended)
            flags |= KBD_FLAGS_EXTENDED;
        freerdp_input_send_keyboard_event(input, flags, static_cast<UINT8>(code & 0xFF));
    }

    void drainInput() {
        std::deque<InputEvent> pending;
        {
            const std::lock_guard<std::mutex> lock(inputMutex);
            pending.swap(inputQueue);
            if (inputEvent != nullptr)
                ResetEvent(inputEvent);
        }
        rdpInput* input = context->input;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            auto& ev = pending[i];
            switch (ev.type) {
            case InputEvent::Type::Key:
                sendKeyNow(input, ev.a, ev.flag2, ev.flag1);
                break;
            case InputEvent::Type::Pause:
                freerdp_input_send_keyboard_pause_event(input);
                break;
            case InputEvent::Type::Unicode:
                freerdp_input_send_unicode_keyboard_event(input, ev.flag1 ? 0 : KBD_FLAGS_RELEASE, ev.a);
                break;
            case InputEvent::Type::MouseMove:
                // Movimentos seguidos viram um só (PRD MOU-07).
                if (i + 1 < pending.size() && pending[i + 1].type == InputEvent::Type::MouseMove)
                    break;
                freerdp_input_send_mouse_event(input, PTR_FLAGS_MOVE, ev.a, ev.b);
                break;
            case InputEvent::Type::MouseButton: {
                UINT16 flags = ev.flag1 ? PTR_FLAGS_DOWN : 0;
                switch (ev.button) {
                case MouseButton::Left:
                    flags |= PTR_FLAGS_BUTTON1;
                    break;
                case MouseButton::Right:
                    flags |= PTR_FLAGS_BUTTON2;
                    break;
                case MouseButton::Middle:
                    flags |= PTR_FLAGS_BUTTON3;
                    break;
                case MouseButton::X1:
                case MouseButton::X2: {
                    UINT16 xflags = ev.flag1 ? PTR_XFLAGS_DOWN : 0;
                    xflags |= ev.button == MouseButton::X1 ? PTR_XFLAGS_BUTTON1 : PTR_XFLAGS_BUTTON2;
                    freerdp_input_send_extended_mouse_event(input, xflags, ev.a, ev.b);
                    continue;
                }
                }
                freerdp_input_send_mouse_event(input, flags, ev.a, ev.b);
                break;
            }
            case InputEvent::Type::MouseWheel:
                for (const auto flags : input::encodeWheel(ev.c, ev.flag1 ? input::WheelAxis::Horizontal
                                                                          : input::WheelAxis::Vertical))
                    freerdp_input_send_mouse_event(input, flags, ev.a, ev.b);
                break;
            case InputEvent::Type::FocusIn:
                // Como o mstsc: Tab solto, estado dos locks, Tab solto.
                freerdp_input_send_focus_in_event(input, ev.a);
                break;
            case InputEvent::Type::ReleaseKeys: {
                std::vector<std::pair<std::uint16_t, bool>> toRelease;
                {
                    const std::lock_guard<std::mutex> lock(pressedMutex);
                    toRelease.swap(pressedKeys);
                }
                for (auto it = toRelease.rbegin(); it != toRelease.rend(); ++it)
                    sendKeyNow(input, it->first, it->second, false);
                break;
            }
            case InputEvent::Type::ClipboardLocal:
                cliprdr.setLocalContent(std::move(ev.clipboardContent));
                break;
            case InputEvent::Type::ClipboardFetch:
                cliprdr.requestRemote(ev.clipboardKind, ev.clipboardSerial, ev.clipboardPromise);
                break;
            case InputEvent::Type::MonitorLayout:
                sendLayout(ev.monitors);
                break;
            case InputEvent::Type::RegisterDrive: {
                bool ok = false;
#if ZENOR_HAVE_RDPDR_REGISTER
                if (rdpdr != nullptr && rdpdr->RdpdrRegisterDevice != nullptr) {
                    RDPDR_DRIVE drive = {};
                    drive.device.Type = RDPDR_DTYP_FILESYSTEM;
                    drive.device.Name = ev.drive.name.data();
                    drive.Path = ev.drive.path.data();
                    drive.automount = FALSE;
                    uint32_t id = 0;
                    ok = rdpdr->RdpdrRegisterDevice(rdpdr, &drive.device, &id) == CHANNEL_RC_OK;
                }
#endif
                if (callbacks.onDriveRegistered)
                    callbacks.onDriveRegistered(ev.drive.name, ok);
                break;
            }
            }
        }
    }

    void pollNetworkStats() {
        const rdpAutoDetect* ad = context->autodetect;
        if (ad == nullptr || !callbacks.onNetworkStats)
            return;
        NetworkStats stats;
        stats.averageRttMs = ad->netCharAverageRTT;
        stats.baseRttMs = ad->netCharBaseRTT;
        stats.bandwidthKbps = ad->netCharBandwidth;
        if (stats.averageRttMs != lastStats.averageRttMs || stats.bandwidthKbps != lastStats.bandwidthKbps ||
            stats.baseRttMs != lastStats.baseRttMs) {
            lastStats = stats;
            callbacks.onNetworkStats(stats);
        }
    }

    // Em que ponto a conexão terminou.
    enum class EndPhase : std::uint8_t {
        Connecting,       // freerdp_connect falhou
        BeforeFirstFrame, // logon feito, nenhum quadro ainda (ROB-01)
        Established,      // a sessão funcionava
    };

    // Por que a conexão terminou (PRD FUN-04, TEL-07, TEL-09; robustez ROB-02).
    std::pair<core::FailureCategory, std::string> classifyEnd(EndPhase phase) {
        freerdp* instance = context->instance;
        const UINT32 info = freerdp_error_info(instance);
        const UINT32 err = freerdp_get_last_error(context);
        if (stopRequested.load())
            return {core::FailureCategory::Canceled, ""};
        if (certificateRejected)
            return {core::FailureCategory::CertificateRejected, freeRdpErrorName(err)};
        if (info != 0) {
            const auto category = mapErrorInfo(info);
            if (category != core::FailureCategory::None)
                return {category, errorInfoName(info)};
        }
        auto category = mapFreeRdpError(err);
        if (phase == EndPhase::BeforeFirstFrame) {
            // O servidor fechou a conexão depois do logon, sem motivo: a
            // sessão nunca funcionou. Não é rede perdida (ROB-02, ROB-03).
            switch (category) {
            case core::FailureCategory::None:
            case core::FailureCategory::Canceled:
            case core::FailureCategory::Unknown:
            case core::FailureCategory::PortClosed:
            case core::FailureCategory::TlsHandshake:
            case core::FailureCategory::NetworkLost:
                return {core::FailureCategory::DroppedAfterLogon, freeRdpErrorName(err)};
            default:
                return {category, freeRdpErrorName(err)};
            }
        }
        const bool duringConnect = phase == EndPhase::Connecting;
        if (category == core::FailureCategory::Canceled || category == core::FailureCategory::None) {
            // Sem erro registrado: no meio da sessão, a rede caiu.
            return {duringConnect ? core::FailureCategory::Unknown : core::FailureCategory::NetworkLost,
                    freeRdpErrorName(err)};
        }
        if (!duringConnect &&
            (category == core::FailureCategory::PortClosed || category == core::FailureCategory::Unknown ||
             category == core::FailureCategory::TlsHandshake))
            category = core::FailureCategory::NetworkLost;
        return {category, freeRdpErrorName(err)};
    }

    void runLoop() {
        freerdp* instance = context->instance;

        setState(core::SessionState::Negotiating, core::FailureCategory::None, "");
        if (!freerdp_connect(instance)) {
            {
                const std::lock_guard<std::mutex> lock(lifecycleMutex);
                ended = true;
            }
            const auto [category, detail] = classifyEnd(EndPhase::Connecting);
            freerdp_disconnect(instance);
            setState(core::SessionState::Disconnected, category, detail);
            return;
        }
        {
            const std::lock_guard<std::mutex> lock(lifecycleMutex);
            connectReturned = true;
            if (firstFrame)
                setState(core::SessionState::Connected, core::FailureCategory::None, "");
        }

        auto lastPoll = std::chrono::steady_clock::now();
        while (!freerdp_shall_disconnect_context(context)) {
            HANDLE handles[MAXIMUM_WAIT_OBJECTS] = {};
            DWORD count = freerdp_get_event_handles(context, handles, MAXIMUM_WAIT_OBJECTS - 2);
            if (count == 0)
                break;
            handles[count++] = inputEvent;
            handles[count++] = stopEvent;

            const DWORD status = WaitForMultipleObjects(count, handles, FALSE, 250);
            if (status == WAIT_FAILED)
                break;
            if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0)
                break;

            drainInput();

            if (!freerdp_check_event_handles(context))
                break;

            const auto now = std::chrono::steady_clock::now();
            if (now - lastPoll >= 2s) {
                lastPoll = now;
                pollNetworkStats();
            }
        }

        // Garante que nenhuma tecla fica presa no servidor.
        {
            InputEvent release;
            release.type = InputEvent::Type::ReleaseKeys;
            enqueue(std::move(release));
            drainInput();
        }

        bool established = false;
        {
            const std::lock_guard<std::mutex> lock(lifecycleMutex);
            ended = true;
            established = firstFrame;
        }
        const auto [category, detail] =
            classifyEnd(established ? EndPhase::Established : EndPhase::BeforeFirstFrame);
        freerdp_disconnect(instance);
        setState(core::SessionState::Disconnected, category, detail);
    }
};

// ----------------------------------------------------------------------
// FreeRdpSession
// ----------------------------------------------------------------------

FreeRdpSession::FreeRdpSession() : impl_(std::make_unique<Impl>()) {}

FreeRdpSession::~FreeRdpSession() {
    stop();
}

bool FreeRdpSession::h264Available() {
    static const bool available = [] {
        H264_CONTEXT* h264 = h264_context_new(FALSE);
        const bool ok = h264 != nullptr;
        h264_context_free(h264);
        return ok;
    }();
    return available;
}

core::LibraryVersion FreeRdpSession::libraryVersion() {
    core::LibraryVersion version;
    freerdp_get_version(&version.major, &version.minor, &version.revision);
    return version;
}

UnavailableFeatures FreeRdpSession::unavailableFeatures(const core::ConnectionProfile& p) {
    UnavailableFeatures u;
    u.webAuthn = p.redirectWebAuthn && !channelAddinAvailable("rdpewa", true);
    u.cameras = !p.cameraStoreDirect.empty() && !channelAddinAvailable("rdpecam", true);
    u.usb = !p.usbDeviceStoreDirect.empty() && !channelAddinAvailable("urbdrc", true);
    u.serialPorts = p.redirectComPorts && !channelAddinAvailable("serial", false);
    return u;
}

bool FreeRdpSession::start(const core::ConnectionProfile& profile, SessionCallbacks callbacks) {
    const auto current = impl_->state.load();
    if (current != core::SessionState::Idle && current != core::SessionState::Disconnected)
        return false;
    if (impl_->context != nullptr || impl_->thread.joinable())
        stop();

    impl_->profile = profile;
    impl_->callbacks = std::move(callbacks);
    impl_->stopRequested = false;
    impl_->certificateRejected = false;
    impl_->dispReady = false;
    impl_->disp = nullptr;
    impl_->rdpdr = nullptr;
    impl_->channels = {};
    impl_->lastStats = {};
    impl_->applied = {};
    {
        const std::lock_guard<std::mutex> lock(impl_->lifecycleMutex);
        impl_->connectReturned = false;
        impl_->firstFrame = false;
        impl_->ended = false;
        impl_->firstFrameSeen = false;
    }
    {
        // Teclas e mouse de antes da conexão não valem mais; o que foi
        // copiado antes dela (ou entre duas tentativas) vale, e vai na
        // primeira lista de formatos.
        std::optional<clipboard::ClipboardContent> copied;
        {
            const std::lock_guard<std::mutex> lock(impl_->inputMutex);
            for (auto& ev : impl_->inputQueue)
                if (ev.type == InputEvent::Type::ClipboardLocal)
                    copied = std::move(ev.clipboardContent);
            impl_->inputQueue.clear();
        }
        if (copied)
            impl_->cliprdr.setLocalContent(std::move(*copied));
    }
    {
        const std::lock_guard<std::mutex> lock(impl_->pressedMutex);
        impl_->pressedKeys.clear();
    }

    impl_->closeHandles();
    impl_->inputEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    impl_->stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (impl_->inputEvent == nullptr || impl_->stopEvent == nullptr)
        return false;

    RDP_CLIENT_ENTRY_POINTS entryPoints = {};
    entryPoints.Size = sizeof(RDP_CLIENT_ENTRY_POINTS);
    entryPoints.Version = RDP_CLIENT_INTERFACE_VERSION;
    entryPoints.ContextSize = sizeof(Impl::ZenorContext);
    entryPoints.ClientNew = Impl::clientNew;
    entryPoints.ClientFree = Impl::clientFree;

    impl_->context = freerdp_client_context_new(&entryPoints);
    if (impl_->context == nullptr)
        return false;
    reinterpret_cast<Impl::ZenorContext*>(impl_->context)->impl = impl_.get();

    const bool configured = impl_->configure();
    // A senha já está nas settings do FreeRDP; não reter cópia própria.
    std::fill(impl_->password.begin(), impl_->password.end(), '\0');
    impl_->password.clear();
    if (!configured) {
        freerdp_client_context_free(impl_->context);
        impl_->context = nullptr;
        return false;
    }

    impl_->setState(core::SessionState::Connecting, core::FailureCategory::None, "");
    impl_->thread = std::thread([impl = impl_.get()] { impl->runLoop(); });
    return true;
}

void FreeRdpSession::stop() {
    impl_->stopRequested = true;
    if (impl_->context == nullptr) {
        if (impl_->thread.joinable())
            impl_->thread.join();
        return;
    }
    if (impl_->stopEvent != nullptr)
        SetEvent(impl_->stopEvent);
    freerdp_abort_connect_context(impl_->context);
    if (impl_->thread.joinable())
        impl_->thread.join();
    impl_->cliprdr.detach();
    freerdp_client_context_free(impl_->context);
    impl_->context = nullptr;
}

AppliedSettings FreeRdpSession::appliedSettings() const {
    return impl_->applied;
}

core::SessionState FreeRdpSession::state() const {
    return impl_->state.load();
}

void FreeRdpSession::sendKey(std::uint16_t scancode, bool extended, bool down) {
    {
        const std::lock_guard<std::mutex> lock(impl_->pressedMutex);
        const auto key = std::make_pair(scancode, extended);
        auto& pressed = impl_->pressedKeys;
        const auto it = std::find(pressed.begin(), pressed.end(), key);
        if (down && it == pressed.end())
            pressed.push_back(key);
        else if (!down && it != pressed.end())
            pressed.erase(it);
    }
    InputEvent ev;
    ev.type = InputEvent::Type::Key;
    ev.a = scancode;
    ev.flag1 = down;
    ev.flag2 = extended;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendPause() {
    InputEvent ev;
    ev.type = InputEvent::Type::Pause;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendUnicode(std::uint16_t utf16CodeUnit, bool down) {
    InputEvent ev;
    ev.type = InputEvent::Type::Unicode;
    ev.a = utf16CodeUnit;
    ev.flag1 = down;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendMouseMove(std::uint16_t x, std::uint16_t y) {
    InputEvent ev;
    ev.type = InputEvent::Type::MouseMove;
    ev.a = x;
    ev.b = y;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendMouseButton(MouseButton button, bool down, std::uint16_t x, std::uint16_t y) {
    InputEvent ev;
    ev.type = InputEvent::Type::MouseButton;
    ev.button = button;
    ev.flag1 = down;
    ev.a = x;
    ev.b = y;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendMouseWheel(int delta, bool horizontal, std::uint16_t x, std::uint16_t y) {
    InputEvent ev;
    ev.type = InputEvent::Type::MouseWheel;
    ev.a = x;
    ev.b = y;
    ev.c = delta;
    ev.flag1 = horizontal;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::sendFocusIn(std::uint16_t lockStates) {
    InputEvent ev;
    ev.type = InputEvent::Type::FocusIn;
    ev.a = lockStates;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::releaseAllKeys() {
    InputEvent ev;
    ev.type = InputEvent::Type::ReleaseKeys;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::setLocalClipboard(const clipboard::ClipboardContent& content) {
    InputEvent ev;
    ev.type = InputEvent::Type::ClipboardLocal;
    ev.clipboardContent = content;
    impl_->enqueue(std::move(ev));
}

std::optional<clipboard::ClipboardContent>
FreeRdpSession::fetchRemoteClipboard(clipboard::ClipboardKind kind, std::uint64_t serial,
                                     std::chrono::milliseconds timeout) {
    if (impl_->state.load() != core::SessionState::Connected)
        return std::nullopt;
    auto promise = std::make_shared<std::promise<CliprdrBridge::Result>>();
    auto future = promise->get_future();
    InputEvent ev;
    ev.type = InputEvent::Type::ClipboardFetch;
    ev.clipboardKind = kind;
    ev.clipboardSerial = serial;
    ev.clipboardPromise = std::move(promise);
    impl_->enqueue(std::move(ev));
    if (future.wait_for(timeout) != std::future_status::ready)
        return std::nullopt;
    try {
        return future.get();
    } catch (const std::future_error&) {
        return std::nullopt;
    }
}

void FreeRdpSession::requestMonitorLayout(const std::vector<SessionMonitor>& monitors) {
    InputEvent ev;
    ev.type = InputEvent::Type::MonitorLayout;
    ev.monitors = monitors;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::registerDrive(const DriveShare& drive) {
    InputEvent ev;
    ev.type = InputEvent::Type::RegisterDrive;
    ev.drive = drive;
    impl_->enqueue(std::move(ev));
}

void FreeRdpSession::setCredentials(const std::string& username, const std::string& domain,
                                    const std::string& password) {
    impl_->username = username;
    impl_->domain = domain;
    std::fill(impl_->password.begin(), impl_->password.end(), '\0');
    impl_->password = password;
}

void FreeRdpSession::setEnvironment(SessionEnvironment environment) {
    impl_->env = std::move(environment);
}

} // namespace zenor::rdp
