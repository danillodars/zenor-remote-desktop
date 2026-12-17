#include "rdp/ErrorMapping.h"

#include <freerdp/error.h>
#include <freerdp/freerdp.h>

namespace zenor::rdp {

core::FailureCategory mapFreeRdpError(std::uint32_t e) {
    using core::FailureCategory;
    switch (e) {
    case FREERDP_ERROR_SUCCESS:
        return FailureCategory::None;

    case FREERDP_ERROR_DNS_ERROR:
    case FREERDP_ERROR_DNS_NAME_NOT_FOUND:
        return FailureCategory::DnsResolution;

    case FREERDP_ERROR_CONNECT_FAILED:
    case FREERDP_ERROR_CONNECT_TRANSPORT_FAILED:
        return FailureCategory::PortClosed;

    case FREERDP_ERROR_TLS_CONNECT_FAILED:
        return FailureCategory::TlsHandshake;

    case FREERDP_ERROR_AUTHENTICATION_FAILED:
        return FailureCategory::NlaFailed;

    case FREERDP_ERROR_SECURITY_NEGO_CONNECT_FAILED:
        // Sem acordo de protocolo: com a segurança RDP antiga desligada por
        // padrão, o caso típico é um servidor que só a aceita.
        return FailureCategory::LegacySecurityRequired;

#ifdef FREERDP_ERROR_CONNECT_HYBRID_REQUIRED_BY_SERVER // FreeRDP 3.31+
    case FREERDP_ERROR_CONNECT_HYBRID_REQUIRED_BY_SERVER:
        return FailureCategory::HybridRequired;
#endif

    case FREERDP_ERROR_CONNECT_LOGON_FAILURE:
    case FREERDP_ERROR_CONNECT_WRONG_PASSWORD:
    case FREERDP_ERROR_CONNECT_NO_OR_MISSING_CREDENTIALS:
        return FailureCategory::CredentialsRejected;

    case FREERDP_ERROR_CONNECT_ACCESS_DENIED:
    case FREERDP_ERROR_INSUFFICIENT_PRIVILEGES:
    case FREERDP_ERROR_CONNECT_LOGON_TYPE_NOT_GRANTED:
        return FailureCategory::AccessDenied;

    case FREERDP_ERROR_CONNECT_ACCOUNT_DISABLED:
    case FREERDP_ERROR_CONNECT_ACCOUNT_EXPIRED:
    case FREERDP_ERROR_CONNECT_ACCOUNT_LOCKED_OUT:
    case FREERDP_ERROR_CONNECT_ACCOUNT_RESTRICTION:
    case FREERDP_ERROR_CONNECT_PASSWORD_EXPIRED:
    case FREERDP_ERROR_CONNECT_PASSWORD_MUST_CHANGE:
    case FREERDP_ERROR_CONNECT_PASSWORD_CERTAINLY_EXPIRED:
    case FREERDP_ERROR_CONNECT_CLIENT_REVOKED:
        return FailureCategory::AccountRestriction;

    case FREERDP_ERROR_CONNECT_CANCELLED:
        return FailureCategory::Canceled;

    case FREERDP_ERROR_CONNECT_ACTIVATION_TIMEOUT:
        return FailureCategory::Timeout;

    case FREERDP_ERROR_MCS_CONNECT_INITIAL_ERROR:
        return FailureCategory::ProtocolError;

    default:
        break;
    }

    // Erros da classe ERRINFO embutidos no "last error".
    if ((e >> 16) == FREERDP_ERROR_ERRINFO_CLASS)
        if (const auto c = mapErrorInfo(e & 0xFFFF); c != FailureCategory::None)
            return c;

    return FailureCategory::Unknown;
}

core::FailureCategory mapErrorInfo(std::uint32_t info) {
    using core::FailureCategory;
    switch (info) {
    case ERRINFO_SUCCESS:
        return FailureCategory::None;
    case ERRINFO_RPC_INITIATED_DISCONNECT:
        return FailureCategory::AdminDisconnect;
    case ERRINFO_RPC_INITIATED_LOGOFF:
        return FailureCategory::AdminLogoff;
    case ERRINFO_IDLE_TIMEOUT:
        return FailureCategory::IdleTimeout;
    case ERRINFO_LOGON_TIMEOUT:
        return FailureCategory::LogonTimeout;
    case ERRINFO_DISCONNECTED_BY_OTHER_CONNECTION:
        return FailureCategory::ReplacedByOtherConnection;
    case ERRINFO_OUT_OF_MEMORY:
        return FailureCategory::ServerOutOfMemory;
    case ERRINFO_SERVER_DENIED_CONNECTION:
        return FailureCategory::ServerDenied;
    case ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES:
        return FailureCategory::AccessDenied;
    case ERRINFO_SERVER_FRESH_CREDENTIALS_REQUIRED:
        return FailureCategory::FreshCredentialsRequired;
    case ERRINFO_RPC_INITIATED_DISCONNECT_BY_USER:
        return FailureCategory::UserDisconnect;
    case ERRINFO_LOGOFF_BY_USER:
        return FailureCategory::UserLogoff;
    case ERRINFO_LICENSE_INTERNAL:
    case ERRINFO_LICENSE_NO_LICENSE_SERVER:
    case ERRINFO_LICENSE_NO_LICENSE:
        return FailureCategory::LicenseError;
    default:
        break;
    }
    if (info >= ERRINFO_LICENSE_INTERNAL && info <= 0x010F)
        return FailureCategory::LicenseError;
    return FailureCategory::ServerDisconnected;
}

std::string freeRdpErrorName(std::uint32_t e) {
    const char* name = freerdp_get_last_error_name(e);
    return name != nullptr ? name : "";
}

std::string errorInfoName(std::uint32_t info) {
    const char* name = freerdp_get_error_info_name(info);
    return name != nullptr ? name : "";
}

} // namespace zenor::rdp
