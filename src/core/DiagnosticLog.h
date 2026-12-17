#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::core {

// Log de diagnóstico (PRD de robustez, DIA-01 a DIA-05).
//
// Desligado por padrão: nada é gravado em disco (NFR-08). Ligado, grava em
// <pasta>/zenor.log, com rotação para zenor.1.log ... zenor.<N-1>.log; a
// pasta fica 0700 e os arquivos 0600, abertos sem seguir links simbólicos.
//
// Nenhum segredo chega ao arquivo (DIA-02): toda linha passa por
// redactSecrets() com os segredos registrados (senhas e PINs da sessão),
// em texto e em UTF-16LE. O nível de rastreamento do FreeRDP (que despeja
// mensagens do NTLM) nunca é ligado; ver rdp/FreeRdpLog.
//
// Thread-safe: o FreeRDP escreve das threads da sessão e dos canais.
class DiagnosticLog {
  public:
    struct Config {
        std::filesystem::path directory;
        std::uintmax_t maxFileBytes = 10ULL * 1024 * 1024; // por arquivo
        int maxFiles = 5;                                  // o atual e os rotacionados
    };

    static DiagnosticLog& instance();

    DiagnosticLog() = default;
    DiagnosticLog(const DiagnosticLog&) = delete;
    DiagnosticLog& operator=(const DiagnosticLog&) = delete;
    ~DiagnosticLog();

    // Liga a gravação. Falso se a pasta ou o arquivo não puderem ser
    // criados com as permissões certas (o log continua desligado).
    bool enable(const Config& config);
    void disable();
    [[nodiscard]] bool enabled() const;
    [[nodiscard]] std::filesystem::path directory() const;
    [[nodiscard]] std::filesystem::path currentFile() const;

    // Uma linha do próprio Zenor: "data hora [tN] NÍVEL origem: texto".
    void write(std::string_view level, std::string_view source, std::string_view text);
    // Uma linha que já vem formatada (o prefixo do FreeRDP); recebe só a
    // data e o identificador da tentativa.
    void writeFormatted(std::string_view line);

    // Segredos a remover de toda linha enquanto estiverem registrados.
    // Cada addSecret precisa do seu removeSecret (contagem por cópia).
    void addSecret(const std::string& secret);
    void removeSecret(const std::string& secret);

    // Tentativa de conexão em curso (DIA-05): marca as linhas seguintes.
    std::uint64_t beginAttempt();
    [[nodiscard]] std::uint64_t currentAttempt() const;

    // O último erro mostrado ao usuário (para o relatório, DIA-04).
    void setLastError(const std::string& summary);
    [[nodiscard]] std::string lastError() const;

    // As últimas 'lines' linhas gravadas (arquivo atual e o anterior).
    [[nodiscard]] std::vector<std::string> tail(std::size_t lines) const;

  private:
    void writeLineLocked(const std::string& line);
    void rotateLocked();
    bool openLocked();
    void closeLocked();

    mutable std::mutex mutex_;
    Config config_;
    int fd_ = -1;
    std::uintmax_t size_ = 0;
    std::vector<std::string> secrets_;
    std::uint64_t attempt_ = 0;
    std::string lastError_;
};

// Troca cada ocorrência dos segredos (em texto e em UTF-16LE) por "****".
[[nodiscard]] std::string redactSecrets(std::string text, const std::vector<std::string>& secrets);

// Data e hora locais no formato do log: 2026-12-04 16:20:22.319.
[[nodiscard]] std::string logTimestamp();

} // namespace zenor::core
