#pragma once

#include "core/FreeRdpCompat.h"

#include <QString>

// Diagnóstico ao alcance do usuário (PRD de robustez, DIA-01, DIA-03,
// DIA-04): versões, pasta e liga/desliga do log, relatório para o suporte.
namespace desktop {

[[nodiscard]] QString zenorVersion();
// Versão do FreeRDP carregado agora (não a dos cabeçalhos da compilação).
[[nodiscard]] QString freeRdpVersion();
[[nodiscard]] QString qtVersion();
// "X11", "Wayland" ou o nome da plataforma do Qt.
[[nodiscard]] QString sessionType();
// A versão carregada está na faixa testada desta versão do Zenor (CMP-06)?
[[nodiscard]] bool freeRdpTested();
[[nodiscard]] QString freeRdpTestedRange(); // "3.32.0 a 3.33.1"
// Nome, na interface, de um recurso que um contorno pode desligar.
[[nodiscard]] QString compatFeatureName(zenor::core::CompatFeature feature);
// O motivo do contorno, traduzido (o do núcleo fica em pt-BR).
[[nodiscard]] QString compatReason(const zenor::core::CompatWorkaround& workaround);
// Contornos ativos para o FreeRDP carregado, um por linha (vazio = nenhum):
// para o usuário, "recurso: motivo"; para o suporte, "id: motivo".
[[nodiscard]] QString activeWorkaroundsText(bool forSupport = false);

// As versões, uma por linha, para "Copiar detalhes" e o relatório.
[[nodiscard]] QString versionSummary();

// ~/.cache/zenor-remote-desktop/logs (ou $XDG_CACHE_HOME/...).
[[nodiscard]] QString logDirectory();

// Liga ou desliga o log de diagnóstico (o do Zenor e o do FreeRDP).
// Ligar grava um cabeçalho com as versões. Falso se não deu para criar a
// pasta ou o arquivo.
bool setDiagnosticLogging(bool enabled);
[[nodiscard]] bool diagnosticLogging();

// Relatório para colar num chamado: versões, contornos, último erro e as
// últimas 'lines' linhas do log (sem senhas: o log já as remove).
[[nodiscard]] QString diagnosticReport(int lines = 200);

} // namespace desktop
