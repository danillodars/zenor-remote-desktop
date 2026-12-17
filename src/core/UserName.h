#pragma once

#include <string>
#include <string_view>

namespace zenor::core {

// Nome de usuário como no diálogo "Segurança do Windows": um campo só, que
// aceita "usuario", "DOMINIO\usuario", "usuario@dominio" (UPN) e
// ".\usuario" (conta local do computador remoto).
struct UserIdentity {
    std::string user;
    std::string domain;
};

// Separa usuário e domínio. Sem domínio no texto, usa 'fallbackDomain'
// (a chave "domain" do .rdp). UPN segue inteiro no usuário, sem domínio.
[[nodiscard]] UserIdentity splitUserName(std::string_view input, std::string_view fallbackDomain = {});

// Forma exibida: "DOMINIO\usuario" ou só "usuario".
[[nodiscard]] std::string displayUserName(std::string_view user, std::string_view domain);

} // namespace zenor::core
