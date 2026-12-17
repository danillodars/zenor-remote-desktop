// Linha de comando, histórico, usuário, unidades, confiança e geometria
// (PRD RDP-02, CON-03, SEG-01, SEG-06, SEG-08, TEL-01, TEL-04, TEL-10).
#include "ztest.h"

#include "core/CommandLine.h"
#include "core/RdpTrust.h"
#include "core/RecentConnections.h"
#include "core/UserName.h"
#include "devices/DriveRedirection.h"
#include "display/DisplayGeometry.h"

#include <filesystem>
#include <fstream>

using namespace zenor;
namespace fs = std::filesystem;

ZTEST(linha_de_comando_ssh) {
    auto o = core::parseCommandLine({"/ssh:ana@servidor:2222"});
    ZCHECK_EQ(o.ssh, std::string("ana@servidor:2222"));
    ZCHECK(o.wantsSsh() && o.errors.empty());
    o = core::parseCommandLine({"ssh://ana@servidor"});
    ZCHECK_EQ(o.sshLink, std::string("ssh://ana@servidor"));
    ZCHECK(o.connectionFile.empty() && o.wantsConnection());
    o = core::parseCommandLine({"/ssh"});
    ZCHECK_EQ(o.errors.size(), std::size_t{1});
}

ZTEST(linha_de_comando_do_mstsc) {
    auto o = core::parseCommandLine({"/v:servidor01:3390", "/f", "/admin", "/prompt"});
    ZCHECK_EQ(o.server, "servidor01:3390");
    ZCHECK(o.fullscreen && o.admin && o.prompt);
    ZCHECK(o.errors.empty());
    ZCHECK(o.wantsConnection());

    o = core::parseCommandLine({"/home/u/Área de Trabalho/srv.rdp", "/w:1280", "/h:720", "/multimon"});
    ZCHECK_EQ(o.connectionFile, "/home/u/Área de Trabalho/srv.rdp");
    ZCHECK_EQ(o.width, 1280u);
    ZCHECK_EQ(o.height, 720u);
    ZCHECK(o.multimon);

    o = core::parseCommandLine({"/edit", "a.rdp"});
    ZCHECK_EQ(o.editFile, "a.rdp");
    ZCHECK(!o.wantsConnection());

    o = core::parseCommandLine({"--v=host", "--fullscreen", "-public", "/restrictedAdmin"});
    ZCHECK_EQ(o.server, "host");
    ZCHECK(o.fullscreen && o.publicMode && o.restrictedAdmin && o.admin);

    o = core::parseCommandLine({"/?"});
    ZCHECK(o.help);
    o = core::parseCommandLine({"/l"});
    ZCHECK(o.listMonitors);
    ZCHECK(!o.diagnosticLog);
    o = core::parseCommandLine({"/log", "/v:host"});
    ZCHECK(o.diagnosticLog && !o.listMonitors);
    ZCHECK(o.errors.empty());
    ZCHECK(core::commandLineUsage().find("/log") != std::string::npos);

    o = core::parseCommandLine({"/w:100", "/h:720", "/xyz"});
    ZCHECK_EQ(o.errors.size(), 3u); // /w fora do intervalo, opção desconhecida, /w sem /h válido
    o = core::parseCommandLine({"/g:gw.corp"});
    ZCHECK(!o.errors.empty()); // /g sem /v
    ZCHECK(!core::commandLineUsage().empty());
}

ZTEST(historico_de_computadores) {
    const auto file = fs::temp_directory_path() / "zenor-test-recent";
    fs::remove(file);
    {
        core::RecentConnections recent(file);
        for (int i = 0; i < 12; ++i)
            recent.touch("srv" + std::to_string(i), "user" + std::to_string(i));
        ZCHECK_EQ(recent.entries().size(), 10u);
        ZCHECK_EQ(recent.entries().front().address, "srv11");
        recent.touch("SRV5", "maria"); // sem duplicar, ignorando maiúsculas
        ZCHECK_EQ(recent.entries().size(), 10u);
        ZCHECK_EQ(recent.entries().front().address, "SRV5");
    }
    core::RecentConnections reloaded(file);
    ZCHECK_EQ(reloaded.entries().size(), 10u);
    ZCHECK_EQ(reloaded.usernameFor("srv5").value_or(""), "maria");
    ZCHECK(!reloaded.usernameFor("inexistente").has_value());
    fs::remove(file);
}

