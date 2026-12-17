#include "ssh/SftpClient.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <sstream>
#include <utility>

namespace zenor::ssh {

namespace {

enum PacketType : std::uint8_t {
    FxpInit = 1,
    FxpVersion = 2,
    FxpOpen = 3,
    FxpClose = 4,
    FxpRead = 5,
    FxpWrite = 6,
    FxpLstat = 7,
    FxpSetstat = 9,
    FxpFsetstat = 10,
    FxpOpendir = 11,
    FxpReaddir = 12,
    FxpRemove = 13,
    FxpMkdir = 14,
    FxpRmdir = 15,
    FxpRealpath = 16,
    FxpStat = 17,
    FxpRename = 18,
    FxpReadlink = 19,
    FxpStatus = 101,
    FxpHandle = 102,
    FxpData = 103,
    FxpName = 104,
    FxpAttrs = 105,
    FxpExtended = 200,
};

// Maior pacote aceito do servidor: os de dados têm até 32 KiB, e os de nomes
// podem passar disso. Acima, o outro lado não fala SFTP (um ".bashrc" que
// imprime texto, por exemplo).
constexpr std::uint32_t kMaxPacket = 4U * 1024U * 1024U;

void put32(std::string& out, std::uint32_t v) {
    for (int i = 3; i >= 0; --i)
        out += static_cast<char>((v >> (i * 8)) & 0xFF);
}
void put64(std::string& out, std::uint64_t v) {
    put32(out, static_cast<std::uint32_t>(v >> 32));
    put32(out, static_cast<std::uint32_t>(v));
}
void putString(std::string& out, std::string_view v) {
    put32(out, static_cast<std::uint32_t>(v.size()));
    out += v;
}

struct Reader {
    std::string_view data;
    bool failed = false;

