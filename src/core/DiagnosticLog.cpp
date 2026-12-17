#include "core/DiagnosticLog.h"

#include "core/RdpFile.h" // utf8ToUtf16Le

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <fstream>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zenor::core {

namespace fs = std::filesystem;

namespace {

constexpr const char* kBaseName = "zenor";
constexpr const char* kRedacted = "****";

fs::path fileAt(const fs::path& dir, int index) {
    if (index == 0)
        return dir / (std::string(kBaseName) + ".log");
    return dir / (std::string(kBaseName) + "." + std::to_string(index) + ".log");
}

void replaceAll(std::string& text, const std::string& needle, const std::string& with) {
    if (needle.empty())
        return;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        text.replace(pos, needle.size(), with);
        pos += with.size();
    }
}

bool writeAll(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = ::write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

// As últimas 'lines' linhas de um arquivo (sem ler arquivos enormes inteiros
// para a memória: só os últimos 2 MB).
std::deque<std::string> lastLines(const fs::path& file, std::size_t lines) {
    std::deque<std::string> out;
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return out;
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    const std::streamoff window = 2 * 1024 * 1024;
    const bool partial = size > window;
    in.seekg(partial ? size - window : 0);
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (first && partial) { // a primeira linha da janela pode estar cortada
            first = false;
            continue;
        }
        first = false;
        out.push_back(line);
        if (out.size() > lines)
            out.pop_front();
    }
    return out;
}

} // namespace

std::string logTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm local{};
    localtime_r(&seconds, &local);
    char buffer[32];
    const std::size_t n = std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M:%S", &local);
    char out[40];
    std::snprintf(out, sizeof out, "%.*s.%03d", static_cast<int>(n), buffer, static_cast<int>(ms));
    return out;
}

std::string redactSecrets(std::string text, const std::vector<std::string>& secrets) {
    for (const auto& secret : secrets) {
        if (secret.empty())
            continue;
        replaceAll(text, secret, kRedacted);
        replaceAll(text, text::utf8ToUtf16Le(secret), kRedacted);
    }
    return text;
}

DiagnosticLog& DiagnosticLog::instance() {
    // Nunca destruído: o FreeRDP ainda escreve no log enquanto o processo
    // termina, depois da destruição dos objetos estáticos.
    static auto* log = new DiagnosticLog;
    return *log;
}

DiagnosticLog::~DiagnosticLog() {
    const std::lock_guard<std::mutex> lock(mutex_);
    closeLocked();
    for (auto& s : secrets_)
        std::fill(s.begin(), s.end(), '\0');
}

bool DiagnosticLog::enable(const Config& config) {
    const std::lock_guard<std::mutex> lock(mutex_);
    closeLocked();
    config_ = config;
    if (config_.maxFiles < 1)
        config_.maxFiles = 1;
    if (config_.maxFileBytes < 4096)
        config_.maxFileBytes = 4096;
    if (!openLocked()) {
        config_ = {};
        return false;
    }
    return true;
}

void DiagnosticLog::disable() {
    const std::lock_guard<std::mutex> lock(mutex_);
    closeLocked();
}

bool DiagnosticLog::enabled() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return fd_ >= 0;
}

fs::path DiagnosticLog::directory() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return config_.directory;
}

fs::path DiagnosticLog::currentFile() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return config_.directory.empty() ? fs::path() : fileAt(config_.directory, 0);
}

bool DiagnosticLog::openLocked() {
    if (config_.directory.empty())
        return false;
    std::error_code ec;
    fs::create_directories(config_.directory, ec);
    if (!fs::is_directory(config_.directory, ec))
        return false;
    fs::permissions(config_.directory, fs::perms::owner_all, fs::perm_options::replace, ec);
    if (ec)
        return false;
    const fs::path file = fileAt(config_.directory, 0);
    fd_ = ::open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd_ < 0)
        return false;
    ::fchmod(fd_, 0600); // arquivo antigo com outras permissões
    struct stat st{};
    size_ = ::fstat(fd_, &st) == 0 ? static_cast<std::uintmax_t>(st.st_size) : 0;
    if (size_ >= config_.maxFileBytes)
        rotateLocked();
    return fd_ >= 0;
}

