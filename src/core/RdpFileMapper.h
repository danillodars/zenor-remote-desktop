#pragma once

#include "core/ConnectionProfile.h"
#include "core/RdpFile.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::core {

struct RdpImportResult {
    ConnectionProfile profile;
    // Chaves presentes no arquivo que o Zenor não interpreta. Ficam no
    // documento para regravação fiel, e a UI as lista ao importar.
    std::vector<std::string> unrecognizedKeys;
    std::vector<std::string> warnings; // inclui avisos do parser
};

// Endereço "Computador" no formato do MSTSC: nome, nome:porta, IPv4,
// [IPv6] e [IPv6]:porta (IPv6 sem colchetes é aceito, sem porta).
struct HostAddress {
    std::string host;
    std::uint16_t port = 3389;
    bool hasPort = false;
};

class RdpFileMapper {
  public:
    static RdpImportResult toProfile(const RdpFileDocument& doc);

    // Aplica o perfil sobre um documento base alterando só o necessário:
    // linhas cujo valor não mudou ficam intactas (texto, tipo e posição);
    // texto apagado remove a linha; chave ausente no base só é acrescentada
    // se o valor difere do padrão que o MSTSC assume na ausência dela. Com
    // base vazio, produz um documento novo com as chaves usuais do MSTSC.
    static RdpFileDocument fromProfile(const ConnectionProfile& profile, RdpFileDocument base = {});

    [[nodiscard]] static bool isRecognizedKey(const std::string& key);

    [[nodiscard]] static std::optional<HostAddress> parseAddress(std::string_view address);
    // Inverso de parseAddress; omite a porta 3389 e põe IPv6 entre colchetes.
    [[nodiscard]] static std::string formatAddress(const std::string& host, std::uint16_t port);
};

} // namespace zenor::core
