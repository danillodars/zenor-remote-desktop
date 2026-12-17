#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace zenor::core {

// Opções de linha de comando no formato do mstsc.exe:
//   zenor-remote-desktop [arquivo.rdp] [/v:computador[:porta]] [/g:gateway]
//       [/admin] [/f] [/w:largura /h:altura] [/public] [/span] [/multimon]
//       [/ssh:usuario@servidor[:porta]] [/l] [/prompt] [/restrictedAdmin] [/remoteGuard] [/log] [/edit
//       arquivo.rdp] [/?]
// Também aceita "-opção" e "--opção=valor". Opções do Qt (-platform,
// -style...) não chegam aqui: o QGuiApplication as remove antes.
struct CommandLineOptions {
    std::string connectionFile; // arquivo.rdp (abrir e conectar)
    std::string editFile;       // /edit arquivo.rdp (abrir sem conectar)
    std::string server;         // /v (pode conter :porta)
    std::string ssh;            // /ssh:usuario@servidor[:porta]
    std::string sshLink;        // ssh://...: aberto por um link, pede confirmação
    std::string gateway;        // /g (só vale junto de /v)
    bool admin = false;
    bool fullscreen = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool publicMode = false;
    bool span = false;
    bool multimon = false;
    bool listMonitors = false;
    bool prompt = false;
    bool restrictedAdmin = false;
    bool remoteGuard = false;
    bool diagnosticLog = false; // /log: grava o log de diagnóstico nesta execução
    bool help = false;

    std::vector<std::string> errors; // opções desconhecidas ou malformadas

    // Há algo para conectar já na abertura?
    [[nodiscard]] bool wantsConnection() const {
        return !connectionFile.empty() || !server.empty() || wantsSsh();
    }
    [[nodiscard]] bool wantsSsh() const { return !ssh.empty() || !sshLink.empty(); }
};

[[nodiscard]] CommandLineOptions parseCommandLine(const std::vector<std::string>& args);

// Texto de uso (equivalente ao diálogo de /? do mstsc), em pt-BR.
[[nodiscard]] std::string commandLineUsage();

} // namespace zenor::core
