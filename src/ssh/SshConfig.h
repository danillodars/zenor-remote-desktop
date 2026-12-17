#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Leitura do ~/.ssh/config (PRD SSH, SSH-07). Só leitura: o Zenor nunca
// grava nesse arquivo. Nenhum comando de lá roda sem confirmação.
struct SshConfigHost {
    bool matched = false; // um bloco Host específico (não só "Host *") vale para o nome
    std::string hostName;
    std::uint16_t port = 0;
    std::string user;
    std::vector<std::string> identityFiles;
    std::string proxyJump;
    std::string proxyCommand;
    std::optional<bool> compression;
    std::optional<bool> forwardAgent;
    std::optional<bool> forwardX11;
    std::optional<int> serverAliveInterval;
    std::vector<std::string> ignored; // diretivas que mudam a conexão e o Zenor não aplica
};

class SshConfig {
  public:
    // Lê o arquivo (vazio = ~/.ssh/config) e os incluídos por Include.
    static SshConfig load(std::filesystem::path file = {});
    static SshConfig parse(std::string_view text);

    [[nodiscard]] SshConfigHost lookup(const std::string& alias) const;
    // Nomes sem curinga, para importar e para sugerir.
    [[nodiscard]] std::vector<std::string> aliases() const;

  private:
    struct Directive {
        std::string key; // minúsculas
        std::string value;
    };
    struct Block {
        std::vector<std::string> patterns;
        bool match = false; // bloco Match: só "Match all" é aplicado
        bool matchAll = false;
        std::vector<Directive> directives;
    };
    void parseInto(std::string_view text, const std::filesystem::path& base, int depth);

    std::vector<Block> blocks_;
};

} // namespace zenor::ssh
