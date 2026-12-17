#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace zenor::security {

// Resultado da avaliação de identidade do servidor (plano §4.1 e §10: validar
// certificado, avisos de identidade, nunca desabilitar verificação por padrão).
enum class CertificateVerdict : std::uint8_t {
    Trusted,      // confiável pela cadeia do sistema ou já fixado (pinned)
    FirstContact, // primeiro contato: perguntar ao usuário
    Mismatch,     // fingerprint difere do fixado: alerta forte
};

enum class CertificateDecision : std::uint8_t {
    Reject = 0,
    AcceptOnce = 1,
    AcceptAndPin = 2,
};

struct CertificateInfo {
    std::string host;
    std::uint16_t port = 3389;
    std::string commonName;
    std::string subject;
    std::string issuer;
    std::string fingerprintSha256; // hex, sem separadores, minúsculas
    bool systemTrusted = false;    // cadeia validada pela loja do sistema

    // Detalhes para o diálogo "Exibir certificado" e a lista de erros.
    std::string validFrom;
    std::string validTo;
    std::vector<std::string> dnsNames;
    std::string pem;
    bool untrustedIssuer = false;    // a cadeia não chega a uma autoridade confiável
    bool hostnameMismatch = false;   // o nome no certificado não é o do computador
    bool forGateway = false;         // certificado do Gateway, não do computador
    std::string previousFingerprint; // em troca de certificado já confiado
};

// Armazena fingerprints aceitos por host:porta (estilo known_hosts).
class CertificatePolicy {
  public:
    // storePath vazio = $XDG_CONFIG_HOME/zenor-remote-desktop/known_hosts
    explicit CertificatePolicy(std::filesystem::path storePath = {});

    [[nodiscard]] CertificateVerdict evaluate(const CertificateInfo& info) const;

    // Aplica a decisão do usuário; AcceptAndPin grava o fingerprint.
    void apply(const CertificateInfo& info, CertificateDecision decision);

    [[nodiscard]] std::optional<std::string> pinnedFingerprint(const std::string& host,
                                                               std::uint16_t port) const;
    static std::string normalizeFingerprint(std::string fingerprint);

  private:
    void load();
    void persist() const;
    static std::string keyFor(const std::string& host, std::uint16_t port);

    std::filesystem::path path_;
    std::map<std::string, std::string> pins_; // "host:porta" -> fingerprint
};

} // namespace zenor::security
