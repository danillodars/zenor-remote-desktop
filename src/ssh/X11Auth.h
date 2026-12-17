#pragma once

#include <string>
#include <string_view>

namespace zenor::ssh {

// Encaminhamento X11 (PRD SSH, TUN-05 a TUN-07). O servidor recebe um
// cookie inventado para a sessão; o verdadeiro nunca sai deste computador e
// é trocado na primeira mensagem de cada programa.
struct X11Display {
    bool ok = false;
    std::string error;      // "no-display", "no-xauth", "no-untrusted"
    std::string socketPath; // /tmp/.X11-unix/X0
    std::string host;       // ou TCP, quando o display é remoto
    int display = 0;
    int screen = 0;
    std::string realCookie; // bytes
};

// trusted = falso pede ao servidor X um cookie restrito (extensão SECURITY).
[[nodiscard]] X11Display prepareX11(bool trusted);
// Conecta ao servidor X local; -1 em falha.
[[nodiscard]] int connectX11(const X11Display& display);
[[nodiscard]] std::string randomHex(std::size_t bytes);
[[nodiscard]] std::string hexToBytes(std::string_view hex);

// Troca o cookie na mensagem inicial do protocolo X. Devolve falso enquanto
// faltam bytes; 'rejected' quando o cookie recebido não é o da sessão.
[[nodiscard]] bool replaceX11Cookie(std::string& buffer, std::string_view fakeCookie,
                                    std::string_view realCookie, bool& rejected);

} // namespace zenor::ssh
