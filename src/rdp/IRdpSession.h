#pragma once

#include "clipboard/ClipboardContent.h"
#include "core/ConnectionProfile.h"
#include "core/Diagnostics.h"
#include "display/MonitorLayout.h"
#include "security/CertificatePolicy.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace zenor::rdp {

struct DirtyRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

// Quadro pronto para apresentação. O buffer pertence à sessão e só é válido
// durante a chamada do callback (a GUI copia as regiões sujas).
struct FrameView {
    const std::uint8_t* data = nullptr; // BGRX32, linha a linha
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t stride = 0; // bytes por linha
    std::vector<DirtyRect> dirty;
};

// Para que serve o pedido de credenciais.
enum class AuthPurpose : std::uint8_t { Computer, Gateway, SmartcardPin };

struct AuthRequest {
    std::string username; // entrada: valor atual; saída: valor escolhido
    std::string domain;
    std::string password;
    AuthPurpose purpose = AuthPurpose::Computer;
};

// Forma do cursor enviada pelo servidor (BGRA 32 bits, pré-multiplicado não).
struct PointerShape {
    std::vector<std::uint8_t> bgra;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t hotspotX = 0;
    std::uint32_t hotspotY = 0;
};

enum class PointerKind : std::uint8_t { Shape, Hidden, SystemDefault };

// Qualidade da rede medida pelo servidor (0 = ainda desconhecida).
struct NetworkStats {
    std::uint32_t averageRttMs = 0;
    std::uint32_t baseRttMs = 0;
    std::uint32_t bandwidthKbps = 0;
};

// Canais efetivamente abertos pelo servidor (PRD REC-06).
struct ChannelStatus {
    bool clipboard = false;         // cliprdr pronto (o servidor permitiu)
    bool deviceRedirection = false; // rdpdr (unidades, impressoras, cartões, portas)
    bool audioPlayback = false;     // rdpsnd
    bool audioCapture = false;      // audin
    bool displayControl = false;    // redimensionamento dinâmico
    bool graphicsPipeline = false;  // RDPGFX
};

// Recursos pedidos que a biblioteca instalada não oferece (canal ausente).
struct UnavailableFeatures {
    bool webAuthn = false;
    bool cameras = false;
    bool usb = false;
    bool serialPorts = false;
};

// Um monitor da sessão, em pixels do desktop remoto (origem 0,0 no topo
// esquerdo do conjunto).
struct SessionMonitor {
    display::Rect geometry;
    bool primary = false;
    std::uint32_t desktopScale = 100;
    std::uint32_t deviceScale = 100;
};

// Unidade compartilhada (nome visto no Windows e caminho local).
struct DriveShare {
    std::string name;
    std::string path;
};

// Callbacks da sessão. ATENÇÃO: todos são invocados na thread da sessão RDP;
// a camada de UI é responsável por repassar para a thread da interface.
// onVerifyCertificate e onAuthenticate são bloqueantes (a thread da sessão
// aguarda a resposta do usuário).
struct SessionCallbacks {
    std::function<void(const FrameView&)> onFrame;
    std::function<void(core::SessionState, core::FailureCategory, const std::string& detail)> onStateChanged;
    std::function<void(std::uint32_t width, std::uint32_t height)> onDesktopResized;
    std::function<security::CertificateDecision(const security::CertificateInfo&,
                                                security::CertificateVerdict)>
        onVerifyCertificate;
    std::function<bool(AuthRequest&)> onAuthenticate; // false = cancelar conexão
    std::function<void(const clipboard::RemoteClipboardFormats&)> onRemoteClipboardFormats;
    std::function<void(PointerKind, const PointerShape*)> onPointer;
    std::function<void(std::uint32_t x, std::uint32_t y)> onPointerPosition;
    std::function<void(const NetworkStats&)> onNetworkStats;
    std::function<void(const ChannelStatus&)> onChannelStatus;
    std::function<void(const std::string& name, bool ok)> onDriveRegistered;
};

// Botões do mouse para injeção de entrada.
enum class MouseButton : std::uint8_t { Left, Right, Middle, X1, X2 };

// Estado de Caps/Num/Scroll Lock enviado na sincronização (TS_SYNC_EVENT).
enum LockState : std::uint16_t {
    LockScroll = 0x01,
    LockNum = 0x02,
    LockCaps = 0x04,
    LockKana = 0x08,
};

// Interface do adaptador de protocolo.
class IRdpSession {
  public:
    virtual ~IRdpSession() = default;

    // Inicia a conexão em thread própria; retorna imediatamente.
    virtual bool start(const core::ConnectionProfile& profile, SessionCallbacks callbacks) = 0;
    // Encerra e aguarda a thread da sessão.
    virtual void stop() = 0;
    [[nodiscard]] virtual core::SessionState state() const = 0;

    // Entrada (thread-safe; enfileirada para a thread da sessão).
    virtual void sendKey(std::uint16_t scancode, bool extended, bool down) = 0;
    virtual void sendPause() = 0;
    virtual void sendUnicode(std::uint16_t utf16CodeUnit, bool down) = 0;
    virtual void sendMouseMove(std::uint16_t x, std::uint16_t y) = 0;
    virtual void sendMouseButton(MouseButton button, bool down, std::uint16_t x, std::uint16_t y) = 0;
    // delta na convenção do RDP (positivo = para cima / para a direita).
    virtual void sendMouseWheel(int delta, bool horizontal, std::uint16_t x, std::uint16_t y) = 0;
    // Foco ganho: sincroniza Caps/Num/Scroll Lock como o mstsc (LockState).
    virtual void sendFocusIn(std::uint16_t lockStates) = 0;
    // Libera todas as teclas pressionadas no servidor (foco perdido/desconexão).
    virtual void releaseAllKeys() = 0;

    // Área de transferência local -> remota (anuncia os formatos).
    virtual void setLocalClipboard(const clipboard::ClipboardContent& content) = 0;
    // Remota -> local, sob demanda: busca um formato anunciado. Bloqueia até
    // a resposta ou o tempo limite (não chamar na thread da sessão).
    virtual std::optional<clipboard::ClipboardContent>
    fetchRemoteClipboard(clipboard::ClipboardKind kind, std::uint64_t serial,
                         std::chrono::milliseconds timeout) = 0;

    // Redimensionamento dinâmico (canal de controle de exibição), quando
    // negociado. Pedidos anteriores à negociação ficam guardados.
    virtual void requestMonitorLayout(const std::vector<SessionMonitor>& monitors) = 0;

    // Compartilha uma pasta com a sessão já conectada (canal rdpdr).
    virtual void registerDrive(const DriveShare& drive) = 0;
};

} // namespace zenor::rdp
