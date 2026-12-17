#pragma once

namespace zenor::rdp {

// Liga o log do FreeRDP (WLog) ao log de diagnóstico do Zenor (PRD de
// robustez, DIA-01).
//
// installFreeRdpLogBridge() troca, uma vez e antes de qualquer conexão, o
// destino do WLog por um callback. Com o log de diagnóstico desligado, o
// callback faz o que o FreeRDP faria (texto na saída de erro, no nível de
// WLOG_LEVEL ou WARN); ligado, as mensagens vão para o arquivo, em nível
// de depuração. Trocar o destino com sessões abertas não é seguro no
// WLog; trocar o nível é: por isso o destino é fixo e só o nível muda.
//
// O nível de rastreamento (TRACE) nunca é repassado: nele o FreeRDP
// despeja mensagens do NTLM (DIA-02). Com WLOG_APPENDER definido, nada é
// trocado: vale o destino escolhido para depurar o FreeRDP.
void installFreeRdpLogBridge();

// Depuração no arquivo (true) ou o nível normal (false).
void setFreeRdpDiagnosticLogging(bool enabled);

} // namespace zenor::rdp