void DiagnosticLog::closeLocked() {
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    size_ = 0;
}

void DiagnosticLog::rotateLocked() {
    closeLocked();
    std::error_code ec;
    const int last = config_.maxFiles - 1;
    if (last == 0) {
        fs::remove(fileAt(config_.directory, 0), ec); // um arquivo só: recomeça
    } else {
        fs::remove(fileAt(config_.directory, last), ec);
        for (int i = last - 1; i >= 0; --i) {
            const fs::path from = fileAt(config_.directory, i);
            if (fs::exists(fs::symlink_status(from, ec)))
                fs::rename(from, fileAt(config_.directory, i + 1), ec);
        }
    }
    const fs::path file = fileAt(config_.directory, 0);
    fd_ = ::open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
    size_ = 0;
}

void DiagnosticLog::writeLineLocked(const std::string& line) {
    if (fd_ < 0)
        return;
    std::string text = redactSecrets(line, secrets_);
    // Uma linha por mensagem: quebras internas viram " | ".
    std::replace(text.begin(), text.end(), '\r', ' ');
    replaceAll(text, "\n", " | ");
    text += '\n';
    if (size_ > 0 && size_ + text.size() > config_.maxFileBytes)
        rotateLocked();
    if (fd_ < 0)
        return;
    if (writeAll(fd_, text.data(), text.size()))
        size_ += text.size();
}

void DiagnosticLog::write(std::string_view level, std::string_view source, std::string_view text) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ < 0)
        return;
    std::string line = logTimestamp();
    line += " [t" + std::to_string(attempt_) + "] ";
    line += level;
    line += ' ';
    line += source;
    line += ": ";
    line += text;
    writeLineLocked(line);
}

void DiagnosticLog::writeFormatted(std::string_view formatted) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ < 0)
        return;
    std::string line = logTimestamp();
    line += " [t" + std::to_string(attempt_) + "] ";
    line += formatted;
    writeLineLocked(line);
}

void DiagnosticLog::addSecret(const std::string& secret) {
    if (secret.empty())
        return;
    const std::lock_guard<std::mutex> lock(mutex_);
    secrets_.push_back(secret);
    // Os mais longos primeiro: um segredo que contém outro some inteiro.
    std::stable_sort(secrets_.begin(), secrets_.end(),
                     [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
}

void DiagnosticLog::removeSecret(const std::string& secret) {
    if (secret.empty())
        return;
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(secrets_.begin(), secrets_.end(), secret);
    if (it == secrets_.end())
        return;
    std::fill(it->begin(), it->end(), '\0');
    secrets_.erase(it);
}

std::uint64_t DiagnosticLog::beginAttempt() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return ++attempt_;
}

std::uint64_t DiagnosticLog::currentAttempt() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return attempt_;
}

void DiagnosticLog::setLastError(const std::string& summary) {
    const std::lock_guard<std::mutex> lock(mutex_);
    lastError_ = redactSecrets(summary, secrets_);
}

std::string DiagnosticLog::lastError() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

std::vector<std::string> DiagnosticLog::tail(std::size_t lines) const {
    fs::path dir;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        dir = config_.directory;
    }
    std::vector<std::string> out;
    if (dir.empty() || lines == 0)
        return out;
    auto current = lastLines(fileAt(dir, 0), lines);
    if (current.size() < lines) {
        auto previous = lastLines(fileAt(dir, 1), lines - current.size());
        out.assign(previous.begin(), previous.end());
    }
    out.insert(out.end(), current.begin(), current.end());
    return out;
}

} // namespace zenor::core
