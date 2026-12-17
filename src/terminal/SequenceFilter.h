#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace zenor::terminal {

// Passa à libvterm só sequências inteiras, bem formadas e que o Zenor usa
// (PRD SSH, NFR-16). A 0.3.3 dos repositórios escreve fora da memória com
// parâmetros demais (CSI), linhas de largura dupla (DECDWL), repetição (REP)
// e caracteres de controle C1 em UTF-8: um servidor malicioso poderia explorar isso. Encontrado pelo teste
// "entrada_aleatoria" com AddressSanitizer.
class SequenceFilter {
  public:
    // O que pode ser entregue agora; o resto de uma sequência cortada espera
    // o próximo bloco.
    [[nodiscard]] std::string feed(std::string_view bytes);

  private:
    enum class State : std::uint8_t { Text, Escape, Intermediate, Csi, String, StringEscape };

    void text(std::string_view run, std::string& out);
    void character(std::string_view bytes, std::string& out);
    void escape(char c, std::string& out);
    void csi(char final, std::string& out);
    void sgr(std::string_view params, std::string& out) const;
    void string(std::string& out);

    State state_ = State::Text;
    std::string sequence_; // parâmetros do CSI ou corpo da cadeia
    char kind_ = 0;        // ']' ou 'P'; 0 = cadeia a ignorar
    bool overflow_ = false;
    std::string partial_; // começo de um caractere UTF-8 cortado
    std::string last_;    // último caractere escrito, para o REP
    int combining_ = 0;   // marcas seguidas sobre o mesmo caractere
};

} // namespace zenor::terminal
