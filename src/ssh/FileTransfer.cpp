#include "ssh/FileTransfer.h"

#include "core/Sha256.h"
#include "transfer/PathSafety.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zenor::ssh {

using transfer::ConflictPolicy;
using transfer::TransferDirection;

namespace {
constexpr std::uint32_t kBlock = 32768;
// Blocos em andamento por arquivo: 2 MiB enchem uma rede de 1 Gbit/s com
// 16 ms de ida e volta.
constexpr std::size_t kWindow = 64;
// Ao retomar um envio, o fim do arquivo parcial é reenviado: os últimos
// blocos podem não ter chegado em ordem.
constexpr std::uint64_t kResumeMargin = static_cast<std::uint64_t>(kBlock) * kWindow;
} // namespace

struct FileTransferEngine::Job {
    TransferRequest request;
    bool done = false;
    int fd = -1;
    std::string handle;
    std::string partial;  // caminho temporário (remoto no envio, local no download)
    bool inPlace = false; // grava direto no destino, para manter o dono
    bool triedMakePath = false;
    bool targetExists = false;
    SftpAttributes target; // o que já existe no destino
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    mode_t mode = 0644;
    std::uint64_t next = 0;      // próximo deslocamento a pedir
    std::uint64_t completed = 0; // bytes confirmados
    std::size_t inFlight = 0;
    bool finishing = false;
    // Blocos de download que chegaram antes do anterior.
    std::map<std::uint64_t, std::string> early;
    std::uint64_t written = 0;

    ~Job() {
        if (fd >= 0)
            ::close(fd);
    }
};

FileTransferEngine::FileTransferEngine(SftpClient& client, Callbacks callbacks)
    : client_(client), callbacks_(std::move(callbacks)) {}

FileTransferEngine::~FileTransferEngine() {
    for (auto& [id, job] : jobs_)
        job->done = true;
}

std::string FileTransferEngine::partialName(const std::string& fileName, std::uint64_t size,
                                            std::int64_t mtime) {
    const auto tag = core::sha256Hex(fileName + "/" + std::to_string(size) + "/" + std::to_string(mtime));
    std::string base = fileName;
    if (base.size() > 200)
        base.resize(200);
    return "." + base + "." + tag.substr(0, 8) + ".zenor-part";
}

bool FileTransferEngine::alive(const JobPtr& job) {
    return !job->done;
}

void FileTransferEngine::finish(const JobPtr& job, TransferOutcome outcome, const std::string& error,
                                const std::string& detail) {
    if (job->done)
        return;
    job->done = true;
    if (!job->handle.empty())
        client_.close(std::exchange(job->handle, {}), {});
    if (job->fd >= 0)
        ::close(std::exchange(job->fd, -1));
    TransferResult r;
    r.id = job->request.id;
    r.outcome = outcome;
    r.error = error;
    r.detail = detail;
    r.finalPath = job->request.direction == TransferDirection::Upload ? job->request.remotePath
                                                                      : job->request.localPath;
    r.size = job->size;
    r.mtime = job->target.mtime;
    r.conflictChanged = job->request.checkUnchanged && outcome == TransferOutcome::Conflict;
    jobs_.erase(job->request.id);
    callbacks_.finished(r);
}

void FileTransferEngine::fail(const JobPtr& job, const SftpReply& reply) {
    const char* id = "server";
    switch (reply.status) {
    case SftpStatus::NoSuchFile:
        id = "missing";
        break;
    case SftpStatus::PermissionDenied:
        id = "permission";
        break;
    case SftpStatus::NoConnection:
    case SftpStatus::ConnectionLost:
        id = "connection";
        break;
    default:
        break;
    }
    finish(job, TransferOutcome::Failed, id, reply.message);
}

void FileTransferEngine::start(const TransferRequest& request) {
    auto job = std::make_shared<Job>();
    job->request = request;
    jobs_[request.id] = job;
    if (request.direction == TransferDirection::Upload)
        beginUpload(job);
    else
        beginDownload(job);
}

