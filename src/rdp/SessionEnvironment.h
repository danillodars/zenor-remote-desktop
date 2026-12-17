#pragma once

#include "rdp/IRdpSession.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace zenor::rdp {

// Configuração de tempo de execução, calculada pela aplicação (não vem do
// arquivo .rdp): monitores, escala, unidades já validadas, portas etc.
struct SessionEnvironment {
    // Monitores da sessão (já selecionados e normalizados). Vazio = um só
    // monitor do tamanho de profile.desktopWidth x desktopHeight.
    std::vector<SessionMonitor> monitors;
    std::uint32_t desktopScale = 100;
    std::uint32_t deviceScale = 100;
    std::vector<DriveShare> drives; // resultado de devices::planDrives
    bool driveHotplug = false;
    std::vector<std::pair<std::string, std::string>> serialPorts; // (COMn, /dev/tty...)
    std::uint32_t keyboardLayout = 0;                             // KLID do Windows; 0 = padrão do FreeRDP
    std::string bitmapCacheFile;                                  // vazio = sem cache persistente
    // Diretório de configuração do FreeRDP (certificados que ele fixa).
    // Vazio = padrão do FreeRDP (~/.config/freerdp).
    std::string freerdpConfigPath;
    // Proxy SOCKS5 local, aberto pelo Zenor numa conexão SSH (PRD SSH,
    // SSH-09). O endereço do computador continua o verdadeiro: certificado,
    // senha e histórico são os dele. Porta 0 = sem proxy.
    std::uint16_t socksPort = 0;
    std::string socksUser;
    std::string socksPassword;
    // Contornos de defeitos do FreeRDP (core/FreeRdpCompat.h). Desligar só
    // nos testes que conferem se a tabela ainda corresponde ao FreeRDP.
    bool applyCompatWorkarounds = true;
};

} // namespace zenor::rdp
