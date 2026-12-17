#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Identidades de servidores no formato e nos arquivos do OpenSSH (PRD SSH,
// SSH-05, SSH-06, CHV-06): o que já foi aceito no terminal vale aqui, e
// vice-versa. O Zenor só acrescenta linhas ao arquivo do usuário, ou remove
// as que a pessoa escolher ou que uma troca aceita tornou inválidas.
enum class HostKeyVerdict : std::uint8_t {
    Trusted,
    Unknown, // primeiro contato
    Changed, // há outra chave guardada para este servidor
    Revoked, // marcada com @revoked: nunca pode ser aceita
};

struct HostKeyCheck {
    HostKeyVerdict verdict = HostKeyVerdict::Unknown;
    std::vector<std::string> knownFingerprints; // "SHA256:..." das guardadas (troca)
};

struct KnownHostEntry {
    std::string hosts; // como está no arquivo; "" se o nome está em hash
    std::string keyType;
    std::string fingerprint;
    std::string line; // a linha inteira (identifica a entrada ao remover)
    bool hashed = false;
    bool revoked = false;
};

class KnownHosts {
  public:
    // Vazios = ~/.ssh/known_hosts e /etc/ssh/ssh_known_hosts.
    explicit KnownHosts(std::filesystem::path userFile = {},
                        std::vector<std::filesystem::path> globalFiles = {});

    // keyBlob: a chave pública em base64, como no arquivo.
    [[nodiscard]] HostKeyCheck check(const std::string& host, std::uint16_t port, const std::string& keyType,
                                     const std::string& keyBlob) const;
    // Tipos de chave guardados para o servidor: pedidos primeiro a ele, para
    // um segundo tipo de chave não parecer uma troca.
    [[nodiscard]] std::vector<std::string> knownKeyTypes(const std::string& host, std::uint16_t port) const;

    bool add(const std::string& host, std::uint16_t port, const std::string& keyType,
             const std::string& keyBlob);
    // Troca aceita: tira as chaves antigas do servidor e guarda a nova.
    bool replace(const std::string& host, std::uint16_t port, const std::string& keyType,
                 const std::string& keyBlob);

    [[nodiscard]] std::vector<KnownHostEntry> entries() const; // só as do usuário
    bool removeLine(const std::string& line);
    [[nodiscard]] const std::filesystem::path& userFile() const { return user_; }

  private:
    bool rewriteWithout(const std::vector<std::string>& removed) const;

    std::filesystem::path user_;
    std::vector<std::filesystem::path> global_;
};

// "servidor" ou "[servidor]:2222", como o OpenSSH grava.
[[nodiscard]] std::string knownHostsName(const std::string& host, std::uint16_t port);
// "SHA256:..." de uma chave pública em base64.
[[nodiscard]] std::string publicKeyFingerprint(const std::string& keyBlobBase64);

[[nodiscard]] std::string base64Decode(std::string_view text);
[[nodiscard]] std::string base64Encode(std::string_view bytes);
// HMAC-SHA1, exigido pelo formato dos nomes em hash do known_hosts.
[[nodiscard]] std::string hmacSha1(std::string_view key, std::string_view message);

} // namespace zenor::ssh
