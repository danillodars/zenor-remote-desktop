#include "ssh/SshKeys.h"

#include "core/Paths.h"
#include "ssh/ConfFile.h"
#include "ssh/KnownHosts.h"

#include <libssh/libssh.h>

#include <algorithm>
#include <array>
#include <sstream>
#include <system_error>

#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace zenor::ssh {

namespace {

std::string typeName(ssh_key key) {
    const auto type = ssh_key_type(key);
    if (type == SSH_KEYTYPE_ECDSA_P256 || type == SSH_KEYTYPE_ECDSA_P384 || type == SSH_KEYTYPE_ECDSA_P521)
        return ssh_pki_key_ecdsa_name(key);
    const char* name = ssh_key_type_to_char(type);
    return name != nullptr ? name : "";
}

std::string publicLineOf(ssh_key key, const std::string& comment) {
    char* blob = nullptr;
    if (ssh_pki_export_pubkey_base64(key, &blob) != SSH_OK)
        return {};
    std::string line = typeName(key) + " " + blob;
    ssh_string_free_char(blob);
    return comment.empty() ? line : line + " " + comment;
}

// Cria um arquivo novo, 0600 ou 0644, sem seguir links nem substituir.
bool writeNew(const std::filesystem::path& file, const std::string& bytes, mode_t mode) {
    const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0)
        return false;
    const bool ok = ::write(fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size());
    return ::close(fd) == 0 && ok;
}

// puttygen com a frase num pipe (/dev/fd/3): o processo não a mostra a ninguém.
int runPuttygen(std::vector<std::string> args, const std::string& passphrase) {
    std::array<int, 2> secret{};
    if (::pipe2(secret.data(), O_CLOEXEC) != 0)
        return -1;
    const std::string line = passphrase + "\n";
    (void)!::write(secret[1], line.data(), line.size());
    ::close(secret[1]);
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    ::posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    ::posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    // dup2 no mesmo número não tiraria o CLOEXEC: passa por um descritor alto.
    const int high = ::fcntl(secret[0], F_DUPFD_CLOEXEC, 10);
    ::posix_spawn_file_actions_adddup2(&actions, high, 3);
    std::vector<char*> argv;
    std::string program = "puttygen";
    argv.push_back(program.data());
    for (auto& a : args)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "puttygen", &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(secret[0]);
    ::close(high);
    if (rc != 0)
        return 127;
    int status = 0;
    ::waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

} // namespace

std::vector<KeyInfo> listKeys(std::filesystem::path directory) {
    if (directory.empty())
        directory = core::homeDirectory() / ".ssh";
    std::vector<KeyInfo> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (!entry.is_regular_file(ec) || entry.file_size(ec) > 65536)
            continue;
        const auto bytes = core::readWholeFile(entry.path());
        if (!bytes || bytes->rfind("-----BEGIN", 0) != 0 ||
            bytes->substr(0, 64).find("PRIVATE KEY") == std::string::npos)
            continue;
        KeyInfo k;
        k.file = entry.path();
        ssh_key key = nullptr;
        // Uma frase impossível: com nullptr a libssh tentaria perguntar.
        const bool open =
            ssh_pki_import_privkey_base64(bytes->c_str(), nullptr, nullptr, nullptr, &key) == SSH_OK;
        k.hasPassphrase = !open;
        if (const auto pub = core::readWholeFile(entry.path().string() + ".pub")) {
            std::istringstream in(*pub);
            std::string blob;
            in >> k.type >> blob;
            std::getline(in, k.comment);
            k.comment = trimmed(k.comment);
            k.publicLine = trimmed(splitLines(*pub).empty() ? "" : splitLines(*pub).front());
            k.fingerprint = publicKeyFingerprint(blob);
        } else if (open) {
            k.type = typeName(key);
            k.publicLine = publicLineOf(key, {});
            std::istringstream in(k.publicLine);
            std::string type;
            std::string blob;
            in >> type >> blob;
            k.fingerprint = publicKeyFingerprint(blob);
        }
        ssh_key_free(key);
        out.push_back(std::move(k));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.file < b.file; });
    return out;
}

