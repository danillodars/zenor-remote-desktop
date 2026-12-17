#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace zenor::core {

// Diretórios do Zenor segundo o XDG Base Directory.
//  config: $XDG_CONFIG_HOME/zenor-remote-desktop  (~/.config/...)
//  cache:  $XDG_CACHE_HOME/zenor-remote-desktop   (~/.cache/...)
[[nodiscard]] std::filesystem::path configDirectory();
[[nodiscard]] std::filesystem::path cacheDirectory();
[[nodiscard]] std::filesystem::path homeDirectory();

// Lê um arquivo inteiro (binário). nullopt se não existir ou falhar.
[[nodiscard]] std::optional<std::string> readWholeFile(const std::filesystem::path& path);

// Grava de forma atômica (arquivo temporário + rename) com permissão 0600,
// criando o diretório (0700) se preciso.
bool writeFileAtomically(const std::filesystem::path& path, const std::string& bytes);

} // namespace zenor::core
