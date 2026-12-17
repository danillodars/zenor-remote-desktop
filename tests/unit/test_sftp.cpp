// Cliente SFTP e motor de transferências contra o sftp-server do OpenSSH,
// ligado por um par de sockets: o protocolo real, sem rede nem login.
#include "core/Paths.h"
#include "ssh/FileTransfer.h"
#include "ssh/SftpClient.h"
#include "ztest.h"

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <random>

#include <csignal>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace zenor::ssh;
using zenor::transfer::ConflictPolicy;
using zenor::transfer::TransferDirection;
namespace fs = std::filesystem;

static std::string gServer;

struct Link {
    int fd = -1;
    pid_t pid = -1;
    std::string out;
    SftpClient client{[this](std::string d) { out += d; }};
    std::map<std::uint64_t, TransferResult> results;
    std::map<std::uint64_t, std::uint64_t> progress;
    std::function<void(std::uint64_t)> onProgress;
    FileTransferEngine engine{client,
                              {[this](std::uint64_t id, std::uint64_t done, std::uint64_t) {
                                   progress[id] = done;
                                   if (onProgress)
                                       onProgress(done);
                               },
                               [this](const TransferResult& r) { results[r.id] = r; }}};

    Link() {
        int pair[2];
        (void)!::socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
        pid = ::fork();
        if (pid == 0) {
            ::dup2(pair[1], 0);
            ::dup2(pair[1], 1);
            ::close(pair[0]);
            ::execl(gServer.c_str(), gServer.c_str(), nullptr);
            ::_exit(127);
        }
        ::close(pair[1]);
        fd = pair[0];
        bool ready = false;
        client.start([&](bool ok) { ready = ok; });
        run([&] { return ready; });
    }
    ~Link() {
        ::close(fd);
        ::waitpid(pid, nullptr, 0);
    }
    bool run(const std::function<bool()>& until) {
        for (int idle = 0; !until() && idle < 100;) {
            pollfd p{fd, static_cast<short>(out.empty() ? POLLIN : POLLIN | POLLOUT), 0};
            if (::poll(&p, 1, 100) <= 0) {
                ++idle;
                continue;
            }
            idle = 0;
            if ((p.revents & POLLOUT) != 0) {
                const ssize_t n = ::send(fd, out.data(), out.size(), MSG_DONTWAIT);
                if (n > 0)
                    out.erase(0, static_cast<std::size_t>(n));
            }
            if ((p.revents & POLLIN) != 0) {
                char buffer[65536];
                const ssize_t n = ::recv(fd, buffer, sizeof buffer, MSG_DONTWAIT);
                if (n <= 0 || !client.feed({buffer, static_cast<std::size_t>(n)}))
                    return until();
            }
        }
        return until();
    }
    TransferResult transfer(TransferRequest r) {
        static std::uint64_t id = 1;
        r.id = id++;
        engine.start(r);
        run([&] { return results.count(r.id) != 0; });
        return results[r.id];
    }
    SftpReply wait(const std::function<void(SftpClient::Handler)>& call) {
        std::optional<SftpReply> reply;
        call([&](const SftpReply& r) { reply = r; });
        run([&] { return reply.has_value(); });
        return reply.value_or(SftpReply{});
    }
};

static fs::path dir() {
    static const fs::path d = [] {
        std::string t = (fs::temp_directory_path() / "zenor-sftp-XXXXXX").string();
        return fs::path(::mkdtemp(t.data()));
    }();
    return d;
}

static std::string randomBytes(std::size_t n) {
    std::mt19937_64 g(n);
    std::string s(n, '\0');
    for (auto& c : s)
        c = static_cast<char>(g());
    return s;
}
static std::string read(const fs::path& p) {
    return zenor::core::readWholeFile(p).value_or("<ausente>");
}
static TransferRequest upload(const fs::path& from, const fs::path& to,
                              ConflictPolicy c = ConflictPolicy::Ask) {
    TransferRequest r;
    r.direction = TransferDirection::Upload;
    r.localPath = from;
    r.remotePath = to;
    r.conflict = c;
    return r;
}
static TransferRequest download(const fs::path& from, const fs::path& to,
                                ConflictPolicy c = ConflictPolicy::Ask) {
    TransferRequest r;
    r.direction = TransferDirection::Download;
    r.localPath = to;
    r.remotePath = from;
    r.conflict = c;
    return r;
}
static std::size_t leftovers(const fs::path& d) {
    std::size_t n = 0;
    for (const auto& e : fs::directory_iterator(d))
        n += e.path().filename().string().find(".zenor-part") != std::string::npos ? 1U : 0U;
    return n;
}

