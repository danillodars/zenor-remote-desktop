#include "ztest.h"

#include "core/ConnectionProfile.h"
#include "core/Diagnostics.h"
#include "core/ReconnectPolicy.h"
#include "display/MonitorLayout.h"
#include "security/CertificatePolicy.h"

#include <filesystem>

using namespace zenor;

ZTEST(reconnect_backoff_exponencial) {
    core::ReconnectPolicy policy;                     // 1s base, x2, teto 30s
    ZCHECK_EQ(policy.delayFor(1, 0.5).count(), 1000); // jitter 0.5 = fator 1.0
    ZCHECK_EQ(policy.delayFor(2, 0.5).count(), 2000);
    ZCHECK_EQ(policy.delayFor(3, 0.5).count(), 4000);
    ZCHECK_EQ(policy.delayFor(10, 0.5).count(), 30000); // teto
    // Jitter ±20%.
    ZCHECK_EQ(policy.delayFor(1, 0.0).count(), 800);
    ZCHECK(policy.delayFor(1, 0.999).count() >= 1199);
    ZCHECK(policy.shouldRetry(4));
    ZCHECK(!policy.shouldRetry(5));
}

ZTEST(diagnostico_politicas_de_credencial) {
    using core::FailureCategory;
    ZCHECK(!core::retryWithSameCredentialsIsSafe(FailureCategory::CredentialsRejected));
    ZCHECK(!core::retryWithSameCredentialsIsSafe(FailureCategory::NlaFailed));
    ZCHECK(core::retryWithSameCredentialsIsSafe(FailureCategory::NetworkLost));
    ZCHECK(core::isTransient(FailureCategory::NetworkLost));
    ZCHECK(!core::isTransient(FailureCategory::CredentialsRejected));
    ZCHECK_EQ(std::string(core::failureCategoryId(FailureCategory::TlsHandshake)), "tls");
    ZCHECK(!core::failureAdvice(FailureCategory::DnsResolution).empty());
}

// Queda logo depois do logon (PRD de robustez, ROB-02, ROB-03): não é
// transitória (a primeira conexão não reconecta), mas uma reconexão em
// curso ainda tenta de novo (o view-model para depois de duas, ROB-05).
ZTEST(queda_logo_depois_do_logon) {
    using core::FailureCategory;
    const std::string id = core::failureCategoryId(FailureCategory::DroppedAfterLogon);
    ZCHECK_EQ(id, "dropped-after-logon");
    ZCHECK(!core::isTransient(FailureCategory::DroppedAfterLogon));
    ZCHECK(core::isRetryableDuringReconnect(FailureCategory::DroppedAfterLogon));
    ZCHECK(core::retryWithSameCredentialsIsSafe(FailureCategory::DroppedAfterLogon));
    ZCHECK(!core::isNormalEnd(FailureCategory::DroppedAfterLogon));
    ZCHECK(!core::failureAdvice(FailureCategory::DroppedAfterLogon).empty());
}

ZTEST(perfil_validacao) {
    core::ConnectionProfile p;
    ZCHECK(!p.validate().empty()); // host vazio
    p.host = "Servidor01";
    p.port = 3389;
    ZCHECK(p.validate().empty());
    p.redirectedDrives.push_back("/");
    ZCHECK(!p.validate().empty()); // raiz proibida (plano §4.4)
    ZCHECK_EQ(p.targetKey(), "servidor01:3389");
}

ZTEST(monitores_normalizacao) {
    using display::Monitor;
    std::vector<Monitor> all = {
        {{-1920, 0, 1920, 1080}, 1.0, false, 0},
        {{0, 0, 2560, 1440}, 1.0, true, 1},
    };
    const auto layout = display::MonitorLayout::normalize(all, {});
    ZCHECK_EQ(layout.monitors.size(), 2u);
    ZCHECK_EQ(layout.totalWidth, 4480u);
    ZCHECK_EQ(layout.totalHeight, 1440u);
    ZCHECK_EQ(layout.monitors[0].geometry.x, 0);
    ZCHECK_EQ(layout.monitors[1].geometry.x, 1920);
    ZCHECK_EQ(layout.primaryIndex, 1u);

    // Seleção por id.
    const auto one = display::MonitorLayout::normalize(all, {0});
    ZCHECK_EQ(one.monitors.size(), 1u);
    ZCHECK_EQ(one.totalWidth, 1920u);

    // Ids inválidos caem para todos.
    const auto fallback = display::MonitorLayout::normalize(all, {9});
    ZCHECK_EQ(fallback.monitors.size(), 2u);
}

ZTEST(monitores_contiguidade) {
    using display::Monitor;
    std::vector<Monitor> contiguous = {
        {{0, 0, 1920, 1080}, 1.0, true, 0},
        {{1920, 0, 1920, 1080}, 1.0, false, 1},
    };
    ZCHECK(display::MonitorLayout::isContiguous(contiguous));
    std::vector<Monitor> separated = {
        {{0, 0, 1920, 1080}, 1.0, true, 0},
        {{4000, 0, 1920, 1080}, 1.0, false, 1},
    };
    ZCHECK(!display::MonitorLayout::isContiguous(separated));
}

ZTEST(certificados_fluxo_completo) {
    namespace fs = std::filesystem;
    const auto store = fs::temp_directory_path() / "zenor-test-known-hosts";
    fs::remove(store);

    security::CertificatePolicy policy(store);
    security::CertificateInfo info;
    info.host = "Servidor.Corp";
    info.port = 3389;
    info.fingerprintSha256 = "AA:BB:cc:dd";

    ZCHECK(policy.evaluate(info) == security::CertificateVerdict::FirstContact);
    info.systemTrusted = true;
    ZCHECK(policy.evaluate(info) == security::CertificateVerdict::Trusted);
    info.systemTrusted = false;

    policy.apply(info, security::CertificateDecision::AcceptAndPin);
    ZCHECK(policy.evaluate(info) == security::CertificateVerdict::Trusted);

    // Persistência: nova instância relê o arquivo (host sem distinção de caixa).
    security::CertificatePolicy reloaded(store);
    info.host = "servidor.corp";
    ZCHECK(reloaded.evaluate(info) == security::CertificateVerdict::Trusted);

    // Troca de certificado = alerta forte, mesmo com cadeia válida.
    info.fingerprintSha256 = "ee";
    info.systemTrusted = true;
    ZCHECK(reloaded.evaluate(info) == security::CertificateVerdict::Mismatch);

    fs::remove(store);
}

ZTEST_MAIN()
