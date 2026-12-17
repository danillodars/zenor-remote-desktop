// Tabela de contornos de defeitos do FreeRDP (PRD de robustez, CMP-01 e
// CMP-06): uma regra, um caso.
#include "ztest.h"

#include "core/FreeRdpCompat.h"

#include <set>

using namespace zenor;
using core::CompatFeature;
using core::LibraryVersion;

ZTEST(versoes_comparadas_por_campo) {
    ZCHECK(LibraryVersion({3, 9, 0}) < LibraryVersion({3, 10, 0}));
    ZCHECK(LibraryVersion({3, 33, 0}) < LibraryVersion({3, 33, 1}));
    ZCHECK(LibraryVersion({2, 99, 99}) < LibraryVersion({3, 0, 0}));
    ZCHECK(!(LibraryVersion({3, 33, 1}) < LibraryVersion({3, 33, 1})));
    ZCHECK(LibraryVersion({3, 33, 1}) <= LibraryVersion({3, 33, 1}));
    ZCHECK_EQ(LibraryVersion({3, 33, 1}).toString(), "3.33.1");
}

// A lista de chaves do FreeRDP 3.33.1 em diante leva totais que o Windows
// recusa: o cache persistente fica desligado nessas versões.
ZTEST(lista_de_chaves_do_cache_persistente) {
    const auto blocked = [](LibraryVersion v) {
        return core::featureDisabledByWorkaround(CompatFeature::PersistentBitmapCache, v);
    };
    ZCHECK(!blocked({3, 5, 1}));
    ZCHECK(!blocked({3, 32, 2}));
    ZCHECK(!blocked({3, 33, 0}));
    ZCHECK(blocked({3, 33, 1}));
    ZCHECK(blocked({3, 34, 0}));
    ZCHECK(blocked({3, 34, 1}));
    ZCHECK(blocked({4, 0, 0}));
    ZCHECK(!blocked({2, 99, 9}));

    core::CompatWorkaround why;
    ZCHECK(core::featureDisabledByWorkaround(CompatFeature::PersistentBitmapCache, {3, 33, 1}, &why));
    ZCHECK_EQ(why.id, "freerdp-persistent-key-list");
    ZCHECK(!why.reason.empty());
    ZCHECK(!why.reference.empty());
}

ZTEST(contorno_com_versao_corrigida) {
    core::CompatWorkaround w;
    w.feature = CompatFeature::PersistentBitmapCache;
    w.firstAffected = {3, 33, 1};
    ZCHECK(core::workaroundApplies(w, {3, 40, 0})); // sem correção conhecida
    w.firstFixed = LibraryVersion{3, 35, 0};
    ZCHECK(core::workaroundApplies(w, {3, 34, 9}));
    ZCHECK(!core::workaroundApplies(w, {3, 35, 0}));
    ZCHECK(!core::workaroundApplies(w, {3, 33, 0}));
}

ZTEST(tabela_consistente) {
    std::set<std::string> ids;
    for (const auto& w : core::freeRdpWorkarounds()) {
        ZCHECK(ids.insert(w.id).second); // ids únicos
        ZCHECK(!w.reason.empty());
        ZCHECK(!w.reference.empty());
        if (w.firstFixed)
            ZCHECK(w.firstAffected < *w.firstFixed);
    }
    ZCHECK_EQ(core::activeWorkarounds({3, 32, 2}).size(), 0u);
    ZCHECK_EQ(core::activeWorkarounds({3, 33, 1}).size(), 1u);
}

ZTEST(faixa_testada) {
    ZCHECK(core::testedFreeRdpMinimum() <= core::testedFreeRdpMaximum());
    ZCHECK(core::freeRdpVersionTested({3, 32, 2}));
    ZCHECK(core::freeRdpVersionTested({3, 33, 1}));
    ZCHECK(!core::freeRdpVersionTested({3, 9, 0}));
    ZCHECK(!core::freeRdpVersionTested({3, 34, 0}));
}

ZTEST_MAIN()
