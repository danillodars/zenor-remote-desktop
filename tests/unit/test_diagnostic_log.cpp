// Log de diagnóstico (PRD de robustez, DIA-01, DIA-02, DIA-04, DIA-05,
// NFR-08): desligado não grava nada; ligado, pasta 0700, arquivos 0600,
// rotação, segredos removidos e as últimas linhas para o relatório.
#include "ztest.h"

#include "core/DiagnosticLog.h"
#include "core/RdpFile.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

using namespace zenor;
namespace fs = std::filesystem;

namespace {

fs::path freshDir(const char* name) {
    const fs::path dir = fs::temp_directory_path() / ("zenor-log-" + std::to_string(::getpid())) / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    return dir;
}

std::string readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

unsigned modeOf(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 ? (st.st_mode & 0777U) : 0U;
}

} // namespace

ZTEST(desligado_nao_grava_nada) {
    const fs::path dir = freshDir("off");
    core::DiagnosticLog log;
    log.write("INFO", "teste", "nada");
    log.writeFormatted("nada");
    ZCHECK(!log.enabled());
    ZCHECK(!fs::exists(dir));
    ZCHECK(log.tail(10).empty());
}

ZTEST(permissoes_e_formato) {
    const fs::path dir = freshDir("perm");
    core::DiagnosticLog log;
    ZCHECK(log.enable({dir}));
    ZCHECK(log.enabled());
    const auto attempt = log.beginAttempt();
    log.write("INFO", "sessao", "conectando a servidor01");
    log.writeFormatted("[1:2] [DEBUG][com.freerdp.core] - [f]: linha\ncom quebra");
    ZCHECK_EQ(modeOf(dir), 0700U);
    ZCHECK_EQ(modeOf(log.currentFile()), 0600U);
    const std::string text = readAll(log.currentFile());
    const std::string tag = "[t" + std::to_string(attempt) + "]";
    ZCHECK(text.find(tag + " INFO sessao: conectando a servidor01\n") != std::string::npos);
    ZCHECK(text.find("linha | com quebra\n") != std::string::npos); // uma linha por mensagem
    log.disable();
    log.write("INFO", "sessao", "depois de desligar");
    ZCHECK(readAll(dir / "zenor.log").find("depois de desligar") == std::string::npos);
}

// A senha nunca chega ao arquivo, nem em UTF-16 (o FreeRDP guarda as
// credenciais assim) e nem no último erro (DIA-02).
ZTEST(segredos_removidos) {
    const fs::path dir = freshDir("secret");
    core::DiagnosticLog log;
    ZCHECK(log.enable({dir}));
    log.addSecret("S3nh@Forte");
    log.addSecret("S3nh@"); // contido no anterior: o mais longo some inteiro
    log.write("DEBUG", "teste", "senha=S3nh@Forte fim");
    log.writeFormatted("utf16=" + core::text::utf8ToUtf16Le("S3nh@Forte") + " fim");
    log.setLastError("falha com S3nh@Forte");
    const std::string text = readAll(log.currentFile());
    ZCHECK(text.find("S3nh@") == std::string::npos);
    ZCHECK(text.find(core::text::utf8ToUtf16Le("S3nh@")) == std::string::npos);
    ZCHECK(text.find("senha=**** fim") != std::string::npos);
    ZCHECK(log.lastError().find("S3nh@") == std::string::npos);

    log.removeSecret("S3nh@Forte");
    log.removeSecret("S3nh@");
    log.write("DEBUG", "teste", "outra S3nh@Forte");
    ZCHECK(readAll(log.currentFile()).find("outra S3nh@Forte") != std::string::npos);

    ZCHECK_EQ(core::redactSecrets("a b a", {"a"}), "**** b ****");
    ZCHECK_EQ(core::redactSecrets("sem nada", {""}), "sem nada");
}

// Rotação: nunca mais que maxFiles arquivos de até maxFileBytes (NFR-08).
ZTEST(rotacao_limita_o_espaco) {
    const fs::path dir = freshDir("rotate");
    core::DiagnosticLog log;
    core::DiagnosticLog::Config config{dir, 4096, 3};
    ZCHECK(log.enable(config));
    const std::string payload(200, 'x');
    for (int i = 0; i < 200; ++i)
        log.write("DEBUG", "teste", std::to_string(i) + " " + payload);
    int files = 0;
    std::uintmax_t total = 0;
    for (const auto& entry : fs::directory_iterator(dir)) {
        ++files;
        total += entry.file_size();
        ZCHECK(entry.file_size() <= 4096U);
        ZCHECK_EQ(modeOf(entry.path()), 0600U);
    }
    ZCHECK_EQ(files, 3);
    ZCHECK(total <= 3U * 4096U);
    ZCHECK(fs::exists(dir / "zenor.1.log"));
    ZCHECK(fs::exists(dir / "zenor.2.log"));
    ZCHECK(!fs::exists(dir / "zenor.3.log"));
    // As linhas mais recentes ficam no arquivo atual.
    ZCHECK(readAll(dir / "zenor.log").find("199 ") != std::string::npos);
}

// As últimas linhas para o relatório (DIA-04), do arquivo atual e do
// anterior, em ordem.
ZTEST(ultimas_linhas) {
    const fs::path dir = freshDir("tail");
    core::DiagnosticLog log;
    ZCHECK(log.enable({dir, 4096, 5}));
    for (int i = 0; i < 100; ++i)
        log.write("INFO", "teste", "linha " + std::to_string(i));
    const auto lines = log.tail(30);
    ZCHECK_EQ(lines.size(), 30u);
    if (lines.size() == 30) {
        ZCHECK(lines.front().find("linha 70") != std::string::npos);
        ZCHECK(lines.back().find("linha 99") != std::string::npos);
    }
    ZCHECK(fs::exists(dir / "zenor.1.log")); // o pedido atravessou a rotação
}

// Reabrir um log existente continua no mesmo arquivo e corrige permissões.
ZTEST(reabre_arquivo_existente) {
    const fs::path dir = freshDir("reopen");
    fs::create_directories(dir);
    { std::ofstream(dir / "zenor.log") << "linha antiga\n"; }
    fs::permissions(dir / "zenor.log",
                    fs::perms::owner_read | fs::perms::owner_write | fs::perms::others_read);
    fs::permissions(dir, fs::perms::all);
    core::DiagnosticLog log;
    ZCHECK(log.enable({dir}));
    log.write("INFO", "teste", "linha nova");
    ZCHECK_EQ(modeOf(dir), 0700U);
    ZCHECK_EQ(modeOf(dir / "zenor.log"), 0600U);
    const std::string text = readAll(dir / "zenor.log");
    ZCHECK(text.find("linha antiga") != std::string::npos);
    ZCHECK(text.find("linha nova") != std::string::npos);
}

// Um link simbólico no lugar do arquivo não é seguido.
ZTEST(nao_segue_link_simbolico) {
    const fs::path dir = freshDir("symlink");
    fs::create_directories(dir);
    const fs::path target = dir / "alvo";
    { std::ofstream(target) << ""; }
    fs::create_symlink(target, dir / "zenor.log");
    core::DiagnosticLog log;
    ZCHECK(!log.enable({dir}));
    ZCHECK(!log.enabled());
    ZCHECK_EQ(fs::file_size(target), 0u);
}

ZTEST(limpa_pastas_temporarias) {
    std::error_code ec;
    fs::remove_all(fs::temp_directory_path() / ("zenor-log-" + std::to_string(::getpid())), ec);
    ZCHECK(!ec);
}

ZTEST_MAIN()
