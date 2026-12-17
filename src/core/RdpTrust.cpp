#include "core/RdpTrust.h"

#include "core/Paths.h"
#include "core/Sha256.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <string_view>

namespace zenor::core {

namespace {

// Linha de um arquivo próprio em trusted_rdp: "sha256 <64 dígitos>". Não se
// confunde com uma aprovação, cuja chave é sempre "host:porta".
constexpr std::string_view kOwnDocumentTag = "sha256";

bool isFingerprint(std::string_view text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

// Detalhes de uma aprovação, depois dos três números: "gateway=<valor>" e
// "unidade=<valor>" (uma por unidade). O valor vai com os bytes fora do
// conjunto seguro como %XX, porque os campos são separados por espaço.
constexpr std::string_view kGatewayField = "gateway=";
constexpr std::string_view kDriveField = "unidade=";

std::string escapeField(std::string_view value) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out;
    for (const char c : value) {
        const auto uc = static_cast<unsigned char>(c);
        const bool safe = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          c == '/' || c == '.' || c == '-' || c == '_' || c == ':';
        if (safe) {
            out += c;
        } else {
            out += '%';
            out += digits[uc >> 4];
            out += digits[uc & 0x0F];
        }
    }
    return out;
}

// nullopt se o valor não foi escrito por escapeField.
std::optional<std::string> unescapeField(std::string_view value) {
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] != '%') {
            out += value[i];
            continue;
        }
        if (i + 2 >= value.size())
            return std::nullopt;
        const int high = digit(value[i + 1]);
        const int low = digit(value[i + 2]);
        if (high < 0 || low < 0)
            return std::nullopt;
        out += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return out;
}

// Ficam as mais recentes (as do fim).
void trimToLimit(std::vector<std::string>& fingerprints) {
    if (fingerprints.size() > RdpTrustStore::kMaxOwnDocuments)
        fingerprints.erase(fingerprints.begin(),
                           fingerprints.end() - static_cast<std::ptrdiff_t>(RdpTrustStore::kMaxOwnDocuments));
}

} // namespace

