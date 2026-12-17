#include "ztest.h"

#include "core/ProfileStore.h"

#include <filesystem>
#include <fstream>

using namespace zenor::core;
namespace fs = std::filesystem;

namespace {
fs::path freshDir() {
    const auto dir = fs::temp_directory_path() / "zenor-test-profiles";
    fs::remove_all(dir);
    return dir;
}
} // namespace

ZTEST(salvar_listar_remover) {
    ProfileStore store(freshDir());

    ConnectionProfile p;
    p.name = "Servidor do Trabalho";
    p.group = "Trabalho";
    p.host = "10.1.2.3";
    p.username = "danillo";
    const auto path = store.save(p);
    ZCHECK(!path.empty());
    ZCHECK(fs::exists(path));

    const auto all = store.listAll();
    ZCHECK_EQ(all.size(), 1u);
    ZCHECK_EQ(all.front().profile.name, "Servidor do Trabalho");
    ZCHECK_EQ(all.front().profile.group, "Trabalho");
    ZCHECK_EQ(all.front().profile.host, "10.1.2.3");

    // Atualização substitui, não duplica.
    p.host = "10.9.9.9";
    store.save(p);
    const auto after = store.listAll();
    ZCHECK_EQ(after.size(), 1u);
    ZCHECK_EQ(after.front().profile.host, "10.9.9.9");

    ZCHECK(store.removeByName("Servidor do Trabalho"));
    ZCHECK_EQ(store.listAll().size(), 0u);
}

ZTEST(nome_de_arquivo_seguro) {
    ZCHECK_EQ(ProfileStore::fileNameFor("Servidor 01"), "Servidor 01.rdp");
    ZCHECK_EQ(ProfileStore::fileNameFor("a/b\\c:d"), "a_b_c_d.rdp");
    ZCHECK_EQ(ProfileStore::fileNameFor("..."), "conexao.rdp");
}

ZTEST(arquivo_rdp_externo_na_pasta_eh_listado) {
    const auto dir = freshDir();
    ProfileStore store(dir);
    // Um .rdp exportado pelo MSTSC copiado manualmente para a pasta.
    std::ofstream(dir / "do-mstsc.rdp") << "full address:s:host.externo\r\n";
    const auto all = store.listAll();
    ZCHECK_EQ(all.size(), 1u);
    ZCHECK_EQ(all.front().profile.host, "host.externo");
    // Sem "zenor name", o nome vem do arquivo.
    ZCHECK_EQ(all.front().profile.name, "do-mstsc");
}

ZTEST_MAIN()