void FileTransferEngine::cancel(std::uint64_t id) {
    if (const auto it = jobs_.find(id); it != jobs_.end())
        finish(JobPtr(it->second), TransferOutcome::Canceled);
}

void FileTransferEngine::abortAll() {
    while (!jobs_.empty()) {
        const JobPtr job = jobs_.begin()->second;
        job->handle.clear(); // não há mais a quem pedir o fechamento
        finish(job, TransferOutcome::Failed, "connection");
    }
}

// --- Envio -------------------------------------------------------------------

void FileTransferEngine::beginUpload(const JobPtr& job) {
    job->fd = ::open(job->request.localPath.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st {};
    if (job->fd < 0 || ::fstat(job->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        finish(job, TransferOutcome::Failed, "local-read", std::strerror(errno));
        return;
    }
    job->size = static_cast<std::uint64_t>(st.st_size);
    job->mtime = st.st_mtime;
    job->mode = st.st_mode & 0777;
    client_.stat(job->request.remotePath, [this, job](const SftpReply& r) {
        if (!alive(job))
            return;
        if (r.status == SftpStatus::ConnectionLost || r.status == SftpStatus::NoConnection) {
            fail(job, r);
            return;
        }
        job->targetExists = r.ok();
        job->target = r.attributes;
        const auto& q = job->request;
        if (!job->targetExists) {
            if (q.checkUnchanged && q.conflict == ConflictPolicy::Ask) {
                finish(job, TransferOutcome::Conflict); // apagado no servidor durante a edição
                return;
            }
            uploadTarget(job);
            return;
        }
        if (job->target.isDirectory()) {
            finish(job, TransferOutcome::Failed, "is-directory");
            return;
        }
        if (q.checkUnchanged && job->target.size == q.expectedSize && job->target.mtime == q.expectedMtime) {
            uploadTarget(job);
            return;
        }
        switch (q.conflict) {
        case ConflictPolicy::Ask:
            finish(job, TransferOutcome::Conflict);
            break;
        case ConflictPolicy::Skip:
            finish(job, TransferOutcome::Skipped);
            break;
        case ConflictPolicy::Overwrite:
            uploadTarget(job);
            break;
        case ConflictPolicy::Rename:
            nextFreeRemoteName(job, 1, [this, job] {
                job->targetExists = false;
                job->target = {};
                uploadTarget(job);
            });
            break;
        }
    });
}

void FileTransferEngine::nextFreeRemoteName(const JobPtr& job, int attempt, std::function<void()> then) {
    const std::string original = job->request.remotePath;
    const std::string name = remoteFileName(original);
    const auto dot = name.rfind('.');
    const std::string stem = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
    const std::string ext = dot == std::string::npos || dot == 0 ? std::string() : name.substr(dot);
    const std::string candidate =
        joinRemotePath(remoteParent(original), stem + " (" + std::to_string(attempt) + ")" + ext);
    client_.lstat(candidate, [this, job, attempt, candidate, then = std::move(then)](const SftpReply& r) {
        if (!alive(job))
            return;
        if (r.status == SftpStatus::NoSuchFile) {
            job->request.remotePath = candidate;
            then();
        } else if (!r.ok() || attempt >= 1000) {
            fail(job, r);
        } else {
            nextFreeRemoteName(job, attempt + 1, then);
        }
    });
}

void FileTransferEngine::uploadTarget(const JobPtr& job) {
    const auto proceed = [this, job] {
        const std::string& path = job->request.remotePath;
        job->partial =
            joinRemotePath(remoteParent(path), partialName(remoteFileName(path), job->size, job->mtime));
        if (job->size <= kResumeMargin) {
            openUpload(job);
            return;
        }
        // Há um envio interrompido deste mesmo arquivo?
        client_.lstat(job->partial, [this, job](const SftpReply& r) {
            if (!alive(job))
                return;
            if (r.ok() && r.attributes.isRegular() && r.attributes.size <= job->size &&
                r.attributes.size > kResumeMargin)
                job->next = r.attributes.size - kResumeMargin;
            openUpload(job);
        });
    };
    if (!job->targetExists) {
        proceed();
        return;
    }
    // Destino por trás de um link: substitui o arquivo, não o link.
    client_.realpath(job->request.remotePath, [this, job, proceed](const SftpReply& r) {
        if (!alive(job))
            return;
        if (r.ok() && r.names.size() == 1 && !r.names.front().name.empty())
            job->request.remotePath = r.names.front().name;
        proceed();
    });
}

void FileTransferEngine::openUpload(const JobPtr& job) {
    SftpAttributes attributes;
    attributes.hasPermissions = true;
    attributes.permissions = job->targetExists && job->target.hasPermissions
                                 ? job->target.permissions & 07777U
                                 : static_cast<std::uint32_t>(job->mode);
    std::uint32_t flags = SftpClient::Write | SftpClient::Create;
    if (job->inPlace || job->next == 0)
        flags |= SftpClient::Truncate;
    const std::string path = job->inPlace ? job->request.remotePath : job->partial;
    client_.open(path, flags, attributes, [this, job](const SftpReply& r) {
        if (!alive(job)) {
            if (r.ok())
                client_.close(r.handle, {});
            return;
        }
        if (r.status == SftpStatus::NoSuchFile && !job->triedMakePath) {
            // Envio de pasta: cria as pastas que faltam.
            job->triedMakePath = true;
            client_.makePath(remoteParent(job->request.remotePath), [this, job](const SftpReply& made) {
                if (!alive(job))
                    return;
                if (made.ok())
                    openUpload(job);
                else
                    fail(job, made);
            });
            return;
        }
        if (!r.ok()) {
            // Pasta sem permissão de escrita, mas o arquivo pode ser gravado.
            if (!job->inPlace && job->targetExists && r.status == SftpStatus::PermissionDenied) {
                job->inPlace = true;
                job->next = 0;
                openUpload(job);
                return;
            }
            fail(job, r);
            return;
        }
        job->handle = r.handle;
        const bool otherOwner = job->targetExists && !job->inPlace && job->target.hasOwner;
        if (!otherOwner) {
            job->completed = job->next;
            pumpUpload(job);
            return;
        }
        // O arquivo novo tem de ficar com o dono e as permissões do antigo.
        // Se o servidor não deixa, grava por cima do próprio arquivo.
        SftpAttributes keep;
        keep.hasOwner = true;
        keep.uid = job->target.uid;
        keep.gid = job->target.gid;
        keep.hasPermissions = job->target.hasPermissions;
        keep.permissions = job->target.permissions & 07777U;
        client_.fsetstat(job->handle, keep, [this, job](const SftpReply& set) {
            if (!alive(job))
                return;
            if (!set.ok()) {
                client_.close(std::exchange(job->handle, {}), {});
                client_.remove(job->partial, {});
                job->inPlace = true;
                job->next = 0;
                openUpload(job);
                return;
            }
            job->completed = job->next;
            pumpUpload(job);
        });
    });
}

void FileTransferEngine::pumpUpload(const JobPtr& job) {
    std::string block;
    while (job->inFlight < kWindow && job->next < job->size) {
        block.resize(static_cast<std::size_t>(std::min<std::uint64_t>(kBlock, job->size - job->next)));
        ssize_t n = 0;
        do {
            n = ::pread(job->fd, block.data(), block.size(), static_cast<off_t>(job->next));
        } while (n < 0 && errno == EINTR);
        if (n <= 0) {
            // O arquivo encolheu ou não pôde ser lido no meio do envio.
            finish(job, TransferOutcome::Failed, "local-read", n < 0 ? std::strerror(errno) : "");
            return;
        }
        const std::uint64_t offset = job->next;
        job->next += static_cast<std::uint64_t>(n);
        ++job->inFlight;
        client_.write(job->handle, offset, std::string_view(block).substr(0, static_cast<std::size_t>(n)),
                      [this, job, n](const SftpReply& r) {
                          --job->inFlight;
                          if (!alive(job))
                              return;
                          if (!r.ok()) {
                              fail(job, r);
                              return;
                          }
                          job->completed += static_cast<std::uint64_t>(n);
                          callbacks_.progress(job->request.id, job->completed, job->size);
                          pumpUpload(job);
                      });
        if (!alive(job))
            return;
    }
    if (job->next >= job->size && job->inFlight == 0 && !job->finishing) {
        job->finishing = true;
        finishUpload(job);
    }
}

void FileTransferEngine::finishUpload(const JobPtr& job) {
    client_.close(std::exchange(job->handle, {}), [this, job](const SftpReply& closed) {
        if (!alive(job))
            return;
        if (!closed.ok()) { // disco cheio pode aparecer só aqui
            fail(job, closed);
            return;
        }
        const auto conclude = [this, job] {
            // Tamanho e data finais: a próxima gravação da edição compara com eles.
            client_.stat(job->request.remotePath, [this, job](const SftpReply& r) {
                if (!alive(job))
                    return;
                if (!r.ok() || r.attributes.size != job->size) {
                    finish(job, TransferOutcome::Failed, "verify", r.message);
                    return;
                }
                job->target = r.attributes;
                finish(job, TransferOutcome::Completed);
            });
        };
        if (job->inPlace) {
            conclude();
            return;
        }
        const auto renamed = [this, job, conclude](const SftpReply& r) {
            if (!alive(job))
                return;
            if (r.ok())
                conclude();
            else
                fail(job, r);
        };
        if (job->targetExists && !client_.renameReplaces()) {
            client_.remove(job->request.remotePath, [this, job, renamed](const SftpReply&) {
                if (alive(job))
                    client_.rename(job->partial, job->request.remotePath, renamed);
            });
            return;
        }
        client_.rename(job->partial, job->request.remotePath, renamed);
    });
}

// --- Download ----------------------------------------------------------------

void FileTransferEngine::beginDownload(const JobPtr& job) {
    client_.stat(job->request.remotePath, [this, job](const SftpReply& r) {
        if (!alive(job))
            return;
        if (!r.ok()) {
            fail(job, r);
            return;
        }
        if (!r.attributes.isRegular()) {
            finish(job, TransferOutcome::Failed, "not-regular");
            return;
        }
        job->target = r.attributes;
        job->size = r.attributes.size;
        job->mtime = r.attributes.mtime;
        openDownload(job);
    });
}

void FileTransferEngine::openDownload(const JobPtr& job) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path destination = job->request.localPath;
    const fs::path directory = destination.parent_path();
    fs::create_directories(directory, ec);
    if (fs::exists(fs::symlink_status(destination, ec))) {
        switch (job->request.conflict) {
        case ConflictPolicy::Ask:
            finish(job, TransferOutcome::Conflict);
            return;
        case ConflictPolicy::Skip:
            finish(job, TransferOutcome::Skipped);
            return;
        case ConflictPolicy::Rename:
            destination = directory / transfer::nextAvailableName(
                                          destination.filename().string(), [&](const std::string& name) {
                                              std::error_code e;
                                              return fs::exists(fs::symlink_status(directory / name, e));
                                          });
            job->request.localPath = destination.string();
            break;
        case ConflictPolicy::Overwrite:
            break;
        }
    }
    job->partial = (directory / partialName(destination.filename().string(), job->size, job->mtime)).string();
    // Um link com esse nome, posto por outro, não é seguido.
    job->fd = ::open(job->partial.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    struct stat st {};
    if (job->fd < 0 || ::fstat(job->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        finish(job, TransferOutcome::Failed, "local-write", std::strerror(errno));
        return;
    }
    // O parcial só cresce em ordem: o que existe é um começo válido.
    if (static_cast<std::uint64_t>(st.st_size) <= job->size)
        job->written = static_cast<std::uint64_t>(st.st_size);
    else if (::ftruncate(job->fd, 0) != 0)
        job->written = 0;
    job->next = job->written;
    client_.open(job->request.remotePath, SftpClient::Read, {}, [this, job](const SftpReply& r) {
        if (!alive(job)) {
            if (r.ok())
                client_.close(r.handle, {});
            return;
        }
        if (!r.ok()) {
            fail(job, r);
            return;
        }
        job->handle = r.handle;
        pumpDownload(job);
    });
}

void FileTransferEngine::pumpDownload(const JobPtr& job) {
    struct Reader {
        FileTransferEngine* engine;
        JobPtr job;
        std::uint64_t offset;
        std::uint32_t length;
        void operator()(const SftpReply& r) const {
            --job->inFlight;
            if (!alive(job))
                return;
            if (!r.ok()) {
                if (r.status == SftpStatus::Eof)
                    engine->finish(job, TransferOutcome::Failed, "changed"); // encolheu no servidor
                else
                    engine->fail(job, r);
                return;
            }
            if (r.data.empty() || r.data.size() > length) {
                engine->finish(job, TransferOutcome::Failed, "server");
                return;
            }
            if (r.data.size() < length) {
                // Resposta parcial: pede o resto deste bloco.
                const auto got = static_cast<std::uint32_t>(r.data.size());
                ++job->inFlight;
                engine->client_.read(job->handle, offset + got, length - got,
                                     Reader{engine, job, offset + got, length - got});
            }
            job->early[offset] = r.data;
            while (!job->early.empty() && job->early.begin()->first == job->written) {
                const std::string data = std::move(job->early.begin()->second);
                job->early.erase(job->early.begin());
                std::size_t done = 0;
                while (done < data.size()) {
                    const ssize_t n = ::pwrite(job->fd, data.data() + done, data.size() - done,
                                               static_cast<off_t>(job->written));
                    if (n < 0 && errno == EINTR)
                        continue;
                    if (n <= 0) {
                        engine->finish(job, TransferOutcome::Failed,
                                       errno == ENOSPC ? "no-space" : "local-write", std::strerror(errno));
                        return;
                    }
                    done += static_cast<std::size_t>(n);
                    job->written += static_cast<std::uint64_t>(n);
                }
            }
            engine->callbacks_.progress(job->request.id, job->written, job->size);
            engine->pumpDownload(job);
        }
    };
    while (job->inFlight < kWindow && job->next < job->size) {
        const auto length =
            static_cast<std::uint32_t>(std::min<std::uint64_t>(kBlock, job->size - job->next));
        const std::uint64_t offset = job->next;
        job->next += length;
        ++job->inFlight;
        client_.read(job->handle, offset, length, Reader{this, job, offset, length});
        if (!alive(job))
            return;
    }
    if (job->written >= job->size && job->inFlight == 0 && !job->finishing) {
        job->finishing = true;
        finishDownload(job);
    }
}

void FileTransferEngine::finishDownload(const JobPtr& job) {
    client_.close(std::exchange(job->handle, {}), {});
    // Só as permissões comuns, e nunca setuid; a máscara da pessoa vale.
    const mode_t mask = ::umask(0);
    ::umask(mask);
    const mode_t mode = job->target.hasPermissions ? (job->target.permissions & 0777U) | 0600U : 0644U;
    ::fchmod(job->fd, mode & ~mask);
    const struct timespec times[2] = {{0, UTIME_NOW}, {static_cast<time_t>(job->mtime), 0}};
    ::futimens(job->fd, times);
    if (::close(std::exchange(job->fd, -1)) != 0 ||
        ::rename(job->partial.c_str(), job->request.localPath.c_str()) != 0) {
        finish(job, TransferOutcome::Failed, "local-write", std::strerror(errno));
        return;
    }
    finish(job, TransferOutcome::Completed);
}

} // namespace zenor::ssh
