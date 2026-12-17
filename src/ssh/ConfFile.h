#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace zenor::ssh {

// Registro "chave=valor" dos arquivos do SSH (conexões, túneis, macros e
// comandos salvos). Linhas que o Zenor não conhece (chaves de uma versão
// mais nova, comentários) continuam no lugar ao regravar.
class ConfRecord {
  public:
    [[nodiscard]] std::string get(std::string_view key, std::string fallback = {}) const;
    [[nodiscard]] bool has(std::string_view key) const;
    [[nodiscard]] int getInt(std::string_view key, int fallback) const;
    [[nodiscard]] bool getBool(std::string_view key, bool fallback) const;
    [[nodiscard]] std::vector<std::string> getAll(std::string_view key) const;

    void set(std::string_view key, std::string_view value);
    void setInt(std::string_view key, int value) { set(key, std::to_string(value)); }
    void setBool(std::string_view key, bool value) { set(key, value ? "1" : "0"); }
    void setAll(std::string_view key, const std::vector<std::string>& values);
    void remove(std::string_view key);

    void addRaw(std::string line) { lines_.push_back({{}, std::move(line)}); }
    void add(std::string key, std::string value) { lines_.push_back({std::move(key), std::move(value)}); }
    [[nodiscard]] std::string toText() const;
    [[nodiscard]] bool empty() const { return lines_.empty(); }

  private:
    // Chave vazia = linha mantida como está (comentário, linha em branco).
    std::vector<std::pair<std::string, std::string>> lines_;
};

[[nodiscard]] ConfRecord parseConfRecord(std::string_view text);

// Arquivo com vários registros, cada um começando por "[nome]".
struct ConfSection {
    std::string title;
    ConfRecord record;
};
[[nodiscard]] std::vector<ConfSection> parseConfSections(std::string_view text);
[[nodiscard]] std::string confSectionsToText(const std::vector<ConfSection>& sections);

// Utilidades de texto usadas pelos leitores de configuração.
[[nodiscard]] std::vector<std::string> splitLines(std::string_view text);
[[nodiscard]] std::string trimmed(std::string_view text);
[[nodiscard]] std::string lowered(std::string_view text);

} // namespace zenor::ssh