std::string generateKey(const std::filesystem::path& file, KeyKind kind, const std::string& passphrase,
                        const std::string& comment) {
    const std::string name = file.filename().string();
    if (name.empty() || name.front() == '.' || name.front() == '-' || comment.find('\n') != std::string::npos)
        return "invalid-name";
    const std::string pubFile = file.string() + ".pub";
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::symlink_status(file, ec)) ||
        std::filesystem::exists(std::filesystem::symlink_status(pubFile, ec)))
        return "exists";
    if (!std::filesystem::exists(file.parent_path(), ec)) {
        std::filesystem::create_directories(file.parent_path(), ec);
        std::filesystem::permissions(file.parent_path(), std::filesystem::perms::owner_all, ec);
    }
    ssh_key key = nullptr;
    const int rc = kind == KeyKind::Ed25519
                       ? ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key)
                       : ssh_pki_generate(SSH_KEYTYPE_RSA, kind == KeyKind::Rsa3072 ? 3072 : 4096, &key);
    if (rc != SSH_OK)
        return "write";
    char* text = nullptr;
    const bool exported =
        ssh_pki_export_privkey_base64(key, passphrase.empty() ? nullptr : passphrase.c_str(), nullptr,
                                      nullptr, &text) == SSH_OK;
    std::string bytes = exported && text != nullptr ? text : "";
    if (text != nullptr) {
        for (char* p = text; *p != '\0'; ++p)
            *static_cast<volatile char*>(p) = 0;
        ssh_string_free_char(text);
    }
    const std::string line = publicLineOf(key, comment);
    ssh_key_free(key);
    const bool ok = !bytes.empty() && !line.empty() && writeNew(file, bytes, 0600) &&
                    writeNew(pubFile, line + "\n", 0644);
    std::fill(bytes.begin(), bytes.end(), '\0');
    if (!ok) {
        std::filesystem::remove(file, ec);
        return "write";
    }
    return {};
}

bool ppkNeedsPassphrase(const std::filesystem::path& ppk) {
    const auto bytes = core::readWholeFile(ppk);
    if (!bytes)
        return false;
    for (const auto& line : splitLines(*bytes))
        if (line.rfind("Encryption:", 0) == 0)
            return trimmed(line.substr(11)) != "none";
    return false;
}

std::string importPpk(const std::filesystem::path& ppk, const std::filesystem::path& destination,
                      const std::string& passphrase) {
    const auto bytes = core::readWholeFile(ppk);
    if (!bytes || bytes->rfind("PuTTY-User-Key-File-", 0) != 0)
        return "invalid";
    std::error_code ec;
    const std::string pub = destination.string() + ".pub";
    if (std::filesystem::exists(std::filesystem::symlink_status(destination, ec)) ||
        std::filesystem::exists(std::filesystem::symlink_status(pub, ec)))
        return "exists";
    // O arquivo nasce 0600 e o puttygen escreve nele.
    if (!writeNew(destination, {}, 0600))
        return "write";
    const bool protectedKey = ppkNeedsPassphrase(ppk);
    std::vector<std::string> args{std::filesystem::absolute(ppk).string(), "-O", "private-openssh-new", "-o",
                                  destination.string()};
    if (protectedKey) {
        args.emplace_back("--old-passphrase");
        args.emplace_back("/dev/fd/3");
    }
    const int code = runPuttygen(args, passphrase);
    const auto written = core::readWholeFile(destination);
    if (code != 0 || !written || written->find("PRIVATE KEY") == std::string::npos) {
        std::filesystem::remove(destination, ec);
        return code == 127 ? "no-puttygen" : protectedKey ? "passphrase" : "invalid";
    }
    ::chmod(destination.c_str(), 0600);
    std::vector<std::string> publicArgs = args;
    publicArgs[2] = "public-openssh";
    publicArgs[4] = pub;
    if (runPuttygen(publicArgs, passphrase) != 0)
        std::filesystem::remove(pub, ec);
    return {};
}

} // namespace zenor::ssh
