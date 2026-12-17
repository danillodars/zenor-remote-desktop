#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zenor::core {

// Computadores usados recentemente (o "MRU" do campo Computador do MSTSC):
// os 10 mais recentes, do mais novo para o mais antigo, cada um com o
// último nome de usuário usado nele. Os de SSH têm o endereço com ssh://,
// para não se confundirem com os do Windows. Nada de senhas aqui.
class RecentConnections {
  public:
    static constexpr std::size_t kMaxEntries = 10;

    struct Entry {
        std::string address;       // como digitado no campo Computador (host[:porta])
        std::string username;      // último usuário usado nesse computador
        std::int64_t lastUsed = 0; // segundos desde 1970 (0 = desconhecido)
        std::string lastError;     // mensagem da última falha; vazio = deu certo
    };

    // file vazio = $XDG_CONFIG_HOME/zenor-remote-desktop/recent
    explicit RecentConnections(std::filesystem::path file = {});

    [[nodiscard]] const std::vector<Entry>& entries() const { return entries_; }
    [[nodiscard]] std::optional<std::string> usernameFor(const std::string& address) const;

    // Registra um uso: move para o topo (sem duplicar, ignorando maiúsculas)
    // e grava no disco.
    void touch(const std::string& address, const std::string& username);
    bool remove(const std::string& address);
    // Resultado da última tentativa de conexão (vazio = deu certo).
    void setResult(const std::string& address, const std::string& error);
    // Devolve uma entrada removida à posição em que estava (desfazer).
    void restore(const Entry& entry, std::size_t index);

    bool reload();
    bool save() const;

  private:
    std::filesystem::path file_;
    std::vector<Entry> entries_;
};

} // namespace zenor::core
