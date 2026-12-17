#include "security/CertificatePolicy.h"

#include "core/Paths.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace zenor::security {

namespace {
std::filesystem::path defaultStorePath() {
    return core::configDirectory() / "known_hosts";
}
} // namespace

CertificatePolicy::CertificatePolicy(std::filesystem::path storePath)
    : path_(storePath.empty() ? defaultStorePath() : std::move(storePath)) {
    load();
}

std::string CertificatePolicy::normalizeFingerprint(std::string fingerprint) {
    std::string out;
    out.reserve(fingerprint.size());
    for (const char c : fingerprint) {
        if (c == ':' || c == ' ')
            continue;
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string CertificatePolicy::keyFor(const std::string& host, std::uint16_t port) {
    std::string key = host;
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return key + ":" + std::to_string(port);
}

CertificateVerdict CertificatePolicy::evaluate(const CertificateInfo& info) const {
    const auto pinned = pinnedFingerprint(info.host, info.port);
    const auto current = normalizeFingerprint(info.fingerprintSha256);
    if (pinned) {
        return *pinned == current ? CertificateVerdict::Trusted : CertificateVerdict::Mismatch;
    }
    if (info.systemTrusted)
        return CertificateVerdict::Trusted;
    return CertificateVerdict::FirstContact;
}

void CertificatePolicy::apply(const CertificateInfo& info, CertificateDecision decision) {
    if (decision != CertificateDecision::AcceptAndPin)
        return;
    pins_[keyFor(info.host, info.port)] = normalizeFingerprint(info.fingerprintSha256);
    persist();
}

std::optional<std::string> CertificatePolicy::pinnedFingerprint(const std::string& host,
                                                                std::uint16_t port) const {
    const auto it = pins_.find(keyFor(host, port));
    if (it == pins_.end())
        return std::nullopt;
    return it->second;
}

void CertificatePolicy::load() {
    pins_.clear();
    std::ifstream in(path_);
    if (!in)
        return;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.front() == '#')
            continue;
        const auto space = line.find(' ');
        if (space == std::string::npos)
            continue;
        pins_[line.substr(0, space)] = normalizeFingerprint(line.substr(space + 1));
    }
}

void CertificatePolicy::persist() const {
    std::string out = "# zenor-remote-desktop: fingerprints SHA-256 aceitos por host:porta\n";
    for (const auto& [key, fp] : pins_)
        out += key + ' ' + fp + '\n';
    core::writeFileAtomically(path_, out);
}

} // namespace zenor::security
