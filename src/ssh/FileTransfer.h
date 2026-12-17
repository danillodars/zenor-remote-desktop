#pragma once

#include "ssh/SftpClient.h"
#include "transfer/TransferQueue.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace zenor::ssh {

// Transferências SFTP (PRD SSH, ARQ-03, ARQ-04, ARQ-05): vários blocos em
// andamento, nome temporário até o fim e retomada de onde parou. Roda na
// thread da sessão; quem decide a ordem é a TransferQueue da interface.
struct TransferRequest {
    std::uint64_t id = 0;
    transfer::TransferDirection direction = transfer::TransferDirection::Upload;
    std::string localPath;
    std::string remotePath;
    transfer::ConflictPolicy conflict = transfer::ConflictPolicy::Ask;
    // Edição de um arquivo remoto: só substitui se o do servidor ainda for o
    // que foi baixado (tamanho e data); senão, é conflito.
    bool checkUnchanged = false;
    std::uint64_t expectedSize = 0;
    std::uint32_t expectedMtime = 0;
};

enum class TransferOutcome : std::uint8_t { Completed, Failed, Canceled, Conflict, Skipped };

struct TransferResult {
    std::uint64_t id = 0;
    TransferOutcome outcome = TransferOutcome::Completed;
    std::string error;      // id estável: "permission", "no-space", "local-read"...
    std::string detail;     // texto do servidor ou do sistema
    std::string finalPath;  // destino usado (muda ao renomear)
    std::uint64_t size = 0; // como ficou no servidor
    std::uint32_t mtime = 0;
    bool conflictChanged = false; // conflito porque o arquivo mudou no servidor
};

class FileTransferEngine {
  public:
    struct Callbacks {
        std::function<void(std::uint64_t id, std::uint64_t done, std::uint64_t total)> progress;
        std::function<void(const TransferResult&)> finished;
    };

    FileTransferEngine(SftpClient& client, Callbacks callbacks);
    ~FileTransferEngine();

    void start(const TransferRequest& request);
    // O que já foi transferido fica no arquivo temporário, para retomar.
    void cancel(std::uint64_t id);
    void abortAll(); // conexão perdida
    [[nodiscard]] std::size_t active() const { return jobs_.size(); }

    // Nome do arquivo temporário: muda com o tamanho e a data da origem, para
    // nunca retomar sobre uma versão diferente.
    [[nodiscard]] static std::string partialName(const std::string& fileName, std::uint64_t size,
                                                 std::int64_t mtime);

  private:
    struct Job;
    using JobPtr = std::shared_ptr<Job>;

    void finish(const JobPtr& job, TransferOutcome outcome, const std::string& error = {},
                const std::string& detail = {});
    void fail(const JobPtr& job, const SftpReply& reply);
    [[nodiscard]] static bool alive(const JobPtr& job);

    void beginUpload(const JobPtr& job);
    void uploadTarget(const JobPtr& job);
    void openUpload(const JobPtr& job);
    void pumpUpload(const JobPtr& job);
    void finishUpload(const JobPtr& job);
    void nextFreeRemoteName(const JobPtr& job, int attempt, std::function<void()> then);

    void beginDownload(const JobPtr& job);
    void openDownload(const JobPtr& job);
    void pumpDownload(const JobPtr& job);
    void finishDownload(const JobPtr& job);

    SftpClient& client_;
    Callbacks callbacks_;
    std::map<std::uint64_t, JobPtr> jobs_;
};

} // namespace zenor::ssh
