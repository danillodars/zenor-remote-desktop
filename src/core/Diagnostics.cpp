#include "core/Diagnostics.h"

namespace zenor::core {

const char* failureCategoryId(FailureCategory category) {
    switch (category) {
    case FailureCategory::None:
        return "none";
    case FailureCategory::DnsResolution:
        return "dns";
    case FailureCategory::HostUnreachable:
        return "unreachable";
    case FailureCategory::PortClosed:
        return "port-closed";
    case FailureCategory::Timeout:
        return "timeout";
    case FailureCategory::TlsHandshake:
        return "tls";
    case FailureCategory::CertificateRejected:
        return "cert-rejected";
    case FailureCategory::NlaFailed:
        return "nla";
    case FailureCategory::CredentialsRejected:
        return "credentials";
    case FailureCategory::AccessDenied:
        return "access-denied";
    case FailureCategory::AccountRestriction:
        return "account-restriction";
    case FailureCategory::GatewayError:
        return "gateway";
    case FailureCategory::ServerDisconnected:
        return "server-disconnected";
    case FailureCategory::NetworkLost:
        return "network-lost";
    case FailureCategory::DroppedAfterLogon:
        return "dropped-after-logon";
    case FailureCategory::ProtocolError:
        return "protocol";
    case FailureCategory::Canceled:
        return "canceled";
    case FailureCategory::Internal:
        return "internal";
    case FailureCategory::Unknown:
        return "unknown";
    case FailureCategory::AdminDisconnect:
        return "admin-disconnect";
    case FailureCategory::AdminLogoff:
        return "admin-logoff";
    case FailureCategory::IdleTimeout:
        return "idle-timeout";
    case FailureCategory::LogonTimeout:
        return "logon-timeout";
    case FailureCategory::ReplacedByOtherConnection:
        return "replaced";
    case FailureCategory::ServerOutOfMemory:
        return "server-out-of-memory";
    case FailureCategory::ServerDenied:
        return "server-denied";
    case FailureCategory::FreshCredentialsRequired:
        return "fresh-credentials";
    case FailureCategory::UserDisconnect:
        return "user-disconnect";
    case FailureCategory::UserLogoff:
        return "user-logoff";
    case FailureCategory::LicenseError:
        return "license";
    case FailureCategory::LegacySecurityRequired:
        return "legacy-security";
    case FailureCategory::HybridRequired:
        return "nla-required";
    }
    return "unknown";
}

std::string failureAdvice(FailureCategory category) {
    switch (category) {
    case FailureCategory::DnsResolution:
        return "Verifique o nome do computador e o DNS da rede.";
    case FailureCategory::HostUnreachable:
        return "O computador remoto não respondeu. Confirme se está ligado e acessível na rede.";
    case FailureCategory::PortClosed:
        return "A porta RDP recusou a conexão. Confirme a porta e se a Área de Trabalho Remota "
               "está habilitada no Windows.";
    case FailureCategory::Timeout:
        return "Tempo de conexão esgotado. Verifique firewall, VPN e qualidade da rede.";
    case FailureCategory::TlsHandshake:
        return "Falha na negociação TLS. Verifique a versão do Windows e políticas de segurança.";
    case FailureCategory::CertificateRejected:
        return "A identidade do computador remoto não foi aceita. Confirme o certificado com o "
               "administrador.";
    case FailureCategory::NlaFailed:
        return "Falha na Autenticação no Nível da Rede (NLA). Verifique usuário, domínio e se a "
               "conta pode usar NLA.";
    case FailureCategory::CredentialsRejected:
        return "Usuário ou senha incorretos.";
    case FailureCategory::AccessDenied:
        return "A conta autenticou, mas não tem permissão de acesso remoto neste computador.";
    case FailureCategory::AccountRestriction:
        return "Restrição de conta (bloqueada, expirada ou fora do horário permitido).";
    case FailureCategory::GatewayError:
        return "Falha no Gateway da Área de Trabalho Remota. Verifique o endereço do gateway e as "
               "credenciais.";
    case FailureCategory::ServerDisconnected:
        return "O computador remoto encerrou a conexão.";
    case FailureCategory::NetworkLost:
        return "A conexão de rede foi perdida.";
    case FailureCategory::DroppedAfterLogon:
        return "O computador remoto encerrou a conexão logo depois do logon, antes de mostrar a área de "
               "trabalho.";
    case FailureCategory::ProtocolError:
        return "Erro de protocolo RDP. Tente novamente; se persistir, reporte o problema.";
    case FailureCategory::Canceled:
        return "Conexão cancelada.";
    case FailureCategory::AdminDisconnect:
        return "A sessão remota foi desconectada pelo administrador.";
    case FailureCategory::AdminLogoff:
        return "O administrador encerrou (fez logoff de) sua sessão remota.";
    case FailureCategory::IdleTimeout:
        return "A sessão remota foi desconectada porque ficou ociosa além do tempo permitido.";
    case FailureCategory::LogonTimeout:
        return "A sessão remota foi desconectada porque o tempo de logon se esgotou.";
    case FailureCategory::ReplacedByOtherConnection:
        return "Outro usuário conectou-se ao computador remoto, ou você se conectou a partir de "
               "outro computador.";
    case FailureCategory::ServerOutOfMemory:
        return "O computador remoto ficou sem memória e encerrou a sessão.";
    case FailureCategory::ServerDenied:
        return "O computador remoto recusou a conexão.";
    case FailureCategory::FreshCredentialsRequired:
        return "O computador remoto exige que a senha seja digitada novamente.";
    case FailureCategory::UserDisconnect:
        return "Você se desconectou da sessão remota.";
    case FailureCategory::UserLogoff:
        return "Você fez logoff da sessão remota.";
    case FailureCategory::LicenseError:
        return "Problema de licenciamento da Área de Trabalho Remota no servidor. Contate o "
               "administrador.";
    case FailureCategory::LegacySecurityRequired:
        return "O computador remoto só aceita a segurança RDP antiga, sem TLS. Habilite-a em "
               "Avançado apenas se confiar na rede.";
    case FailureCategory::HybridRequired:
        return "O computador remoto exige Autenticação no Nível da Rede (NLA). Habilite-a em "
               "Avançado.";
    case FailureCategory::Internal:
    case FailureCategory::Unknown:
    case FailureCategory::None:
        break;
    }
    return "";
}

bool retryWithSameCredentialsIsSafe(FailureCategory category) {
    switch (category) {
    case FailureCategory::CredentialsRejected:
    case FailureCategory::NlaFailed:
    case FailureCategory::AccountRestriction:
    case FailureCategory::AccessDenied:
    case FailureCategory::FreshCredentialsRequired:
        return false; // repetir pode bloquear a conta ou é inútil
    default:
        return true;
    }
}

bool isTransient(FailureCategory category) {
    switch (category) {
    case FailureCategory::Timeout:
    case FailureCategory::NetworkLost:
    case FailureCategory::HostUnreachable:
        return true;
    default:
        return false;
    }
}

bool isRetryableDuringReconnect(FailureCategory category) {
    switch (category) {
    case FailureCategory::Timeout:
    case FailureCategory::NetworkLost:
    case FailureCategory::HostUnreachable:
    case FailureCategory::PortClosed:
    case FailureCategory::DnsResolution:
    case FailureCategory::TlsHandshake:
    case FailureCategory::Unknown:
    case FailureCategory::DroppedAfterLogon: // o view-model limita a duas seguidas (ROB-05)
        return true;
    default:
        return false;
    }
}

bool isNormalEnd(FailureCategory category) {
    switch (category) {
    case FailureCategory::None:
    case FailureCategory::Canceled:
    case FailureCategory::UserDisconnect:
    case FailureCategory::UserLogoff:
        return true;
    default:
        return false;
    }
}

} // namespace zenor::core
