#include "CredentialVault.h"

#include <QMetaObject>

#include <algorithm>
#include <chrono>
#include <utility>

using zenor::security::StoredCredential;

namespace {

constexpr auto kShutdownGrace = std::chrono::seconds(3);

CredentialVault::Credential wrap(StoredCredential credential) {
    return {new StoredCredential(std::move(credential)), [](StoredCredential* c) {
                std::fill(c->secret.begin(), c->secret.end(), '\0');
                delete c;
            }};
}

} // namespace

CredentialVault::CredentialVault(std::unique_ptr<zenor::security::ICredentialStore> store, QObject* parent)
    : QObject(parent), store_(std::move(store)) {
    worker_ = std::thread([this] { work(); });
    enqueue({[this] {
                 const bool available = store_->available();
                 QMetaObject::invokeMethod(
                     this,
                     [this, available] {
                         probed_ = true;
                         available_ = available;
                         emit availableChanged();
                     },
                     Qt::QueuedConnection);
             },
             false});
}

CredentialVault::~CredentialVault() {
    {
        std::unique_lock<std::mutex> lock(mutex_);
        stopping_ = true;
        std::erase_if(tasks_, [](const Task& t) { return !t.mustFinish; });
        wake_.notify_all();
        if (unfinished_ > 0)
            idle_.wait_for(lock, kShutdownGrace, [this] { return unfinished_ == 0; });
        tasks_.clear();
    }
    store_->cancel(); // um processo do cofre ainda esperando não segura a saída
    worker_.join();
}

void CredentialVault::enqueue(Task task) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (task.mustFinish)
            ++unfinished_;
        tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void CredentialVault::work() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        wake_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
        if (tasks_.empty())
            return;
        Task task = std::move(tasks_.front());
        tasks_.pop_front();
        lock.unlock();
        task.run();
        const bool mustFinish = task.mustFinish;
        task = {}; // solta as senhas capturadas fora da trava
        lock.lock();
        if (mustFinish)
            --unfinished_;
        idle_.notify_all();
    }
}

std::optional<QString> CredentialVault::savedUser(const std::string& target) const {
    const auto it = users_.find(target);
    return it != users_.end() ? it->second : std::nullopt;
}

void CredentialVault::remember(const std::string& target, std::optional<QString> user) {
    const bool visible = savedUser(target) != user;
    users_[target] = std::move(user);
    if (visible)
        emit changed();
}

void CredentialVault::query(const std::string& target, bool refresh) {
    if (unavailable() || (!refresh && users_.count(target) != 0) || !pending_.insert(target).second)
        return;
    enqueue({[this, target] {
                 std::optional<QString> user;
                 if (store_->available())
                     if (const auto name = store_->lookupUsername(target))
                         user = QString::fromStdString(*name);
                 QMetaObject::invokeMethod(
                     this,
                     [this, target, user] {
                         pending_.erase(target);
                         remember(target, user);
                     },
                     Qt::QueuedConnection);
             },
             false});
}

void CredentialVault::lookup(const std::string& target, std::function<void(Credential)> done) {
    enqueue({[this, target, done = std::move(done)] {
                 Credential credential;
                 if (store_->available())
                     if (auto found = store_->lookup(target))
                         credential = wrap(std::move(*found));
                 QMetaObject::invokeMethod(
                     this,
                     [this, target, credential, done] {
                         remember(target, credential ? std::optional<QString>(
                                                           QString::fromStdString(credential->username))
                                                     : std::nullopt);
                         done(credential);
                     },
                     Qt::QueuedConnection);
             },
             false});
}

void CredentialVault::store(const std::string& target, const std::string& username, const std::string& secret,
                            std::function<void(bool)> done) {
    enqueue({[this, target, credential = wrap({username, secret}), done = std::move(done)] {
                 const bool ok =
                     store_->available() && store_->store(target, credential->username, credential->secret);
                 QMetaObject::invokeMethod(
                     this,
                     [this, target, ok, user = QString::fromStdString(credential->username), done] {
                         if (ok)
                             remember(target, user);
                         if (done)
                             done(ok);
                     },
                     Qt::QueuedConnection);
             },
             true});
}

void CredentialVault::erase(const std::string& target) {
    enqueue({[this, target] {
                 std::optional<QString> user;
                 if (store_->available()) {
                     store_->erase(target);
                     if (const auto left = store_->lookupUsername(target)) // não apagou
                         user = QString::fromStdString(*left);
                 }
                 QMetaObject::invokeMethod(
                     this, [this, target, user] { remember(target, user); }, Qt::QueuedConnection);
             },
             true});
}
