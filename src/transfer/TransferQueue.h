#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace zenor::transfer {

enum class TransferDirection : std::uint8_t { Upload, Download };

enum class TransferState : std::uint8_t {
    Queued,
    Active,
    Paused,
    Completed,
    Failed,
    Canceled,
};

enum class ConflictPolicy : std::uint8_t { Ask, Rename, Overwrite, Skip };

struct TransferItem {
    std::uint64_t id = 0;
    TransferDirection direction = TransferDirection::Upload;
    std::string sourcePath;
    std::string destinationPath;
    std::uint64_t totalBytes = 0;
    std::uint64_t doneBytes = 0;
    TransferState state = TransferState::Queued;
    std::string error;
    std::uint32_t attempts = 0;

    [[nodiscard]] double progress() const {
        return totalBytes == 0 ? 0.0 : static_cast<double>(doneBytes) / static_cast<double>(totalBytes);
    }
};

// Fila de transferências com progresso, cancelamento e repetição (plano §4.4).
// Modelo puro: o executor (canais FreeRDP) consome via nextToActivate() e
// reporta por updateProgress/markCompleted/markFailed.
class TransferQueue {
  public:
    using Listener = std::function<void(const TransferItem&)>;

    std::uint64_t enqueue(TransferDirection direction, std::string sourcePath, std::string destinationPath,
                          std::uint64_t totalBytes);

    // Próximo item Queued -> Active (respeita o limite de ativos simultâneos).
    std::optional<std::uint64_t> nextToActivate(std::size_t maxActive = 1);

    bool updateProgress(std::uint64_t id, std::uint64_t doneBytes);
    bool markCompleted(std::uint64_t id);
    bool markFailed(std::uint64_t id, std::string error);
    bool cancel(std::uint64_t id); // Queued/Active/Paused -> Canceled
    bool retry(std::uint64_t id);  // Failed/Canceled -> Queued (zera progresso)
    bool pause(std::uint64_t id);
    bool resume(std::uint64_t id);

    [[nodiscard]] const std::vector<TransferItem>& items() const { return items_; }
    [[nodiscard]] const TransferItem* find(std::uint64_t id) const;
    void clearFinished();

    void setListener(Listener listener) { listener_ = std::move(listener); }

  private:
    TransferItem* findMutable(std::uint64_t id);
    void notify(const TransferItem& item);

    std::vector<TransferItem> items_;
    std::uint64_t nextId_ = 1;
    Listener listener_;
};

} // namespace zenor::transfer
