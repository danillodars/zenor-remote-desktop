#include "core/FreeRdpCompat.h"

namespace zenor::core {

std::string LibraryVersion::toString() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(revision);
}

const std::vector<CompatWorkaround>& freeRdpWorkarounds() {
    // Ao encontrar uma versão corrigida e validada contra um Windows,
    // preencha firstFixed: o teste de ponta a ponta da lista de chaves
    // (test_session_e2e) falha enquanto a tabela e o FreeRDP discordarem.
    static const std::vector<CompatWorkaround> table = {
        {
            "freerdp-persistent-key-list",
            CompatFeature::PersistentBitmapCache,
            {3, 33, 1},
            std::nullopt,
            "A partir da 3.33.1 o FreeRDP envia a lista de chaves do cache persistente de bitmaps com "
            "totais que o Windows recusa, e a conexão cai logo depois do logon.",
            "docs/upstream/freerdp-persistent-key-list.md",
        },
    };
    return table;
}

bool workaroundApplies(const CompatWorkaround& workaround, const LibraryVersion& version) {
    if (version < workaround.firstAffected)
        return false;
    return !workaround.firstFixed || version < *workaround.firstFixed;
}

std::vector<CompatWorkaround> activeWorkarounds(const LibraryVersion& version) {
    std::vector<CompatWorkaround> out;
    for (const auto& w : freeRdpWorkarounds())
        if (workaroundApplies(w, version))
            out.push_back(w);
    return out;
}

bool featureDisabledByWorkaround(CompatFeature feature, const LibraryVersion& version,
                                 CompatWorkaround* why) {
    for (const auto& w : freeRdpWorkarounds()) {
        if (w.feature == feature && workaroundApplies(w, version)) {
            if (why != nullptr)
                *why = w;
            return true;
        }
    }
    return false;
}

// Testado nesta versão: 3.32.x (Ubuntu 24.04 até 02/12/2026) e 3.33.1
// (Ubuntu 24.04 a partir de 03/12/2026, a do CI), contra o servidor de
// teste e contra um Windows real.
LibraryVersion testedFreeRdpMinimum() {
    return {3, 32, 0};
}

LibraryVersion testedFreeRdpMaximum() {
    return {3, 33, 1};
}

bool freeRdpVersionTested(const LibraryVersion& version) {
    return testedFreeRdpMinimum() <= version && version <= testedFreeRdpMaximum();
}

} // namespace zenor::core
