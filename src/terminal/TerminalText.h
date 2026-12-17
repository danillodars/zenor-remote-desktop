#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace zenor::terminal {

[[nodiscard]] std::u32string toUtf32(std::string_view utf8);
[[nodiscard]] std::string toUtf8(std::u32string_view text);

// Texto vindo do servidor que aparece na interface (título, pasta): sem
// controles nem marcas que invertem a direção do texto, com limite (NFR-16).
[[nodiscard]] std::string displayText(std::string_view utf8, std::size_t maxChars = 200);

// Endereço web ou caminho sob uma posição da linha (TER-12).
struct TextLink {
    enum class Kind : std::uint8_t { Web, Path };
    Kind kind = Kind::Web;
    std::size_t start = 0; // em caracteres
    std::size_t length = 0;
    std::string target;
};
[[nodiscard]] std::optional<TextLink> linkAt(std::u32string_view line, std::size_t index);

// A linha parece um pedido de senha (ABA-07: a macro para de gravar).
[[nodiscard]] bool looksLikePasswordPrompt(std::string_view utf8Line);

// Tira as sequências de controle da saída, para o arquivo de TER-11.
// Guarda o estado entre chamadas: uma sequência pode vir cortada.
class PlainTextFilter {
  public:
    [[nodiscard]] std::string feed(std::string_view bytes);

  private:
    enum class State : std::uint8_t { Text, Escape, Csi, String, StringEscape, Charset };
    State state_ = State::Text;
};

// Conversão entre o conjunto de caracteres do servidor e UTF-8 (TER-14).
class CharsetConverter {
  public:
    // Nulo quando o sistema não conhece o conjunto.
    [[nodiscard]] static std::unique_ptr<CharsetConverter> create(const std::string& charset);
    ~CharsetConverter();
    CharsetConverter(const CharsetConverter&) = delete;
    CharsetConverter& operator=(const CharsetConverter&) = delete;

    [[nodiscard]] std::string toUtf8(std::string_view bytes);
    [[nodiscard]] std::string fromUtf8(std::string_view text);

  private:
    CharsetConverter() = default;
    struct Direction {
        void* handle = nullptr;
        std::string pending; // caractere cortado entre dois blocos
        [[nodiscard]] std::string convert(std::string_view in, std::string_view replacement);
    };
    Direction in_;
    Direction out_;
};

} // namespace zenor::terminal