RdpReview reviewFor(const ConnectionProfile& p) {
    RdpReview r;
    if (!p.redirectedDrives.empty())
        r.resources |= ResourceDrives;
    if (p.redirectClipboard)
        r.resources |= ResourceClipboard;
    if (p.redirectPrinters)
        r.resources |= ResourcePrinters;
    if (p.redirectComPorts)
        r.resources |= ResourcePorts;
    if (p.redirectSmartcards)
        r.resources |= ResourceSmartCards;
    if (p.redirectWebAuthn)
        r.resources |= ResourceWebAuthn;
    if (p.audioCapture)
        r.resources |= ResourceMicrophone;
    if (!p.cameraStoreDirect.empty())
        r.resources |= ResourceCameras;
    if (!p.usbDeviceStoreDirect.empty())
        r.resources |= ResourceUsb;
    r.disablesServerAuth = p.authenticationLevel == 0;
    r.requestsLegacySecurity = !p.negotiateSecurityLayer || p.allowLegacyRdpSecurity;
    r.drives = p.redirectedDrives;
    if (p.gatewayInUse()) {
        r.gateway = p.gatewayHost;
        std::transform(r.gateway.begin(), r.gateway.end(), r.gateway.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    return r;
}

void applyReviewDecision(ConnectionProfile& p, std::uint32_t allowed, bool allowNoServerAuth,
                         bool allowLegacySecurity) {
    if ((allowed & ResourceDrives) == 0)
        p.redirectedDrives.clear();
    if ((allowed & ResourceClipboard) == 0)
        p.redirectClipboard = false;
    if ((allowed & ResourcePrinters) == 0)
        p.redirectPrinters = false;
    if ((allowed & ResourcePorts) == 0)
        p.redirectComPorts = false;
    if ((allowed & ResourceSmartCards) == 0)
        p.redirectSmartcards = false;
    if ((allowed & ResourceWebAuthn) == 0)
        p.redirectWebAuthn = false;
    if ((allowed & ResourceMicrophone) == 0)
        p.audioCapture = false;
    if ((allowed & ResourceCameras) == 0)
        p.cameraStoreDirect.clear();
    if ((allowed & ResourceUsb) == 0)
        p.usbDeviceStoreDirect.clear();
    if (p.authenticationLevel == 0 && !allowNoServerAuth)
        p.authenticationLevel = 2;
    if (!allowLegacySecurity) {
        p.allowLegacyRdpSecurity = false;
        p.negotiateSecurityLayer = true;
    } else if (!p.negotiateSecurityLayer) {
        p.allowLegacyRdpSecurity = true;
    }
}

std::string documentFingerprint(const RdpFileDocument& document) {
    return sha256Hex(document.serialize(RdpFileEncoding::Utf8));
}

RdpTrustStore::RdpTrustStore(std::filesystem::path file)
    : file_(file.empty() ? configDirectory() / "trusted_rdp" : std::move(file)) {
    load();
}

bool RdpTrustStore::covers(const std::string& target, const RdpReview& review) const {
    const auto it = approvals_.find(target);
    if (it == approvals_.end())
        return false;
    const Approval& a = it->second;
    if ((review.resources & ~a.resources) != 0)
        return false;
    if (review.disablesServerAuth && !a.noServerAuth)
        return false;
    if (review.requestsLegacySecurity && !a.legacySecurity)
        return false;
    // O gateway recebe credenciais e a conexão inteira: só o aprovado. Sem
    // gateway, a conexão vai direto ao computador aprovado.
    if (!review.gateway.empty() && review.gateway != a.gateway)
        return false;
    // Aprovar uma pasta não aprova as outras. Aprovações gravadas até a
    // 0.4.1 não dizem quais eram: voltam a perguntar.
    return std::all_of(review.drives.begin(), review.drives.end(), [&a](const std::string& drive) {
        return std::find(a.drives.begin(), a.drives.end(), drive) != a.drives.end();
    });
}

// Antes de alterar, relê o arquivo: outra janela do Zenor (cada .rdp aberto
// é um processo) pode ter gravado nele depois da nossa última leitura.
void RdpTrustStore::remember(const std::string& target, const RdpReview& approved) {
    load();
    approvals_[target] = {approved.resources, approved.disablesServerAuth, approved.requestsLegacySecurity,
                          approved.drives, approved.gateway};
    save();
}

void RdpTrustStore::forget(const std::string& target) {
    load();
    if (approvals_.erase(target) > 0)
        save();
}

bool RdpTrustStore::isOwnDocument(const RdpFileDocument& document) const {
    if (document.empty())
        return false;
    return std::find(ownDocuments_.begin(), ownDocuments_.end(), documentFingerprint(document)) !=
           ownDocuments_.end();
}

void RdpTrustStore::rememberOwnDocument(const RdpFileDocument& document) {
    if (document.empty())
        return;
    load();
    const std::string fingerprint = documentFingerprint(document);
    std::erase(ownDocuments_, fingerprint);
    ownDocuments_.push_back(fingerprint);
    trimToLimit(ownDocuments_);
    save();
}

void RdpTrustStore::load() {
    approvals_.clear();
    ownDocuments_.clear();
    const auto bytes = readWholeFile(file_);
    if (!bytes)
        return;
    std::istringstream in(*bytes);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.front() == '#')
            continue;
        std::istringstream fields(line);
        std::string first;
        if (!(fields >> first))
            continue;
        if (first == kOwnDocumentTag) {
            std::string fingerprint;
            if (fields >> fingerprint && isFingerprint(fingerprint))
                ownDocuments_.push_back(std::move(fingerprint));
            continue;
        }
        Approval a;
        int noAuth = 0;
        int legacy = 0;
        if (fields >> a.resources >> noAuth >> legacy) {
            a.noServerAuth = noAuth != 0;
            a.legacySecurity = legacy != 0;
            // Detalhe ilegível fica de fora: o arquivo volta a perguntar.
            std::string field;
            while (fields >> field) {
                const std::string_view view = field;
                if (view.starts_with(kGatewayField))
                    a.gateway = unescapeField(view.substr(kGatewayField.size())).value_or(std::string());
                else if (view.starts_with(kDriveField))
                    if (auto drive = unescapeField(view.substr(kDriveField.size())))
                        a.drives.push_back(std::move(*drive));
            }
            approvals_[first] = a;
        }
    }
    trimToLimit(ownDocuments_);
}

bool RdpTrustStore::save() const {
    std::string out = "# zenor-remote-desktop: recursos aprovados por host:porta (arquivos .rdp)\n";
    for (const auto& [target, a] : approvals_) {
        out += target + ' ' + std::to_string(a.resources) + ' ' + (a.noServerAuth ? "1" : "0") + ' ' +
               (a.legacySecurity ? "1" : "0");
        if (!a.gateway.empty())
            out += ' ' + std::string(kGatewayField) + escapeField(a.gateway);
        for (const auto& drive : a.drives)
            out += ' ' + std::string(kDriveField) + escapeField(drive);
        out += '\n';
    }
    if (!ownDocuments_.empty())
        out += "# arquivos .rdp gravados por este usuário no Zenor (SHA-256 do conteúdo)\n";
    for (const auto& fingerprint : ownDocuments_) {
        out += kOwnDocumentTag;
        out += ' ';
        out += fingerprint;
        out += '\n';
    }
    return writeFileAtomically(file_, out);
}

} // namespace zenor::core