ZTEST(pastas_e_arquivos) {
    Link l;
    ZCHECK(l.client.ready());
    const auto base = dir() / "a";
    ZCHECK(l.wait([&](auto h) { l.client.makePath(base / "b" / "c", h); }).ok());
    ZCHECK(fs::is_directory(base / "b" / "c"));
    (void)zenor::core::writeFileAtomically(base / "x\xC3\xA7.txt", "1234");
    fs::create_symlink("/etc", base / "atalho");
    std::vector<SftpEntry> entries;
    bool done = false;
    l.client.list(base, [&](const SftpReply& r, std::vector<SftpEntry> e) {
        ZCHECK(r.ok());
        entries = std::move(e);
        done = true;
    });
    l.run([&] { return done; });
    ZCHECK_EQ(entries.size(), std::size_t{3});
    for (const auto& e : entries) {
        if (e.name == "atalho")
            ZCHECK(e.attributes.isSymlink());
        if (e.name == "x\xC3\xA7.txt")
            ZCHECK(e.attributes.size == 4 && !e.owner.empty());
    }
    // Apagar a pasta apaga o link, não o que ele aponta.
    ZCHECK(l.wait([&](auto h) { l.client.removeTree(base, h); }).ok());
    ZCHECK(!fs::exists(base) && fs::exists("/etc/passwd"));
    ZCHECK(l.wait([&](auto h) { l.client.stat(base, h); }).status == SftpStatus::NoSuchFile);
}

ZTEST(ida_e_volta) {
    Link l;
    for (const std::size_t size :
         {std::size_t{0}, std::size_t{1}, std::size_t{32768}, std::size_t{5000001}}) {
        const auto bytes = randomBytes(size);
        const auto src = dir() / ("src" + std::to_string(size));
        const auto dst = dir() / "novo" / ("dst" + std::to_string(size));
        const auto back = dir() / ("back" + std::to_string(size));
        (void)zenor::core::writeFileAtomically(src, bytes);
        ZCHECK(l.transfer(upload(src, dst)).outcome == TransferOutcome::Completed);
        ZCHECK(read(dst) == bytes);
        ZCHECK(l.transfer(download(dst, back)).outcome == TransferOutcome::Completed);
        ZCHECK(read(back) == bytes);
    }
    ZCHECK_EQ(leftovers(dir()), std::size_t{0});
    ZCHECK_EQ(leftovers(dir() / "novo"), std::size_t{0});
}

ZTEST(conflitos) {
    Link l;
    const auto src = dir() / "c-src";
    const auto dst = dir() / "c-dst";
    (void)zenor::core::writeFileAtomically(src, "novo");
    (void)zenor::core::writeFileAtomically(dst, "velho");
    ZCHECK(l.transfer(upload(src, dst)).outcome == TransferOutcome::Conflict);
    ZCHECK(l.transfer(upload(src, dst, ConflictPolicy::Skip)).outcome == TransferOutcome::Skipped);
    ZCHECK_EQ(read(dst), std::string("velho"));
    const auto renamed = l.transfer(upload(src, dst, ConflictPolicy::Rename));
    ZCHECK(renamed.outcome == TransferOutcome::Completed && renamed.finalPath != dst.string());
    ZCHECK_EQ(read(renamed.finalPath), std::string("novo"));
    ZCHECK(l.transfer(upload(src, dst, ConflictPolicy::Overwrite)).outcome == TransferOutcome::Completed);
    ZCHECK_EQ(read(dst), std::string("novo"));
    ZCHECK(l.transfer(download(dst, src)).outcome == TransferOutcome::Conflict);
    ZCHECK(l.transfer(upload(dir() / "nao-existe", dst)).error == "local-read");
}

