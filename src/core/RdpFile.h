#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::core {

// Uma linha "chave:tipo:valor" de um arquivo .rdp.
// Tipos do MSTSC: 's' (string), 'i' (inteiro), 'b' (blob hexadecimal).
struct RdpFileEntry {
    std::string key;
    char type = 's';
    std::string value;
};

// Codificação de saída na serialização.
enum class RdpFileEncoding : std::uint8_t {
    Utf8,    // sem BOM; aceito pelo MSTSC moderno e pelo FreeRDP
    Utf16Le, // com BOM; formato gravado pelo MSTSC
};

// Documento .rdp: preserva ordem e chaves desconhecidas para round-trip fiel.
// A interpretação semântica fica em RdpFileMapper.
class RdpFileDocument {
  public:
    // Aceita UTF-16LE/BE (com BOM), UTF-8 (com ou sem BOM) e ASCII; CRLF ou LF.
    // Linhas malformadas são ignoradas e registradas em warnings().
    static RdpFileDocument parse(std::string_view bytes);

    [[nodiscard]] const std::vector<RdpFileEntry>& entries() const { return entries_; }
    [[nodiscard]] const std::vector<std::string>& warnings() const { return warnings_; }
    [[nodiscard]] bool empty() const { return entries_.empty(); }

    // Codificação detectada na leitura (UTF-8 para documentos novos). Serve
    // para regravar um arquivo existente no mesmo formato em que veio.
    [[nodiscard]] RdpFileEncoding sourceEncoding() const { return sourceEncoding_; }

    // Arquivos assinados pelo RDS trazem "signature" e "signscope". Qualquer
    // alteração invalida a assinatura; quem grava deve removê-las.
    [[nodiscard]] bool hasSignature() const;
    bool removeSignature();

    // Busca sem distinção de maiúsculas (o MSTSC trata chaves assim).
    [[nodiscard]] std::optional<std::string> getString(std::string_view key) const;
    [[nodiscard]] std::optional<std::int64_t> getInt(std::string_view key) const;

    // Substitui a entrada existente (mantendo a posição) ou acrescenta ao final.
    void setString(std::string_view key, std::string_view value);
    void setInt(std::string_view key, std::int64_t value);
    void remove(std::string_view key);
    [[nodiscard]] bool contains(std::string_view key) const;

    [[nodiscard]] std::string serialize(RdpFileEncoding encoding = RdpFileEncoding::Utf8) const;

  private:
    [[nodiscard]] const RdpFileEntry* find(std::string_view key) const;
    RdpFileEntry* find(std::string_view key);

    std::vector<RdpFileEntry> entries_;
    std::vector<std::string> warnings_;
    RdpFileEncoding sourceEncoding_ = RdpFileEncoding::Utf8;
};

// Utilidades de codificação expostas para teste.
namespace text {
std::string utf16LeToUtf8(std::string_view bytes); // sem BOM
std::string utf8ToUtf16Le(std::string_view utf8);  // sem BOM
bool equalsIgnoreAsciiCase(std::string_view a, std::string_view b);
} // namespace text

} // namespace zenor::core
