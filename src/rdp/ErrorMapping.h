#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <string>

namespace zenor::rdp {

// Traduz códigos de erro do FreeRDP (freerdp_get_last_error) para as
// categorias neutras de diagnóstico do núcleo.
core::FailureCategory mapFreeRdpError(std::uint32_t freerdpError);

// Motivo informado pelo servidor no Set Error Info PDU (freerdp_error_info),
// por exemplo "outra conexão assumiu a sessão". None = sem motivo.
core::FailureCategory mapErrorInfo(std::uint32_t errorInfo);

// Nome técnico do erro para logs (sem dados sensíveis).
std::string freeRdpErrorName(std::uint32_t freerdpError);
std::string errorInfoName(std::uint32_t errorInfo);

} // namespace zenor::rdp