ZTEST(editar_remoto) {
    Link l;
    const auto remote = dir() / "e-remoto";
    const auto local = dir() / "e-local";
    (void)zenor::core::writeFileAtomically(remote, "original");
    fs::permissions(remote, fs::perms(0640));
    const auto got = l.transfer(download(remote, local));
    ZCHECK(got.outcome == TransferOutcome::Completed && got.size == 8 && got.mtime != 0);
    (void)zenor::core::writeFileAtomically(local, "editado!!");
    auto r = upload(local, remote);
    r.checkUnchanged = true;
    r.expectedSize = got.size;
    r.expectedMtime = got.mtime;
    const auto sent = l.transfer(r);
    ZCHECK(sent.outcome == TransferOutcome::Completed);
    ZCHECK_EQ(read(remote), std::string("editado!!"));
    ZCHECK((fs::status(remote).permissions() & fs::perms::all) == fs::perms(0640));
    // Alguém mudou o arquivo no servidor: pergunta, não substitui.
    (void)zenor::core::writeFileAtomically(remote, "de outra pessoa");
    r.expectedSize = sent.size;
    r.expectedMtime = sent.mtime;
    const auto conflict = l.transfer(r);
    ZCHECK(conflict.outcome == TransferOutcome::Conflict && conflict.conflictChanged);
    ZCHECK_EQ(read(remote), std::string("de outra pessoa"));
}

ZTEST(queda_e_retomada) {
    const auto bytes = randomBytes(30 * 1024 * 1024);
    const auto src = dir() / "r-src";
    const auto dst = dir() / "r-pasta" / "r-dst";
    fs::create_directories(dst.parent_path());
    (void)zenor::core::writeFileAtomically(src, bytes);
    for (const auto direction : {TransferDirection::Upload, TransferDirection::Download}) {
        fs::remove(dst);
        auto r = direction == TransferDirection::Upload ? upload(src, dst) : download(src, dst);
        {
            Link l;
            r.id = 900;
            l.engine.start(r);
            l.run([&] { return l.progress[900] > bytes.size() / 2; });
            ::kill(l.pid, SIGKILL); // a conexão cai no meio
            l.client.abort();
            l.engine.abortAll();
            ZCHECK(l.results[900].outcome == TransferOutcome::Failed);
        }
        ZCHECK(!fs::exists(dst)); // nunca um arquivo final pela metade
        ZCHECK_EQ(leftovers(dst.parent_path()), std::size_t{1});
        Link l;
        std::uint64_t first = 0;
        l.onProgress = [&](std::uint64_t done) { first = first == 0 ? done : first; };
        ZCHECK(l.transfer(r).outcome == TransferOutcome::Completed);
        ZCHECK(first > bytes.size() / 4); // continuou, não recomeçou
        ZCHECK(read(dst) == bytes);
        ZCHECK_EQ(leftovers(dst.parent_path()), std::size_t{0});
    }
}

ZTEST(cancelar) {
    Link l;
    const auto src = dir() / "r-src";
    const auto dst = dir() / "cancelado";
    auto r = upload(src, dst);
    r.id = 901;
    l.engine.start(r);
    l.run([&] { return l.progress[901] > 100000; });
    l.engine.cancel(901);
    ZCHECK(l.results[901].outcome == TransferOutcome::Canceled);
    ZCHECK(!fs::exists(dst));
    ZCHECK(l.wait([&](auto h) { l.client.realpath(".", h); }).ok()); // a conexão segue útil
}

ZTEST(servidor_malcomportado) {
    std::mt19937 g(7);
    for (int round = 0; round < 3000; ++round) {
        std::string sent;
        SftpClient c([&](std::string d) { sent += d; });
        c.start([](bool) {});
        std::string in("\0\0\0\5\2\0\0\0\3", 9);
        if (round % 3 != 0)
            (void)c.feed(in);
        c.list("/", [](const SftpReply&, std::vector<SftpEntry>) {});
        c.stat("/x", [](const SftpReply&) {});
        for (int i = 0; i < 5; ++i) {
            std::string p(4 + g() % 60, '\0');
            for (auto& b : p)
                b = static_cast<char>(g() % 4 == 0 ? g() : g() % 4);
            const auto n = p.size() - 4;
            p[0] = p[1] = p[2] = '\0';
            p[3] = static_cast<char>(g() % 10 == 0 ? g() % 128 : n);
            if (n > 5) {
                p[4] = static_cast<char>(101 + g() % 5);
                p[5] = p[6] = p[7] = '\0';
                p[8] = static_cast<char>(g() % 4);
            }
            if (!c.feed(p))
                break;
        }
        c.abort();
    }
    ZCHECK(true);
}

int main(int argc, char** argv) {
    ::signal(SIGPIPE, SIG_IGN);
    gServer = argc > 1 ? argv[1] : "";
    if (gServer.empty() || ::access(gServer.c_str(), X_OK) != 0) {
        std::puts("sftp-server ausente: teste pulado");
        return 77;
    }
    const int rc = ztest::runAll();
    fs::remove_all(dir());
    return rc;
}
