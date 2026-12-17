#include "core/RecentConnections.h"

#include "core/Paths.h"
#include "core/RdpFile.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>

namespace zenor::core {

namespace {
// Formato: uma linha por entrada, "endereço<TAB>usuário<TAB>quando<TAB>erro"
// (as duas últimas colunas vieram na 0.4.0; arquivos antigos têm só as
// duas primeiras). Tabs e quebras de linha não fazem sentido em nenhum dos
// campos e são removidos.
std::string clean(std::string value) {
    std::erase_if(value, [](char c) { return c == '\t' || c == '\n' || c == '\r'; });
    return value;
}

std::int64_t now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
} // namespace

RecentConnections::RecentConnections(std::filesystem::path file)
    : file_(file.empty() ? configDirectory() / "recent" : std::move(file)) {
    reload();
}

std::optional<std::string> RecentConnections::usernameFor(const std::string& address) const {
    for (const auto& e : entries_)
        if (text::equalsIgnoreAsciiCase(e.address, address))
            return e.username;
    return std::nullopt;
}

void RecentConnections::touch(const std::string& address, const std::string& username) {
    const std::string a = clean(address);
    if (a.empty())
        return;
    std::erase_if(entries_, [&](const Entry& e) { return text::equalsIgnoreAsciiCase(e.address, a); });
    entries_.insert(entries_.begin(), Entry{a, clean(username), now(), {}});
    if (entries_.size() > kMaxEntries)
        entries_.resize(kMaxEntries);
    save();
}

bool RecentConnections::remove(const std::string& address) {
    const auto before = entries_.size();
    std::erase_if(entries_, [&](const Entry& e) { return text::equalsIgnoreAsciiCase(e.address, address); });
    if (entries_.size() == before)
        return false;
    save();
    return true;
}

void RecentConnections::setResult(const std::string& address, const std::string& error) {
    for (auto& e : entries_) {
        if (text::equalsIgnoreAsciiCase(e.address, address)) {
            e.lastError = clean(error);
            save();
            return;
        }
    }
}

void RecentConnections::restore(const Entry& entry, std::size_t index) {
    if (entry.address.empty())
        return;
    std::erase_if(entries_,
                  [&](const Entry& e) { return text::equalsIgnoreAsciiCase(e.address, entry.address); });
    entries_.insert(entries_.begin() + static_cast<std::ptrdiff_t>(std::min(index, entries_.size())), entry);
    if (entries_.size() > kMaxEntries)
        entries_.resize(kMaxEntries);
    save();
}

bool RecentConnections::reload() {
    entries_.clear();
    const auto bytes = readWholeFile(file_);
    if (!bytes)
        return false;
    std::size_t pos = 0;
    while (pos < bytes->size() && entries_.size() < kMaxEntries) {
        std::size_t end = bytes->find('\n', pos);
        if (end == std::string::npos)
            end = bytes->size();
        std::string line = bytes->substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;) {
            const auto tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (tab == std::string::npos)
                break;
            start = tab + 1;
        }
        Entry e;
        e.address = fields[0];
        if (fields.size() > 1)
            e.username = fields[1];
        if (fields.size() > 2)
            e.lastUsed = std::strtoll(fields[2].c_str(), nullptr, 10);
        if (fields.size() > 3)
            e.lastError = fields[3];
        if (!e.address.empty())
            entries_.push_back(std::move(e));
    }
    return true;
}

bool RecentConnections::save() const {
    std::string out;
    for (const auto& e : entries_) {
        out += e.address;
        out += '\t';
        out += e.username;
        out += '\t';
        out += std::to_string(e.lastUsed);
        out += '\t';
        out += e.lastError;
        out += '\n';
    }
    return writeFileAtomically(file_, out);
}

} // namespace zenor::core
