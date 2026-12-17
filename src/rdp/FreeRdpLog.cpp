#include "rdp/FreeRdpLog.h"

#include "core/DiagnosticLog.h"

#include <winpr/wlog.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace zenor::rdp {

namespace {

std::once_flag gInstallOnce;
std::atomic<bool> gInstalled{false};
std::atomic<bool> gDiagnostic{false};
std::atomic<DWORD> gConsoleLevel{WLOG_WARN};

BOOL onMessage(const wLogMessage* msg) {
    if (msg == nullptr || msg->Level < WLOG_DEBUG) // rastreamento nunca (DIA-02)
        return TRUE;
    const char* prefix = msg->PrefixString != nullptr ? msg->PrefixString : "";
    const char* text = msg->TextString != nullptr ? msg->TextString : "";
    if (gDiagnostic.load()) {
        std::string line = prefix;
        line += text;
        core::DiagnosticLog::instance().writeFormatted(line);
    }
    if (msg->Level >= gConsoleLevel.load()) {
        // O que o FreeRDP escreveria sem o Zenor, com a data na frente.
        std::fprintf(stderr, "%s %s%s\n", core::logTimestamp().c_str(), prefix, text);
    }
    return TRUE;
}

BOOL ignoreOther(const wLogMessage* /*msg*/) {
    return TRUE; // dados binários, imagens e pacotes não vão para o log
}

wLogCallbacks gCallbacks{ignoreOther, ignoreOther, onMessage, ignoreOther};

} // namespace

void installFreeRdpLogBridge() {
    std::call_once(gInstallOnce, [] {
        // Quem escolheu o destino do WLog (WLOG_APPENDER=file, syslog...)
        // para depurar o FreeRDP fica com ele; o log de diagnóstico do
        // Zenor segue sem as linhas do FreeRDP.
        const char* chosen = std::getenv("WLOG_APPENDER");
        if (chosen != nullptr && *chosen != '\0')
            return;
        wLog* root = WLog_GetRoot();
        if (root == nullptr)
            return;
        // O nível inicial é o de WLOG_LEVEL (ou WARN): o que vai à saída de
        // erro quando o log de diagnóstico está desligado.
        const DWORD level = WLog_GetLogLevel(root);
        gConsoleLevel = level <= WLOG_OFF ? level : static_cast<DWORD>(WLOG_WARN);
        if (gConsoleLevel.load() < WLOG_DEBUG)
            gConsoleLevel = WLOG_DEBUG; // WLOG_LEVEL=TRACE vira DEBUG
        if (!WLog_SetLogAppenderType(root, WLOG_APPENDER_CALLBACK))
            return;
        wLogAppender* appender = WLog_GetLogAppender(root);
        if (appender == nullptr || !WLog_ConfigureAppender(appender, "callbacks", &gCallbacks))
            return;
        // A data vem do Zenor; o resto do prefixo é o do FreeRDP.
        if (wLogLayout* layout = WLog_GetLogLayout(root))
            (void)WLog_Layout_SetPrefixFormat(root, layout, "[%pid:%tid] [%lv][%mn] - [%fn]: ");
        (void)WLog_SetLogLevel(root, gConsoleLevel.load());
        gInstalled = true;
    });
}

void setFreeRdpDiagnosticLogging(bool enabled) {
    if (!gInstalled.load())
        return;
    gDiagnostic = enabled;
    (void)WLog_SetLogLevel(WLog_GetRoot(), enabled ? static_cast<DWORD>(WLOG_DEBUG) : gConsoleLevel.load());
}

} // namespace zenor::rdp