// Data e resultado da última tentativa (0.4.0), lendo também o formato
// antigo de duas colunas; remover e desfazer devolvem a posição.
ZTEST(historico_com_data_e_resultado) {
    const auto file = fs::temp_directory_path() / "zenor-test-recent-2";
    fs::remove(file);
    {
        std::ofstream old(file);
        old << "antigo\tjoao\nsegundo\t\n";
    }
    {
        core::RecentConnections recent(file);
        ZCHECK_EQ(recent.entries().size(), 2u);
        ZCHECK_EQ(recent.entries()[0].username, "joao");
        ZCHECK_EQ(recent.entries()[0].lastUsed, 0);
        recent.touch("novo", "maria");
        ZCHECK(recent.entries()[0].lastUsed > 0);
        recent.setResult("NOVO", "Usuário ou senha incorretos.");
        const auto removed = recent.entries()[1];
        ZCHECK(recent.remove("antigo"));
        ZCHECK_EQ(recent.entries().size(), 2u);
        recent.restore(removed, 1);
        ZCHECK_EQ(recent.entries()[1].address, "antigo");
    }
    core::RecentConnections reloaded(file);
    ZCHECK_EQ(reloaded.entries().size(), 3u);
    ZCHECK_EQ(reloaded.entries()[0].lastError, "Usuário ou senha incorretos.");
    ZCHECK(reloaded.entries()[0].lastUsed > 0);
    ZCHECK_EQ(reloaded.entries()[1].username, "joao");
    fs::remove(file);
}

ZTEST(usuario_e_dominio_em_um_campo) {
    auto id = core::splitUserName("CORP\\maria");
    ZCHECK_EQ(id.user, "maria");
    ZCHECK_EQ(id.domain, "CORP");
    id = core::splitUserName("maria@corp.local", "IGNORADO");
    ZCHECK_EQ(id.user, "maria@corp.local");
    ZCHECK(id.domain.empty());
    id = core::splitUserName(".\\admin");
    ZCHECK_EQ(id.domain, ".");
    ZCHECK_EQ(id.user, "admin");
    id = core::splitUserName("joao", "CORP");
    ZCHECK_EQ(id.domain, "CORP");
    ZCHECK_EQ(core::displayUserName("joao", "CORP"), "CORP\\joao");
    ZCHECK_EQ(core::displayUserName("CORP\\joao", "OUTRO"), "CORP\\joao");
}

ZTEST(unidades_pelo_caminho_real) {
    const auto base = fs::temp_directory_path() / "zenor-test-drives";
    fs::remove_all(base);
    const auto home = base / "home";
    fs::create_directories(home / "Documentos");
    fs::create_directories(base / "Música");
    std::error_code ec;
    fs::create_directory_symlink("/", base / "raiz", ec);
    fs::create_directory_symlink(home, base / "atalho-home", ec);

    using devices::DriveKind;
    ZCHECK(devices::classifyDrive("/", home).kind == DriveKind::Root);
    ZCHECK(devices::classifyDrive("//", home).kind == DriveKind::Root);
    ZCHECK(devices::classifyDrive("/./", home).kind == DriveKind::Root);
    ZCHECK(devices::classifyDrive((base / "raiz").string(), home).kind == DriveKind::Root);
    ZCHECK(devices::classifyDrive("%", home).kind == DriveKind::Home);
    ZCHECK(devices::classifyDrive((base / "atalho-home").string(), home).kind == DriveKind::Home);
    ZCHECK(devices::classifyDrive("*", home).kind == DriveKind::AllDrives);
    ZCHECK(devices::classifyDrive("DynamicDrives", home).kind == DriveKind::LaterDrives);
    ZCHECK(devices::classifyDrive("C:\\", home).kind == DriveKind::WindowsLetter);
    ZCHECK(devices::classifyDrive((base / "nao-existe").string(), home).kind == DriveKind::Missing);
    ZCHECK(devices::classifyDrive((home / "Documentos").string(), home).kind == DriveKind::Folder);

    const std::vector<devices::MountedVolume> volumes = {{(base / "Música").string(), "Música"}};
    const std::vector<std::string> entries = {"/", "*", "%", (home / "Documentos").string(), "C:\\"};

    // Sem confirmação: só a pasta comum passa.
    auto plan = devices::planDrives(entries, home, volumes, false);
    ZCHECK_EQ(plan.drives.size(), 1u);
    ZCHECK_EQ(plan.drives[0].name, "Documentos");
    ZCHECK(!plan.hotplug);
    ZCHECK_EQ(plan.refused.size(), 3u); // raiz, *, %
    ZCHECK_EQ(plan.ignored.size(), 1u); // C:

    // Com confirmação: pasta pessoal e volumes montados (+ os conectados depois).
    plan = devices::planDrives(entries, home, volumes, true);
    ZCHECK_EQ(plan.drives.size(), 3u);
    ZCHECK(plan.hotplug);
    ZCHECK_EQ(plan.refused.size(), 1u); // a raiz nunca
    bool sawMusic = false;
    for (const auto& d : plan.drives)
        sawMusic = sawMusic || d.name == "Musica";
    ZCHECK(sawMusic);

    ZCHECK_EQ(devices::deviceNameFor("Fotos de Família 2024"), "Fotos_de_Familia_2024");
    ZCHECK_EQ(devices::deviceNameFor("日本"), "Pasta");
    fs::remove_all(base);
}

