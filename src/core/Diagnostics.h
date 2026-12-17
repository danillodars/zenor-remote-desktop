#pragma once

#include <cstdint>
#include <string>

namespace zenor::core {

// Estado do ciclo de vida de uma sessão.
enum class SessionState : std::uint8_t {
    Idle,
    Connecting,
    Negotiating,
    Connected,
    Reconnecting,
    Disconnected,
};

// Categorias de falha e de fim de sessão, para a mensagem ao usuário. A
// tradução FreeRDP→categoria fica em src/rdp/ErrorMapping; aqui só o modelo
// neutro.
enum class FailureCategory : std::uint8_t {
    None,
    DnsResolution,   // nome não resolve
    HostUnreachable, // sem rota / host desligado
    PortClosed,      // conexão recusada
    Timeout,
    TlsHandshake,        // falha de TLS (versão, cifra, interceptação)
    CertificateRejected, // usuário recusou ou o nível de autenticação impediu
    NlaFailed,           // CredSSP/NLA falhou
    CredentialsRejected, // usuário/senha/domínio incorretos
    AccessDenied,        // autenticou, mas sem permissão de logon remoto
    AccountRestriction,  // conta bloqueada/expirada/horário
    GatewayError,
    ServerDisconnected, // servidor encerrou sem motivo específico
    NetworkLost,        // queda no meio da sessão
    // O logon terminou, mas o servidor encerrou a conexão antes do primeiro
    // quadro, sem informar motivo: a sessão nunca chegou a funcionar.
    DroppedAfterLogon,
    ProtocolError,
    Canceled,
    Internal,
    Unknown,
    // Motivos informados pelo servidor (Set Error Info PDU).
    AdminDisconnect,           // o administrador desconectou a sessão
    AdminLogoff,               // o administrador fez logoff da sessão
    IdleTimeout,               // tempo ocioso esgotado
    LogonTimeout,              // tempo de logon esgotado
    ReplacedByOtherConnection, // outra conexão assumiu a sessão
    ServerOutOfMemory,
    ServerDenied,             // o servidor recusou a conexão
    FreshCredentialsRequired, // o servidor exige digitar a senha
    UserDisconnect,           // o próprio usuário desconectou (menu Iniciar)
    UserLogoff,               // o próprio usuário fez logoff
    LicenseError,
    LegacySecurityRequired, // o servidor só aceita segurança RDP sem TLS
    HybridRequired,         // o servidor exige NLA e ela está desligada
};

const char* failureCategoryId(FailureCategory category); // id estável p/ logs e i18n

// Conselho curto de diagnóstico em pt-BR (a UI traduz pelo id).
std::string failureAdvice(FailureCategory category);

// Falhas em que repetir a MESMA senha é inútil ou arriscado (bloqueio de conta).
bool retryWithSameCredentialsIsSafe(FailureCategory category);

// Quedas no meio da sessão que disparam a reconexão automática.
bool isTransient(FailureCategory category);

// Durante a reconexão: falhas de rede que justificam mais uma tentativa
// (o computador pode estar reiniciando ou a rede voltando).
bool isRetryableDuringReconnect(FailureCategory category);

// Fim de sessão pedido pelo usuário, sem erro a mostrar.
bool isNormalEnd(FailureCategory category);

} // namespace zenor::core
