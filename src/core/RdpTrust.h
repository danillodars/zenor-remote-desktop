#pragma once

#include "core/ConnectionProfile.h"
#include "core/RdpFile.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace zenor::core {

// Recursos locais que um arquivo .rdp pode pedir. Formam a lista de caixas
// do aviso "Deseja se conectar?" que o MSTSC mostra para arquivos de origem
// desconhecida (PRD SEG-06).
enum RdpResource : std::uint32_t {
    ResourceDrives = 1U << 0,
    ResourceClipboard = 1U << 1,
    ResourcePrinters = 1U << 2,
    ResourcePorts = 1U << 3,
    ResourceSmartCards = 1U << 4,
    ResourceWebAuthn = 1U << 5,
    ResourceMicrophone = 1U << 6,
    ResourceCameras = 1U << 7,
    ResourceUsb = 1U << 8,
};

// O que a revisão de um arquivo precisa mostrar.
struct RdpReview {
    std::uint32_t resources = 0;         // RdpResource pedidos
    bool disablesServerAuth = false;     // authentication level 0
    bool requestsLegacySecurity = false; // segurança RDP sem TLS
    std::vector<std::string> drives;     // unidades pedidas, como no arquivo
    std::string gateway;                 // RD Gateway em uso (minúsculas); vazio = sem gateway
};

[[nodiscard]] RdpReview reviewFor(const ConnectionProfile& profile);

// Aplica a escolha do usuário: recursos desmarcados são desligados no
// perfil; sem 'allowNoServerAuth', o nível 0 vira 2 (avisar); sem
// 'allowLegacySecurity', a segurança RDP antiga é recusada.
void applyReviewDecision(ConnectionProfile& profile, std::uint32_t allowedResources, bool allowNoServerAuth,
                         bool allowLegacySecurity);

// Impressão digital do conteúdo de um documento .rdp, como o Zenor o
// interpreta: SHA-256 das linhas "chave:tipo:valor", na ordem. Não depende
// da codificação do arquivo, do BOM nem do tipo de quebra de linha; qualquer
// linha acrescentada, retirada ou alterada muda o resultado.
[[nodiscard]] std::string documentFingerprint(const RdpFileDocument& document);

// O que dispensa o aviso de confiança de um arquivo .rdp. Fica sempre fora
// do arquivo: nada escrito dentro de um .rdp, que pode vir de qualquer
// lugar, faz o aviso deixar de aparecer.
//
//  * "Não perguntar novamente sobre conexões com este computador": guarda,
//    por host:porta, o conjunto já aprovado: os recursos, quais unidades e
//    por qual gateway. Um arquivo que peça algo além do aprovado (outra
//    pasta, outro gateway) volta a perguntar.
//  * Arquivos próprios: os que este usuário gravou pelo Zenor com as opções
//    já revisadas, reconhecidos pela impressão digital do conteúdo. Um
//    arquivo alterado fora do Zenor, ou vindo de outra pessoa, não é
//    próprio.
class RdpTrustStore {
  public:
    // Mais impressões digitais do que isto: as mais antigas saem.
    static constexpr std::size_t kMaxOwnDocuments = 4096;

    // file vazio = $XDG_CONFIG_HOME/zenor-remote-desktop/trusted_rdp
    explicit RdpTrustStore(std::filesystem::path file = {});

    [[nodiscard]] bool covers(const std::string& target, const RdpReview& review) const;
    void remember(const std::string& target, const RdpReview& approved);
    void forget(const std::string& target);

    [[nodiscard]] bool isOwnDocument(const RdpFileDocument& document) const;
    void rememberOwnDocument(const RdpFileDocument& document);

  private:
    struct Approval {
        std::uint32_t resources = 0;
        bool noServerAuth = false;
        bool legacySecurity = false;
        std::vector<std::string> drives;
        std::string gateway;
    };
    void load();
    bool save() const;

    std::filesystem::path file_;
    std::map<std::string, Approval> approvals_;
    std::vector<std::string> ownDocuments_; // impressões digitais, da mais antiga à mais recente
};

} // namespace zenor::core
