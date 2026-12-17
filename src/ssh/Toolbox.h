#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// --- Colar no terminal (PRD SSH, TER-06) -------------------------------------

struct PasteText {
    std::string text;     // pronto para enviar: sem controles, com CR nas quebras
    int lines = 1;        // linhas com conteúdo a enviar
    bool changed = false; // caracteres de controle foram removidos
};
// Tira tudo que o terminal remoto leria como tecla ou comando: um site pode
// esconder um ESC ou um Enter no texto copiado.
[[nodiscard]] PasteText sanitizePaste(std::string_view utf8);

// --- Comandos salvos com campos (ABA-11) ---------------------------------------

// "systemctl restart {serviço=nginx}", "{ambiente:teste|produção}", "{!senha}".
// "{{" e "}}" são chaves comuns; "${VAR}" não é campo.
struct SnippetField {
    std::string name;
    std::string defaultValue;
    std::vector<std::string> options;
    bool secret = false;
};
[[nodiscard]] std::vector<SnippetField> snippetFields(std::string_view command);
// Cada valor entra protegido para o shell, conforme as aspas em volta do campo.
[[nodiscard]] std::string expandSnippet(std::string_view command,
                                        const std::map<std::string, std::string>& values);

// --- Monitor do servidor (MON-01, MON-02) ---------------------------------------

[[nodiscard]] std::string monitorCommand(int intervalSeconds);
struct MonitorSample {
    std::uint64_t cpuBusy = 0; // contadores acumulados de /proc/stat
    std::uint64_t cpuTotal = 0;
    std::uint64_t memoryTotalKb = 0;
    std::uint64_t memoryUsedKb = 0;
    std::uint64_t diskTotalKb = 0;
    std::uint64_t diskUsedKb = 0;
    std::uint64_t netReceived = 0; // bytes acumulados, sem o loopback
    std::uint64_t netSent = 0;
    int users = 0;
    std::uint64_t uptimeSeconds = 0;
};
// Um bloco completo da saída; nulo se o servidor não é um Linux com /proc.
[[nodiscard]] std::optional<MonitorSample> parseMonitorBlock(std::string_view block);
inline constexpr std::string_view kMonitorEnd = "--zenor-fim--";

// --- Portas abertas no servidor (TUN-09) -------------------------------------------

[[nodiscard]] std::string listeningPortsCommand();
struct ListeningPort {
    std::uint16_t port = 0;
    std::string address; // onde escuta: "127.0.0.1", "0.0.0.0", "::"
    std::string program; // quando o servidor informa
};
[[nodiscard]] std::vector<ListeningPort> parseListeningPorts(std::string_view output);
// Endereço a usar no túnel para alcançar essa porta a partir do servidor.
[[nodiscard]] std::string tunnelTargetFor(const ListeningPort& port);
// "https" para as portas usuais de HTTPS; "http" para o resto.
[[nodiscard]] std::string webSchemeFor(std::uint16_t port);

// --- Integração com o shell (ARQ-07, TER-17) ------------------------------------------

// Linha a digitar no shell ("bash", "zsh", "fish") para ele informar a pasta
// e o começo e o fim de cada comando. Vazia para outros. Nada é gravado.
[[nodiscard]] std::string shellIntegrationCommand(const std::string& shell);

// Acrescenta a chave pública ao ~/.ssh/authorized_keys, sem repetir (CHV-03).
[[nodiscard]] std::string installKeyCommand(const std::string& publicKeyLine);

} // namespace zenor::ssh