    std::uint32_t u32() {
        if (data.size() < 4) {
            failed = true;
            return 0;
        }
        std::uint32_t v = 0;
        for (std::size_t i = 0; i < 4; ++i)
            v = (v << 8) | static_cast<unsigned char>(data[i]);
        data.remove_prefix(4);
        return v;
    }
    std::uint64_t u64() {
        const std::uint64_t high = u32();
        return (high << 32) | u32();
    }
    std::string_view str() {
        const std::uint32_t n = u32();
        if (failed || data.size() < n) {
            failed = true;
            return {};
        }
        const auto out = data.substr(0, n);
        data.remove_prefix(n);
        return out;
    }
};

void putAttributes(std::string& out, const SftpAttributes& a) {
    put32(out, (a.hasSize ? 1U : 0U) | (a.hasOwner ? 2U : 0U) | (a.hasPermissions ? 4U : 0U) |
                   (a.hasTimes ? 8U : 0U));
    if (a.hasSize)
        put64(out, a.size);
    if (a.hasOwner) {
        put32(out, a.uid);
        put32(out, a.gid);
    }
    if (a.hasPermissions)
        put32(out, a.permissions);
    if (a.hasTimes) {
        put32(out, a.atime);
        put32(out, a.mtime);
    }
}

SftpAttributes readAttributes(Reader& in) {
    SftpAttributes a;
    const std::uint32_t flags = in.u32();
    if ((flags & 1U) != 0) {
        a.hasSize = true;
        a.size = in.u64();
    }
    if ((flags & 2U) != 0) {
        a.hasOwner = true;
        a.uid = in.u32();
        a.gid = in.u32();
    }
    if ((flags & 4U) != 0) {
        a.hasPermissions = true;
        a.permissions = in.u32();
    }
    if ((flags & 8U) != 0) {
        a.hasTimes = true;
        a.atime = in.u32();
        a.mtime = in.u32();
    }
    if ((flags & 0x80000000U) != 0) {
        const std::uint32_t n = in.u32();
        for (std::uint32_t i = 0; i < n && !in.failed; ++i) {
            (void)in.str();
            (void)in.str();
        }
    }
    return a;
}

std::string pathPayload(const std::string& path) {
    std::string out;
    putString(out, path);
    return out;
}

} // namespace

std::string joinRemotePath(const std::string& directory, const std::string& name) {
    if (directory.empty())
        return name;
    return directory.back() == '/' ? directory + name : directory + "/" + name;
}

std::string remoteParent(const std::string& path) {
    const auto slash = path.rfind('/');
    if (slash == std::string::npos)
        return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

std::string remoteFileName(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string permissionsText(std::uint32_t permissions) {
    std::string out = "rwxrwxrwx";
    for (std::size_t i = 0; i < 9; ++i)
        if ((permissions & (0400U >> i)) == 0)
            out[i] = '-';
    if ((permissions & 04000U) != 0)
        out[2] = out[2] == 'x' ? 's' : 'S';
    if ((permissions & 02000U) != 0)
        out[5] = out[5] == 'x' ? 's' : 'S';
    if ((permissions & 01000U) != 0)
        out[8] = out[8] == 'x' ? 't' : 'T';
    return out;
}

void SftpClient::start(std::function<void(bool)> ready) {
    onReady_ = std::move(ready);
    std::string packet;
    put32(packet, 5);
    packet += static_cast<char>(FxpInit);
    put32(packet, 3);
    output_(std::move(packet));
}

void SftpClient::abort() {
    if (dead_)
        return;
    dead_ = true;
    const bool wasReady = std::exchange(ready_, false);
    auto handlers = std::exchange(handlers_, {});
    SftpReply lost;
    lost.status = SftpStatus::ConnectionLost;
    for (auto& [id, handler] : handlers)
        if (handler)
            handler(lost);
    if (!wasReady && onReady_)
        std::exchange(onReady_, nullptr)(false);
}

bool SftpClient::feed(std::string_view bytes) {
    if (dead_)
        return false;
    buffer_ += bytes;
    std::size_t pos = 0;
    while (!dead_ && buffer_.size() - pos >= 4) {
        Reader header{std::string_view(buffer_).substr(pos, 4)};
        const std::uint32_t length = header.u32();
        if (length == 0 || length > kMaxPacket) {
            abort();
            return false;
        }
        if (buffer_.size() - pos - 4 < length)
            break;
        // Uma cópia: o tratador pode chamar output_ e, por ele, feed().
        const std::string packet = buffer_.substr(pos + 4, length);
        pos += 4 + length;
        if (!dispatch(packet)) {
            abort();
            return false;
        }
    }
    buffer_.erase(0, pos);
    return !dead_;
}

bool SftpClient::dispatch(std::string_view packet) {
    const auto type = static_cast<std::uint8_t>(packet.front());
    Reader in{packet.substr(1)};
    if (type == FxpVersion) {
        (void)in.u32();
        while (!in.failed && !in.data.empty()) {
            const auto name = in.str();
            (void)in.str();
            posixRename_ = posixRename_ || name == "posix-rename@openssh.com";
        }
        ready_ = true;
        if (onReady_)
            std::exchange(onReady_, nullptr)(true);
        return true;
    }
    const std::uint32_t id = in.u32();
    const auto it = handlers_.find(id);
    if (in.failed || it == handlers_.end())
        return false;
    SftpReply reply;
    switch (type) {
    case FxpStatus:
        reply.status = static_cast<SftpStatus>(in.u32());
        if (!in.data.empty())
            reply.message = std::string(in.str());
        break;
    case FxpHandle:
        reply.handle = std::string(in.str());
        break;
    case FxpData:
        reply.data = std::string(in.str());
        break;
    case FxpAttrs:
        reply.attributes = readAttributes(in);
        break;
    case FxpName: {
        const std::uint32_t count = in.u32();
        for (std::uint32_t i = 0; i < count && !in.failed; ++i) {
            SftpEntry e;
            e.name = std::string(in.str());
            const std::string longName(in.str());
            e.attributes = readAttributes(in);
            // "-rw-r--r--    1 dono     grupo  ...": só para mostrar.
            std::istringstream words(longName);
            std::string mode;
            std::string links;
            if (longName.size() > 10 && (words >> mode >> links >> e.owner >> e.group) && mode.size() < 10) {
                e.owner.clear();
                e.group.clear();
            }
            reply.names.push_back(std::move(e));
        }
        break;
    }
    default:
        return false;
    }
    if (in.failed)
        return false;
    const Handler handler = std::move(it->second);
    handlers_.erase(it);
    if (handler)
        handler(reply);
    return true;
}

void SftpClient::request(std::uint8_t type, std::string payload, Handler done) {
    if (dead_ || !ready_) {
        SftpReply lost;
        lost.status = SftpStatus::NoConnection;
        if (done)
            done(lost);
        return;
    }
    const std::uint32_t id = nextId_++;
    handlers_[id] = std::move(done);
    std::string packet;
    packet.reserve(payload.size() + 9);
    put32(packet, static_cast<std::uint32_t>(payload.size() + 5));
    packet += static_cast<char>(type);
    put32(packet, id);
    packet += payload;
    output_(std::move(packet));
}

void SftpClient::realpath(const std::string& path, Handler done) {
    request(FxpRealpath, pathPayload(path), std::move(done));
}
void SftpClient::stat(const std::string& path, Handler done) {
    request(FxpStat, pathPayload(path), std::move(done));
}
void SftpClient::lstat(const std::string& path, Handler done) {
    request(FxpLstat, pathPayload(path), std::move(done));
}
void SftpClient::readlink(const std::string& path, Handler done) {
    request(FxpReadlink, pathPayload(path), std::move(done));
}
void SftpClient::rmdir(const std::string& path, Handler done) {
    request(FxpRmdir, pathPayload(path), std::move(done));
}
void SftpClient::remove(const std::string& path, Handler done) {
    request(FxpRemove, pathPayload(path), std::move(done));
}

void SftpClient::setstat(const std::string& path, const SftpAttributes& attributes, Handler done) {
    auto p = pathPayload(path);
    putAttributes(p, attributes);
    request(FxpSetstat, std::move(p), std::move(done));
}

void SftpClient::mkdir(const std::string& path, Handler done) {
    auto p = pathPayload(path);
    putAttributes(p, {});
    request(FxpMkdir, std::move(p), std::move(done));
}

void SftpClient::rename(const std::string& from, const std::string& to, Handler done) {
    std::string p;
    if (posixRename_)
        putString(p, "posix-rename@openssh.com");
    putString(p, from);
    putString(p, to);
    request(posixRename_ ? FxpExtended : FxpRename, std::move(p), std::move(done));
}

void SftpClient::open(const std::string& path, std::uint32_t flags, const SftpAttributes& attributes,
                      Handler done) {
    auto p = pathPayload(path);
    put32(p, flags);
    putAttributes(p, attributes);
    request(FxpOpen, std::move(p), std::move(done));
}

void SftpClient::close(const std::string& handle, Handler done) {
    request(FxpClose, pathPayload(handle), std::move(done));
}

void SftpClient::read(const std::string& handle, std::uint64_t offset, std::uint32_t length, Handler done) {
    auto p = pathPayload(handle);
    put64(p, offset);
    put32(p, length);
    request(FxpRead, std::move(p), std::move(done));
}

void SftpClient::write(const std::string& handle, std::uint64_t offset, std::string_view data, Handler done) {
    auto p = pathPayload(handle);
    p.reserve(p.size() + data.size() + 12);
    put64(p, offset);
    putString(p, data);
    request(FxpWrite, std::move(p), std::move(done));
}

void SftpClient::fsetstat(const std::string& handle, const SftpAttributes& attributes, Handler done) {
    auto p = pathPayload(handle);
    putAttributes(p, attributes);
    request(FxpFsetstat, std::move(p), std::move(done));
}

void SftpClient::list(const std::string& path, Listing done) {
    request(FxpOpendir, pathPayload(path), [this, done = std::move(done)](const SftpReply& opened) {
        if (!opened.ok() || opened.handle.empty()) {
            done(opened, {});
            return;
        }
        const std::string handle = opened.handle;
        auto entries = std::make_shared<std::vector<SftpEntry>>();
        // O passo guarda a si mesmo só pelo pedido em andamento: sem ciclo.
        struct Step {
            SftpClient* client;
            std::string handle;
            std::shared_ptr<std::vector<SftpEntry>> entries;
            Listing done;
            void operator()(const SftpReply& r) const {
                if (r.ok() && !r.names.empty()) {
                    for (const auto& e : r.names)
                        if (e.name != "." && e.name != "..")
                            entries->push_back(e);
                    client->request(FxpReaddir, pathPayload(handle), *this);
                    return;
                }
                SftpReply result = r;
                if (r.status == SftpStatus::Eof)
                    result.status = SftpStatus::Ok;
                if (r.status != SftpStatus::ConnectionLost)
                    client->close(handle, {});
                done(result, std::move(*entries));
            }
        };
        request(FxpReaddir, pathPayload(handle), Step{this, handle, entries, done});
    });
}

void SftpClient::makePath(const std::string& path, Handler done) {
    stat(path, [this, path, done = std::move(done)](const SftpReply& r) {
        if (r.ok() && r.attributes.isDirectory()) {
            done(r);
            return;
        }
        const std::string parent = remoteParent(path);
        if (r.ok() || parent == path || parent == ".") {
            mkdir(path, done);
            return;
        }
        makePath(parent, [this, path, done](const SftpReply& up) {
            if (!up.ok()) {
                done(up);
                return;
            }
            mkdir(path, [this, path, done](const SftpReply& made) {
                if (made.ok()) {
                    done(made);
                    return;
                }
                // Outra transferência pode ter criado a pasta agora.
                stat(path, [done, made](const SftpReply& again) {
                    done(again.ok() && again.attributes.isDirectory() ? again : made);
                });
            });
        });
    });
}

void SftpClient::removeTree(const std::string& path, Handler done) {
    list(path, [this, path, done = std::move(done)](const SftpReply& r, std::vector<SftpEntry> entries) {
        if (!r.ok()) {
            done(r);
            return;
        }
        // Um item por vez, do fim para o começo da lista.
        struct Next {
            SftpClient* client;
            std::string path;
            std::shared_ptr<std::vector<SftpEntry>> left;
            Handler done;
            void operator()(const SftpReply& previous) const {
                if (!previous.ok()) {
                    done(previous);
                    return;
                }
                if (left->empty()) {
                    client->rmdir(path, done);
                    return;
                }
                const SftpEntry e = std::move(left->back());
                left->pop_back();
                const std::string child = joinRemotePath(path, e.name);
                if (e.attributes.isDirectory())
                    client->removeTree(child, *this);
                else
                    client->remove(child, *this);
            }
        };
        Next{this, path, std::make_shared<std::vector<SftpEntry>>(std::move(entries)), done}(SftpReply{});
    });
}

} // namespace zenor::ssh
