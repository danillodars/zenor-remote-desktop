#pragma once

#include <optional>
#include <string>

namespace zenor::security {

struct StoredCredential {
    std::string username;
    std::string secret;
};

// Cofre de credenciais: persistir apenas em cofre seguro, com autorização
// do usuário; nunca texto claro em disco ou logs. Como o MSTSC, guarda uma
// credencial por computador ("Lembrar-me" substitui a anterior).
//
// As operações bloqueiam (o usuário pode ter de desbloquear o chaveiro):
// nunca na thread da interface. Uma por vez; só cancel() vale de outra thread.
class ICredentialStore {
  public:
    virtual ~ICredentialStore() = default;

    // target: chave estável "host:porta" (ConnectionProfile::targetKey()).
    // Se falhar, a credencial anterior continua valendo.
    virtual bool store(const std::string& target, const std::string& username, const std::string& secret) = 0;
    virtual std::optional<StoredCredential> lookup(const std::string& target) = 0;
    // Só o usuário da credencial salva, sem ler a senha quando possível.
    virtual std::optional<std::string> lookupUsername(const std::string& target) = 0;
    virtual bool erase(const std::string& target) = 0;
    [[nodiscard]] virtual bool available() const = 0;
    // Interrompe a operação em andamento e as próximas (fim do programa).
    virtual void cancel() = 0;
};

} // namespace zenor::security
