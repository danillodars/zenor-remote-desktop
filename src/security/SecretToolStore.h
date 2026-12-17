#pragma once

#include "security/ICredentialStore.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>

namespace zenor::security {

// Backend baseado no utilitário `secret-tool` (libsecret), que conversa com o
// Secret Service (GNOME Keyring, KWallet etc.).
//
// Racional: integra o cofre do sistema sem vínculo de compilação com glib.
// O segredo trafega exclusivamente por stdin/stdout do processo filho — nunca
// em argv (visível em /proc) nem em variáveis de ambiente.
class SecretToolStore final : public ICredentialStore {
  public:
    // Tempo para uma operação, contando o usuário digitar a senha do
    // chaveiro. Depois dele o secret-tool é encerrado.
    static constexpr std::chrono::milliseconds kDefaultTimeout = std::chrono::minutes(2);

    explicit SecretToolStore(std::chrono::milliseconds timeout = kDefaultTimeout) : timeout_(timeout) {}

    bool store(const std::string& target, const std::string& username, const std::string& secret) override;
    std::optional<StoredCredential> lookup(const std::string& target) override;
    std::optional<std::string> lookupUsername(const std::string& target) override;
    bool erase(const std::string& target) override;

    // O utilitário existe e o Secret Service responde. O resultado da sondagem
    // fica em cache (uma consulta por execução do aplicativo).
    [[nodiscard]] bool available() const override;
    void cancel() override { canceled_ = true; }

  private:
    std::chrono::milliseconds timeout_;
    std::atomic<bool> canceled_{false};
    mutable std::once_flag probed_;
    mutable bool available_ = false;
};

} // namespace zenor::security
