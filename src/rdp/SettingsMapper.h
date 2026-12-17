#pragma once

#include "core/ConnectionProfile.h"
#include "core/FreeRdpCompat.h"
#include "rdp/SessionEnvironment.h"

#include <string>
#include <vector>

struct rdp_settings; // rdpSettings do FreeRDP

namespace zenor::rdp {

// Tradução "perfil + ambiente → configurações do FreeRDP" (PRD de robustez,
// ENG-04). Função pura sobre um rdpSettings: testada sem servidor
// (tests/integration/test_settings_mapper.cpp). Única exceção: prepara o
// arquivo do cache persistente quando ele vai ser usado.

struct SessionCredentials {
    std::string username;
    std::string domain;
    std::string password;
};

// O que foi decidido além do que o perfil pede.
struct AppliedSettings {
    bool persistentBitmapCache = false;
    std::vector<std::string> workarounds; // ids dos contornos que desligaram algo
};

// 'freerdp': versão da biblioteca carregada (FreeRdpSession::libraryVersion);
// 'h264Supported': o FreeRDP carregado decodifica H.264.
[[nodiscard]] bool applySessionSettings(rdp_settings* settings, const core::ConnectionProfile& profile,
                                        const SessionEnvironment& env, const SessionCredentials& credentials,
                                        const core::LibraryVersion& freerdp, bool h264Supported,
                                        AppliedSettings* applied = nullptr);

// O FreeRDP instalado tem o plugin do canal? (dinâmico ou de dispositivo)
[[nodiscard]] bool channelAddinAvailable(const char* name, bool dynamicChannel);

} // namespace zenor::rdp
