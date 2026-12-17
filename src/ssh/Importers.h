#pragma once

#include "ssh/SshConfig.h"
#include "ssh/SshProfile.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Conexão encontrada num arquivo de outro programa (PRD SSH, LST-05, LST-06).
// Senhas nunca são importadas.
struct ImportedConnection {
    enum class Kind : std::uint8_t { Ssh, Rdp, Unsupported };
    Kind kind = Kind::Ssh;
    SshProfile profile;             // SSH; no RDP valem nome, grupo, endereço, porta e usuário
    std::string sourceType;         // "Telnet", "VNC"... (sem suporte)
    std::vector<std::string> notes; // o que não veio: "key", "gateway", "command", "jump"...
};

// Exportação do MobaXterm (.mxtsessions) ou o MobaXterm.ini.
[[nodiscard]] std::vector<ImportedConnection> importMobaXterm(std::string_view bytes);
// Arquivo .reg do PuTTY no Windows.
[[nodiscard]] std::vector<ImportedConnection> importPuttyReg(std::string_view bytes);
// Pasta de sessões do PuTTY no Linux (~/.putty/sessions).
[[nodiscard]] std::vector<ImportedConnection> importPuttyDirectory(const std::filesystem::path& directory);
[[nodiscard]] std::vector<ImportedConnection> importSshConfig(const SshConfig& config);

// Descobre o formato pelo conteúdo: exportação do Zenor, MobaXterm ou PuTTY.
[[nodiscard]] std::vector<ImportedConnection> importConnections(std::string_view bytes);

// UTF-16 (com BOM), UTF-8 ou Latin-1/Windows-1252 para UTF-8.
[[nodiscard]] std::string toUtf8(std::string_view bytes);

} // namespace zenor::ssh
