#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace zenor::core {

// Compatibilidade com o FreeRDP (PRD de robustez, CMP-01 e CMP-06).
//
// O FreeRDP é uma biblioteca do sistema: o apt a atualiza sem recompilar o
// Zenor. Por isso toda decisão aqui usa a versão da biblioteca carregada
// (freerdp_get_version), não a dos cabeçalhos da compilação.

struct LibraryVersion {
    int major = 0;
    int minor = 0;
    int revision = 0;

    [[nodiscard]] std::string toString() const;
    friend bool operator==(const LibraryVersion&, const LibraryVersion&) = default;
    friend bool operator<(const LibraryVersion& a, const LibraryVersion& b) {
        if (a.major != b.major)
            return a.major < b.major;
        if (a.minor != b.minor)
            return a.minor < b.minor;
        return a.revision < b.revision;
    }
    friend bool operator<=(const LibraryVersion& a, const LibraryVersion& b) { return !(b < a); }
};

// Recursos que um contorno pode desligar.
enum class CompatFeature : std::uint8_t {
    PersistentBitmapCache, // bitmapcachepersistenable
};

// Um defeito conhecido do FreeRDP e o que o Zenor faz para contorná-lo.
struct CompatWorkaround {
    std::string id;                           // estável, para logs e relatórios
    CompatFeature feature;                    // o que fica desligado
    LibraryVersion firstAffected;             // primeira versão com o defeito
    std::optional<LibraryVersion> firstFixed; // primeira versão corrigida; vazio = nenhuma conhecida
    std::string reason;                       // pt-BR, uma frase
    std::string reference;                    // onde está a análise
};

// A tabela completa, na ordem em que os defeitos foram encontrados.
[[nodiscard]] const std::vector<CompatWorkaround>& freeRdpWorkarounds();

// O contorno vale para esta versão?
[[nodiscard]] bool workaroundApplies(const CompatWorkaround& workaround, const LibraryVersion& version);

// Contornos ativos para a versão carregada.
[[nodiscard]] std::vector<CompatWorkaround> activeWorkarounds(const LibraryVersion& version);

// O recurso está desligado por algum contorno nesta versão? Se 'why' não
// for nulo, recebe o contorno responsável.
[[nodiscard]] bool featureDisabledByWorkaround(CompatFeature feature, const LibraryVersion& version,
                                               CompatWorkaround* why = nullptr);

// Faixa de versões do FreeRDP com que esta versão do Zenor foi testada
// (CMP-06). Fora dela o Zenor funciona, mas a ajuda avisa.
[[nodiscard]] LibraryVersion testedFreeRdpMinimum();
[[nodiscard]] LibraryVersion testedFreeRdpMaximum();
[[nodiscard]] bool freeRdpVersionTested(const LibraryVersion& version);

} // namespace zenor::core
