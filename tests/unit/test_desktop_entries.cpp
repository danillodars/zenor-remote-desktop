// Entradas .desktop: dois cliques num .rdp conectam (como no MSTSC) e
// "Abrir com > Editar conexão" abre para edição (PRD RDP-01 e RDP-08).
//
// Sem padrão definido pelo usuário, o GLib usa o primeiro aplicativo do
// mimeinfo.cache, que o update-desktop-database grava na ordem de bytes dos
// nomes de arquivo. A entrada que conecta precisa vir primeiro.
//
// Uso: test_desktop_entries <diretório data/>
#include "ztest.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path gDataDir;

struct Entry {
    std::string file;
    std::string exec;
    bool noDisplay = false;
    bool handlesRdp = false;
};

std::vector<Entry> rdpEntries() {
    std::vector<Entry> out;
    for (const auto& item : fs::directory_iterator(gDataDir)) {
        if (item.path().extension() != ".desktop")
            continue;
        Entry e;
        e.file = item.path().filename().string();
        std::ifstream in(item.path());
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("Exec=", 0) == 0)
                e.exec = line.substr(5);
            else if (line == "NoDisplay=true")
                e.noDisplay = true;
            else if (line.rfind("MimeType=", 0) == 0)
                e.handlesRdp = line.find("application/x-rdp;") != std::string::npos;
        }
        if (e.handlesRdp)
            out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.file < b.file; });
    return out;
}

} // namespace

ZTEST(dois_cliques_num_rdp_conectam) {
    const auto entries = rdpEntries();
    ZCHECK_EQ(entries.size(), 2u);
    if (entries.empty())
        return;
    // O primeiro na ordem do mimeinfo.cache é o padrão do sistema.
    ZCHECK_EQ(entries.front().file, std::string("zenor-remote-desktop.desktop"));
    ZCHECK(!entries.front().noDisplay);
    ZCHECK(entries.front().exec.find("/edit") == std::string::npos);
}

ZTEST(editar_conexao_fica_em_abrir_com) {
    const auto entries = rdpEntries();
    const auto edit = std::find_if(entries.begin(), entries.end(),
                                   [](const Entry& e) { return e.exec.find("/edit") != std::string::npos; });
    ZCHECK(edit != entries.end());
    if (edit == entries.end())
        return;
    ZCHECK(edit->noDisplay); // só em "Abrir com", não no menu
    ZCHECK(edit != entries.begin());
}

// LST-07: links ssh:// têm entrada própria, porque precisam de %u; os .rdp
// continuam com %f (um caminho, não file://).
ZTEST(links_ssh_tem_entrada_propria) {
    std::ifstream in(gDataDir / "zenor-remote-ssh.desktop");
    const std::string all((std::istreambuf_iterator<char>(in)), {});
    ZCHECK(all.find("Exec=zenor-remote-desktop %u\n") != std::string::npos);
    ZCHECK(all.find("MimeType=x-scheme-handler/ssh;\n") != std::string::npos);
    ZCHECK(all.find("NoDisplay=true") != std::string::npos);
    ZCHECK(rdpEntries().front().exec.find("%f") != std::string::npos);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <diretório data/>\n", argv[0]);
        return 2;
    }
    gDataDir = argv[1];
    return ztest::runAll();
}
