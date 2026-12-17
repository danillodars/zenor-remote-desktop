#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zenor::ssh {

// Chaves da pessoa em ~/.ssh (PRD SSH, CHV-01 a CHV-04).
struct KeyInfo {
    std::filesystem::path file;
    std::string type;        // "ssh-ed25519", "ssh-rsa"...
    std::string fingerprint; // "SHA256:..."; vazio se só a frase revela
    std::string comment;
    std::string publicLine; // a linha do .pub
    bool hasPassphrase = false;
};

enum class KeyKind : std::uint8_t { Ed25519, Rsa3072, Rsa4096 };

[[nodiscard]] std::vector<KeyInfo> listKeys(std::filesystem::path directory = {});

// Nunca substitui um arquivo. Erro: "exists", "invalid-name", "write".
[[nodiscard]] std::string generateKey(const std::filesystem::path& file, KeyKind kind,
                                      const std::string& passphrase, const std::string& comment);

// .ppk do PuTTY e do MobaKeyGen (versões 2 e 3) para o formato do OpenSSH, e
// de volta, pelo puttygen do sistema (pacote putty-tools). A frase vai por um
// descritor, nunca por argumento nem arquivo. Erro: "exists",
// "no-puttygen", "passphrase", "invalid".
[[nodiscard]] std::string importPpk(const std::filesystem::path& ppk,
                                    const std::filesystem::path& destination, const std::string& passphrase);
[[nodiscard]] bool ppkNeedsPassphrase(const std::filesystem::path& ppk);

} // namespace zenor::ssh