ZTEST(volumes_montados) {
    const std::string mounts = "/dev/sda1 / ext4 rw 0 0\n"
                               "/dev/sdb1 /media/maria/PEN\\040DRIVE vfat rw 0 0\n"
                               "/dev/sdc1 /run/media/maria/HD vfat rw 0 0\n"
                               "/dev/sdd1 /mnt/backup ext4 rw 0 0\n"
                               "/dev/sde1 /mnt/backup/sub ext4 rw 0 0\n"
                               "tmpfs /run/user/1000 tmpfs rw 0 0\n";
    const auto v = devices::parseMountedVolumes(mounts, "maria");
    ZCHECK_EQ(v.size(), 3u);
    ZCHECK_EQ(v[0].path, "/media/maria/PEN DRIVE");
    ZCHECK_EQ(v[0].label, "PEN DRIVE");
    ZCHECK_EQ(v[1].path, "/run/media/maria/HD");
    ZCHECK_EQ(v[2].path, "/mnt/backup");
}

ZTEST(aviso_de_arquivo_rdp_e_confianca) {
    core::ConnectionProfile p;
    p.host = "srv";
    p.redirectedDrives = {"*"};
    p.redirectPrinters = true;
    p.authenticationLevel = 0;
    const auto review = core::reviewFor(p);
    ZCHECK((review.resources & core::ResourceDrives) != 0);
    ZCHECK((review.resources & core::ResourcePrinters) != 0);
    ZCHECK((review.resources & core::ResourceClipboard) != 0);
    ZCHECK(review.disablesServerAuth);

    // Desmarcar "Unidades" e não permitir o nível 0.
    auto decided = p;
    core::applyReviewDecision(decided, review.resources & ~core::ResourceDrives, false, false);
    ZCHECK(decided.redirectedDrives.empty());
    ZCHECK(decided.redirectPrinters);
    ZCHECK_EQ(decided.authenticationLevel, 2u);

    const auto file = fs::temp_directory_path() / "zenor-test-trust";
    fs::remove(file);
    {
        core::RdpTrustStore store(file);
        ZCHECK(!store.covers("srv:3389", review));
        store.remember("srv:3389", review);
        ZCHECK(store.covers("srv:3389", review));
    }
    core::RdpTrustStore reloaded(file);
    ZCHECK(reloaded.covers("srv:3389", review));
    // Pedir algo além do aprovado volta a perguntar.
    auto more = review;
    more.resources |= core::ResourceUsb;
    ZCHECK(!reloaded.covers("srv:3389", more));
    fs::remove(file);
}

ZTEST(resolucoes_e_escala) {
    const auto presets = display::resolutionPresets({1920, 1080});
    ZCHECK(!presets.empty());
    ZCHECK((presets.front() == display::Size{640, 480}));
    ZCHECK((presets.back() == display::Size{1920, 1080}));
    for (const auto& s : presets)
        ZCHECK(s.width <= 1920 && s.height <= 1080);

    ZCHECK((display::clampDisplayControlSize(1001, 700) == display::Size{1000, 700}));
    ZCHECK((display::clampDisplayControlSize(50, 9000) == display::Size{200, 8192}));
    ZCHECK_EQ(display::desktopScaleFactorFor(1.0), 100u);
    ZCHECK_EQ(display::desktopScaleFactorFor(1.25), 125u);
    ZCHECK_EQ(display::desktopScaleFactorFor(2.0), 200u);
    ZCHECK_EQ(display::desktopScaleFactorFor(9.0), 500u);
    ZCHECK_EQ(display::deviceScaleFactorFor(125), 100u);
    ZCHECK_EQ(display::deviceScaleFactorFor(150), 140u);
    ZCHECK_EQ(display::deviceScaleFactorFor(200), 180u);
}

ZTEST_MAIN()
