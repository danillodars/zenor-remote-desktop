#pragma once

#include "core/FreeRdpCompat.h"
#include "rdp/IRdpSession.h"
#include "rdp/SessionEnvironment.h"
#include "rdp/SettingsMapper.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace zenor::rdp {

// Implementação de IRdpSession sobre FreeRDP 3 (integração por biblioteca,
// não subprocesso). Os tipos do FreeRDP ficam confinados ao .cpp.
//
// Modelo de threads: a conexão e o loop de eventos rodam em uma thread
// própria; a injeção de entrada é enfileirada e drenada nessa thread; os
// callbacks são invocados a partir dela (a GUI faz o reencaminhamento).
class FreeRdpSession final : public IRdpSession {
  public:
    FreeRdpSession();
    ~FreeRdpSession() override;

    FreeRdpSession(const FreeRdpSession&) = delete;
    FreeRdpSession& operator=(const FreeRdpSession&) = delete;

    bool start(const core::ConnectionProfile& profile, SessionCallbacks callbacks) override;
    void stop() override;
    [[nodiscard]] core::SessionState state() const override;

    void sendKey(std::uint16_t scancode, bool extended, bool down) override;
    void sendPause() override;
    void sendUnicode(std::uint16_t utf16CodeUnit, bool down) override;
    void sendMouseMove(std::uint16_t x, std::uint16_t y) override;
    void sendMouseButton(MouseButton button, bool down, std::uint16_t x, std::uint16_t y) override;
    void sendMouseWheel(int delta, bool horizontal, std::uint16_t x, std::uint16_t y) override;
    void sendFocusIn(std::uint16_t lockStates) override;
    void releaseAllKeys() override;

    void setLocalClipboard(const clipboard::ClipboardContent& content) override;
    std::optional<clipboard::ClipboardContent>
    fetchRemoteClipboard(clipboard::ClipboardKind kind, std::uint64_t serial,
                         std::chrono::milliseconds timeout) override;

    void requestMonitorLayout(const std::vector<SessionMonitor>& monitors) override;
    void registerDrive(const DriveShare& drive) override;

    // Credenciais para a conexão atual (não persistidas aqui). Definir antes
    // de start(); a senha é limpa da memória do adaptador após o uso.
    void setCredentials(const std::string& username, const std::string& domain, const std::string& password);
    void setEnvironment(SessionEnvironment environment);

    // Recursos pedidos que esta instalação do FreeRDP não oferece.
    [[nodiscard]] static UnavailableFeatures unavailableFeatures(const core::ConnectionProfile& profile);
    // O FreeRDP instalado decodifica H.264 (AVC420/444)?
    [[nodiscard]] static bool h264Available();
    // Versão da biblioteca FreeRDP carregada agora (não a dos cabeçalhos).
    [[nodiscard]] static core::LibraryVersion libraryVersion();
    // O que start() decidiu além do perfil (cache persistente, contornos
    // aplicados). Válido depois de start(), na mesma thread.
    [[nodiscard]] AppliedSettings appliedSettings() const;

    struct Impl;

  private:
    std::unique_ptr<Impl> impl_;
};

} // namespace zenor::rdp
