#pragma once

#include "core/ConnectionProfile.h"
#include "core/RdpFile.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zenor::core {

// Persistência de conexões salvas. Cada perfil é um arquivo .rdp no diretório
// de configuração (as preferências Zenor usam chaves "zenor *"), o que torna
// cada favorito diretamente exportável/importável pelo MSTSC.
// Nenhuma senha é gravada aqui: credenciais vão ao cofre do sistema.
class ProfileStore {
  public:
    // baseDir vazio = XDG: $XDG_CONFIG_HOME/zenor-remote-desktop/connections
    explicit ProfileStore(std::filesystem::path baseDir = {});

    [[nodiscard]] const std::filesystem::path& directory() const { return dir_; }

    struct Saved {
        ConnectionProfile profile;
        RdpFileDocument document; // conteúdo lido (base para regravação fiel)
        std::filesystem::path file;
    };

    [[nodiscard]] std::vector<Saved> listAll() const;
    [[nodiscard]] std::optional<Saved> findByName(const std::string& name) const;

    // Grava (cria ou substitui pelo nome) aplicando o perfil sobre 'base'
    // (tipicamente o arquivo importado) ou, sem base, sobre o arquivo já
    // salvo com o mesmo nome. Retorna o caminho gravado (vazio em falha).
    std::filesystem::path save(const ConnectionProfile& profile, const RdpFileDocument* base = nullptr);
    bool removeByName(const std::string& name);

    // Nome de arquivo seguro derivado do nome do perfil. Acentos e letras de
    // qualquer alfabeto são mantidos; só separadores, controles e símbolos
    // proibidos no Windows viram "_".
    [[nodiscard]] static std::string fileNameFor(const std::string& profileName);

    // Lê um .rdp qualquer (favorito, Default.rdp ou arquivo do usuário).
    [[nodiscard]] static std::optional<RdpFileDocument> readDocument(const std::filesystem::path& file);
    // Grava um .rdp de forma atômica, com permissão 0600.
    static bool writeDocument(const std::filesystem::path& file, const RdpFileDocument& document,
                              RdpFileEncoding encoding);

  private:
    std::filesystem::path dir_;
};

} // namespace zenor::core
