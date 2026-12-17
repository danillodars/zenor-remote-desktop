#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace zenor::ssh {

// Cliente SFTP versão 3 (draft-ietf-secsh-filexfer-02) como máquina de
// estados: recebe os bytes do canal em feed() e escreve pelo 'output'.
// Nada bloqueia, e vários pedidos ficam em andamento ao mesmo tempo: é o que
// dá velocidade às transferências e mantém o terminal, que usa a mesma
// conexão e a mesma thread, respondendo (NFR-18).
struct SftpAttributes {
    bool hasSize = false;
    bool hasOwner = false;
    bool hasPermissions = false;
    bool hasTimes = false;
    std::uint64_t size = 0;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::uint32_t permissions = 0; // com o tipo do arquivo (S_IFMT)
    std::uint32_t atime = 0;
    std::uint32_t mtime = 0;

    [[nodiscard]] bool isDirectory() const { return hasPermissions && (permissions & 0170000U) == 0040000U; }
    [[nodiscard]] bool isSymlink() const { return hasPermissions && (permissions & 0170000U) == 0120000U; }
    [[nodiscard]] bool isRegular() const { return !hasPermissions || (permissions & 0170000U) == 0100000U; }
};

enum class SftpStatus : std::uint32_t {
    Ok = 0,
    Eof = 1,
    NoSuchFile = 2,
    PermissionDenied = 3,
    Failure = 4,
    BadMessage = 5,
    NoConnection = 6,
    ConnectionLost = 7,
    Unsupported = 8,
};

struct SftpEntry {
    std::string name;
    std::string owner; // da linha longa do servidor, quando dá para ler
    std::string group;
    SftpAttributes attributes;
};

struct SftpReply {
    SftpStatus status = SftpStatus::Ok;
    std::string message;
    std::string handle;
    std::string data;
    std::vector<SftpEntry> names;
    SftpAttributes attributes;

    [[nodiscard]] bool ok() const { return status == SftpStatus::Ok; }
};

class SftpClient {
  public:
    using Handler = std::function<void(const SftpReply&)>;
    using Output = std::function<void(std::string)>;
    using Listing = std::function<void(const SftpReply& result, std::vector<SftpEntry> entries)>;

    enum OpenFlags : std::uint32_t {
        Read = 0x01,
        Write = 0x02,
        Append = 0x04,
        Create = 0x08,
        Truncate = 0x10,
        Exclusive = 0x20,
    };

    explicit SftpClient(Output output) : output_(std::move(output)) {}

    void start(std::function<void(bool ok)> ready);
    // Falso: o servidor mandou algo que não é SFTP; a sessão SFTP acabou.
    bool feed(std::string_view bytes);
    // A conexão caiu: todos os pedidos pendentes falham.
    void abort();
    [[nodiscard]] bool ready() const { return ready_; }
    [[nodiscard]] std::size_t pending() const { return handlers_.size(); }

    void realpath(const std::string& path, Handler done);
    void stat(const std::string& path, Handler done);
    void lstat(const std::string& path, Handler done);
    void readlink(const std::string& path, Handler done);
    void setstat(const std::string& path, const SftpAttributes& attributes, Handler done);
    void mkdir(const std::string& path, Handler done);
    void rmdir(const std::string& path, Handler done);
    void remove(const std::string& path, Handler done);
    // Substitui o destino quando o servidor tem posix-rename@openssh.com.
    void rename(const std::string& from, const std::string& to, Handler done);
    [[nodiscard]] bool renameReplaces() const { return posixRename_; }

    void open(const std::string& path, std::uint32_t flags, const SftpAttributes& attributes, Handler done);
    void close(const std::string& handle, Handler done);
    void read(const std::string& handle, std::uint64_t offset, std::uint32_t length, Handler done);
    void write(const std::string& handle, std::uint64_t offset, std::string_view data, Handler done);
    void fsetstat(const std::string& handle, const SftpAttributes& attributes, Handler done);

    // Lista a pasta inteira ("." e ".." de fora).
    void list(const std::string& path, Listing done);
    // Cria a pasta e as que faltam acima dela.
    void makePath(const std::string& path, Handler done);
    // Apaga uma pasta com tudo dentro; links são apagados, nunca seguidos.
    void removeTree(const std::string& path, Handler done);

  private:
    void request(std::uint8_t type, std::string payload, Handler done);
    bool dispatch(std::string_view packet);

    Output output_;
    std::function<void(bool)> onReady_;
    std::string buffer_;
    std::map<std::uint32_t, Handler> handlers_;
    std::uint32_t nextId_ = 1;
    bool ready_ = false;
    bool dead_ = false;
    bool posixRename_ = false;
};

[[nodiscard]] std::string joinRemotePath(const std::string& directory, const std::string& name);
[[nodiscard]] std::string remoteParent(const std::string& path);
[[nodiscard]] std::string remoteFileName(const std::string& path);
// "rwxr-xr-x"
[[nodiscard]] std::string permissionsText(std::uint32_t permissions);

} // namespace zenor::ssh
