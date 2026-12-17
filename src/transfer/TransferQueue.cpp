#include "transfer/TransferQueue.h"

#include <algorithm>

namespace zenor::transfer {

std::uint64_t TransferQueue::enqueue(TransferDirection direction, std::string sourcePath,
                                     std::string destinationPath, std::uint64_t totalBytes) {
    TransferItem item;
    item.id = nextId_++;
    item.direction = direction;
    item.sourcePath = std::move(sourcePath);
    item.destinationPath = std::move(destinationPath);
    item.totalBytes = totalBytes;
    items_.push_back(item);
    notify(items_.back());
    return item.id;
}

std::optional<std::uint64_t> TransferQueue::nextToActivate(std::size_t maxActive) {
    const auto active =
        static_cast<std::size_t>(std::count_if(items_.begin(), items_.end(), [](const TransferItem& i) {
            return i.state == TransferState::Active;
        }));
    if (active >= maxActive)
        return std::nullopt;
    for (auto& item : items_) {
        if (item.state == TransferState::Queued) {
            item.state = TransferState::Active;
            ++item.attempts;
            notify(item);
            return item.id;
        }
    }
    return std::nullopt;
}

const TransferItem* TransferQueue::find(std::uint64_t id) const {
    for (const auto& item : items_)
        if (item.id == id)
            return &item;
    return nullptr;
}

TransferItem* TransferQueue::findMutable(std::uint64_t id) {
    for (auto& item : items_)
        if (item.id == id)
            return &item;
    return nullptr;
}

bool TransferQueue::updateProgress(std::uint64_t id, std::uint64_t doneBytes) {
    auto* item = findMutable(id);
    if (item == nullptr || item->state != TransferState::Active)
        return false;
    item->doneBytes = std::min(doneBytes, item->totalBytes);
    notify(*item);
    return true;
}

bool TransferQueue::markCompleted(std::uint64_t id) {
    auto* item = findMutable(id);
    if (item == nullptr || item->state != TransferState::Active)
        return false;
    item->doneBytes = item->totalBytes;
    item->state = TransferState::Completed;
    notify(*item);
    return true;
}

bool TransferQueue::markFailed(std::uint64_t id, std::string error) {
    auto* item = findMutable(id);
    if (item == nullptr || (item->state != TransferState::Active && item->state != TransferState::Queued))
        return false;
    item->state = TransferState::Failed;
    item->error = std::move(error);
    notify(*item);
    return true;
}

bool TransferQueue::cancel(std::uint64_t id) {
    auto* item = findMutable(id);
    if (item == nullptr)
        return false;
    switch (item->state) {
    case TransferState::Queued:
    case TransferState::Active:
    case TransferState::Paused:
        item->state = TransferState::Canceled;
        notify(*item);
        return true;
    default:
        return false;
    }
}

bool TransferQueue::retry(std::uint64_t id) {
    auto* item = findMutable(id);
    if (item == nullptr || (item->state != TransferState::Failed && item->state != TransferState::Canceled))
        return false;
    item->state = TransferState::Queued;
    item->doneBytes = 0;
    item->error.clear();
    notify(*item);
    return true;
}

bool TransferQueue::pause(std::uint64_t id) {
    auto* item = findMutable(id);
    if (item == nullptr || item->state != TransferState::Active)
        return false;
    item->state = TransferState::Paused;
    notify(*item);
    return true;
}

bool TransferQueue::resume(std::uint64_t id) {
    auto* item = findMutable(id);
    if (item == nullptr || item->state != TransferState::Paused)
        return false;
    item->state = TransferState::Queued;
    notify(*item);
    return true;
}

void TransferQueue::clearFinished() {
    std::erase_if(items_, [](const TransferItem& i) {
        return i.state == TransferState::Completed || i.state == TransferState::Canceled;
    });
}

void TransferQueue::notify(const TransferItem& item) {
    if (listener_)
        listener_(item);
}

} // namespace zenor::transfer
