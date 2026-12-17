#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Túneis, macros e comandos salvos (PRD SSH, seção 9.3): arquivos de texto
// 0600 na pasta de configuração, um item por seção "[nome]". O que uma
// versão mais nova acrescentar a um item é mantido ao regravar.

// --- Túneis (TUN-01, TUN-02) ---------------------------------------------------

enum class TunnelStart : std::uint8_t { Manual = 0, WithApp = 1, WithSession = 2 };

struct SavedTunnel {
    std::string name;
    std::string connection; // nome da conexão SSH salva
    int kind = 0;           // TunnelKind: 0 local, 1 remoto, 2 dinâmico
    std::string bindAddress = "127.0.0.1";
    std::uint16_t listenPort = 0;
    std::string targetHost;
    std::uint16_t targetPort = 0;
    TunnelStart start = TunnelStart::Manual;
    bool autoReconnect = true;

    // Escuta além deste computador (TUN-03).
    [[nodiscard]] bool exposed() const;
    // "name", "connection", "listen-port", "bind", "target"; vazio = válido.
    [[nodiscard]] std::string problem() const;
    bool operator==(const SavedTunnel&) const = default;
};

[[nodiscard]] std::vector<SavedTunnel> loadTunnels(const std::filesystem::path& file = {});
bool saveTunnels(const std::vector<SavedTunnel>& tunnels, const std::filesystem::path& file = {});

// --- Macros (ABA-07) -------------------------------------------------------------

// Uma tecla ou um trecho de texto. 'key' usa os nomes de kMacroKeys.
struct MacroStep {
    std::string text; // vazio quando é tecla
    std::string key;
    std::uint8_t modifiers = 0; // terminal::Modifier
    bool operator==(const MacroStep&) const = default;
};

// O texto que a pessoa edita: "ls -la<Enter>", "<Ctrl+C>", "<Shift+Tab>".
// Um "<" comum vira "<<". Um "<...>" que não é tecla fica como texto.
[[nodiscard]] std::string macroToText(const std::vector<MacroStep>& steps);
[[nodiscard]] std::vector<MacroStep> macroFromText(std::string_view text);
void appendMacroText(std::vector<MacroStep>& steps, std::string_view text);

struct SavedMacro {
    std::string name;
    std::string text;     // no formato de macroToText
    std::string shortcut; // "Ctrl+Alt+1" ou vazio
    bool operator==(const SavedMacro&) const = default;
};
[[nodiscard]] std::vector<SavedMacro> loadMacros(const std::filesystem::path& file = {});
bool saveMacros(const std::vector<SavedMacro>& macros, const std::filesystem::path& file = {});

// --- Comandos salvos (ABA-11) -------------------------------------------------------

struct SavedCommand {
    std::string name;
    std::string description;
    std::string group;
    std::string command; // com campos; ver snippetFields
    bool operator==(const SavedCommand&) const = default;
};
[[nodiscard]] std::vector<SavedCommand> loadCommands(const std::filesystem::path& file = {});
bool saveCommands(const std::vector<SavedCommand>& commands, const std::filesystem::path& file = {});

// Grupos marcados como produção (LST-11): valem para as conexões do grupo e
// dos grupos dentro dele.
[[nodiscard]] bool groupCovers(const std::vector<std::string>& groups, const std::string& group);

// Quebras de linha numa linha só: "\n" e "\\".
[[nodiscard]] std::string escapeLines(std::string_view text);
[[nodiscard]] std::string unescapeLines(std::string_view text);

} // namespace zenor::ssh
