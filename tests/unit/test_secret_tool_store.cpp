// Cofre de credenciais (PRD SEG-02) contra um secret-tool falso: uma
// credencial por computador, usuário e senha lidos de volta, exclusão,
// detecção do serviço e a senha nunca em argumentos de processo.
#include "ztest.h"

#include "security/SecretToolStore.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#include <unistd.h>

namespace fs = std::filesystem;
using zenor::security::SecretToolStore;

namespace {
std::string gKeyring;

std::string readLog() {
    std::ifstream in(gKeyring + "/argv.log");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
} // namespace

ZTEST(guardar_ler_substituir_e_excluir) {
    SecretToolStore store;
    ZCHECK(store.available());
    const std::string secret = "S3nh@ com espaço e \"aspas\"";
    ZCHECK(store.store("srv.corp:3389", "CORP\\maria", secret));
    auto cred = store.lookup("srv.corp:3389");
    ZCHECK(cred.has_value());
    ZCHECK_EQ(cred->username, "CORP\\maria");
    ZCHECK_EQ(cred->secret, secret);

    // "Lembrar-me" de novo substitui a credencial anterior.
    ZCHECK(store.store("srv.corp:3389", "joao", "outra"));
    cred = store.lookup("srv.corp:3389");
    ZCHECK(cred.has_value());
    ZCHECK_EQ(cred->username, "joao");
    ZCHECK_EQ(cred->secret, "outra");

    // Outro computador não é afetado.
    ZCHECK(store.store("outro:3390", "ana", "x"));
    ZCHECK(store.erase("srv.corp:3389"));
    ZCHECK(!store.lookup("srv.corp:3389").has_value());
    ZCHECK_EQ(store.lookup("outro:3390")->username, "ana");

    // A senha nunca vai em argv (visível em /proc).
    const auto log = readLog();
    ZCHECK(log.find(secret) == std::string::npos);
    ZCHECK(log.find("outra") == std::string::npos);
}

void touch(const char* name, const std::string& content) {
    std::ofstream(gKeyring + "/" + name) << content;
}

// Até a 0.4.2 a credencial antiga era apagada antes de gravar a nova: uma
// falha perdia as duas.
ZTEST(falha_ao_gravar_mantem_a_credencial_anterior) {
    SecretToolStore store;
    ZCHECK(store.store("falha:3389", "maria", "antiga"));
    // Falha ao gravar a senha, e depois só o nome do usuário.
    for (const char* where : {"RemoteDesktop target", "RemoteDesktop.username"}) {
        touch("fail-store", where);
        ZCHECK(!store.store("falha:3389", "joao", "nova"));
        fs::remove(gKeyring + "/fail-store");
        const auto cred = store.lookup("falha:3389");
        ZCHECK(cred.has_value());
        ZCHECK_EQ(cred ? cred->username : "", "maria");
        ZCHECK_EQ(cred ? cred->secret : "", "antiga");
    }
    // Trocar de usuário não deixa a senha do anterior no cofre.
    ZCHECK(store.store("falha:3389", "joao", "nova"));
    ZCHECK_EQ(store.lookupUsername("falha:3389").value_or(""), "joao");
    for (const auto& entry : fs::directory_iterator(gKeyring)) {
        std::ifstream in(entry.path());
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        ZCHECK(entry.path().extension() != ".secret" || text != "antiga");
    }
}

// Gravadas por versões anteriores que não concluíram o item do nome.
ZTEST(credencial_sem_o_item_do_nome) {
    touch("item-legado.attrs", "schema=com.zenor.RemoteDesktop\ntarget=legado:3389\nuser=ana\n");
    touch("item-legado.secret", "segredo");
    SecretToolStore store;
    const auto cred = store.lookup("legado:3389");
    ZCHECK(cred.has_value());
    ZCHECK_EQ(cred ? cred->secret : "", "segredo");
}

ZTEST(chaveiro_sem_resposta_tem_limite_e_pode_ser_cancelado) {
    using namespace std::chrono;
    touch("hang", "");
    {
        SecretToolStore store(milliseconds(500));
        const auto start = steady_clock::now();
        ZCHECK(!store.lookupUsername("srv:3389").has_value());
        ZCHECK(steady_clock::now() - start < seconds(5));
    }
    {
        SecretToolStore store;
        const auto start = steady_clock::now();
        std::thread other([&store] {
            std::this_thread::sleep_for(milliseconds(300));
            store.cancel();
        });
        ZCHECK(!store.lookup("srv:3389").has_value());
        other.join();
        ZCHECK(steady_clock::now() - start < seconds(5));
    }
    fs::remove(gKeyring + "/hang");
}

ZTEST(servico_fora_do_ar) {
    setenv("FAKE_KEYRING_DOWN", "1", 1);
    SecretToolStore store;
    ZCHECK(!store.available());
    unsetenv("FAKE_KEYRING_DOWN");
}

int main(int argc, char** argv) {
    if (argc < 2)
        return 2;
    // secret-tool falso à frente do PATH, cofre num diretório temporário.
    const auto dir = fs::temp_directory_path() / ("zenor-test-keyring-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    gKeyring = dir.string();
    setenv("FAKE_KEYRING", gKeyring.c_str(), 1);
    const std::string path = std::string(argv[1]) + ":" + (std::getenv("PATH") ? std::getenv("PATH") : "");
    setenv("PATH", path.c_str(), 1);
    const int rc = ztest::runAll();
    fs::remove_all(dir);
    return rc;
}
