#pragma once

#include <string>
#include <string_view>

namespace zenor::core {

// SHA-256 (FIPS 180-4) dos bytes, em hexadecimal minúsculo (64 caracteres).
// Usado para reconhecer o conteúdo de arquivos .rdp já revisados (RdpTrust);
// fica no núcleo para não depender de Qt nem do FreeRDP.
[[nodiscard]] std::string sha256Hex(std::string_view bytes);

} // namespace zenor::core
