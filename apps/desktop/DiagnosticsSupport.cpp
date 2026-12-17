#include "DiagnosticsSupport.h"

#include "DesktopEnvironment.h"
#include "core/DiagnosticLog.h"
#include "core/FreeRdpCompat.h"
#include "core/Paths.h"
#include "rdp/FreeRdpLog.h"
#include "rdp/FreeRdpSession.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QStringList>
#include <QSysInfo>

namespace desktop {

namespace {

QString fromStd(const std::string& s) {
    return QString::fromStdString(s);
}

} // namespace

QString zenorVersion() {
    return QStringLiteral(ZENOR_VERSION);
}

QString freeRdpVersion() {
    return fromStd(zenor::rdp::FreeRdpSession::libraryVersion().toString());
}

QString qtVersion() {
    return QString::fromLatin1(qVersion());
}

QString sessionType() {
    if (isWayland())
        return QStringLiteral("Wayland");
    if (isX11())
        return QStringLiteral("X11");
    return QGuiApplication::platformName();
}

bool freeRdpTested() {
    return zenor::core::freeRdpVersionTested(zenor::rdp::FreeRdpSession::libraryVersion());
}

QString freeRdpTestedRange() {
    return QObject::tr("%1 a %2")
        .arg(fromStd(zenor::core::testedFreeRdpMinimum().toString()),
             fromStd(zenor::core::testedFreeRdpMaximum().toString()));
}

QString compatFeatureName(zenor::core::CompatFeature feature) {
    switch (feature) {
    case zenor::core::CompatFeature::PersistentBitmapCache:
        return QObject::tr("Guardar imagens da tela (Cache de bitmaps persistente)");
    }
    return {};
}

QString compatReason(const zenor::core::CompatWorkaround& workaround) {
    if (workaround.id == "freerdp-persistent-key-list")
        return QObject::tr("A partir da 3.33.1 o FreeRDP envia a lista de chaves do cache persistente de "
                           "bitmaps com totais que o Windows recusa, e a conexão cai logo depois do logon.");
    return fromStd(workaround.reason);
}

QString activeWorkaroundsText(bool forSupport) {
    QStringList lines;
    for (const auto& w : zenor::core::activeWorkarounds(zenor::rdp::FreeRdpSession::libraryVersion()))
        lines << (forSupport ? QStringLiteral("%1: %2").arg(fromStd(w.id), fromStd(w.reason))
                             : QStringLiteral("%1: %2").arg(compatFeatureName(w.feature), compatReason(w)));
    return lines.join(QLatin1Char('\n'));
}

QString versionSummary() {
    QStringList lines;
    lines << QStringLiteral("Zenor Remote Desktop %1").arg(zenorVersion());
    lines << QStringLiteral("FreeRDP %1%2")
                 .arg(freeRdpVersion(), freeRdpTested() ? QString()
                                                        : QObject::tr(" (fora da faixa testada, %1)")
                                                              .arg(freeRdpTestedRange()));
    lines << QStringLiteral("Qt %1").arg(qtVersion());
    lines << QObject::tr("Sessão gráfica: %1").arg(sessionType());
    lines << QObject::tr("Sistema: %1").arg(QSysInfo::prettyProductName());
    return lines.join(QLatin1Char('\n'));
}

QString logDirectory() {
    return QString::fromStdString((zenor::core::cacheDirectory() / "logs").string());
}

bool setDiagnosticLogging(bool enabled) {
    auto& log = zenor::core::DiagnosticLog::instance();
    if (!enabled) {
        if (log.enabled())
            log.write("INFO", "zenor", "log de diagnóstico desligado");
        zenor::rdp::setFreeRdpDiagnosticLogging(false);
        log.disable();
        return true;
    }
    if (log.enabled())
        return true;
    zenor::rdp::installFreeRdpLogBridge();
    zenor::core::DiagnosticLog::Config config;
    config.directory = logDirectory().toStdString();
    if (!log.enable(config))
        return false;
    log.write("INFO", "zenor", "log de diagnóstico ligado");
    for (const QString& line : versionSummary().split(QLatin1Char('\n')))
        log.write("INFO", "zenor", line.toStdString());
    const QString workarounds = activeWorkaroundsText(true);
    if (!workarounds.isEmpty())
        for (const QString& line : workarounds.split(QLatin1Char('\n')))
            log.write("INFO", "contorno", line.toStdString());
    zenor::rdp::setFreeRdpDiagnosticLogging(true);
    return true;
}

bool diagnosticLogging() {
    return zenor::core::DiagnosticLog::instance().enabled();
}

QString diagnosticReport(int lines) {
    auto& log = zenor::core::DiagnosticLog::instance();
    QStringList out;
    out << QObject::tr("Relatório de diagnóstico do Zenor Remote Desktop");
    out << QObject::tr("Gerado em: %1").arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    out << QString();
    out << versionSummary();
    const QString workarounds = activeWorkaroundsText(true);
    out << QString();
    out << QObject::tr("Contornos ativos do FreeRDP:");
    out << (workarounds.isEmpty() ? QObject::tr("nenhum") : workarounds);
    out << QString();
    const QString lastError = fromStd(log.lastError());
    out << QObject::tr("Último erro: %1").arg(lastError.isEmpty() ? QObject::tr("nenhum") : lastError);
    out << QString();
    const auto tail = log.tail(static_cast<std::size_t>(lines > 0 ? lines : 0));
    if (tail.empty()) {
        out << (log.enabled() ? QObject::tr("O log de diagnóstico está ligado, mas ainda vazio.")
                              : QObject::tr("O log de diagnóstico está desligado (Ajuda > Gravar log de "
                                            "diagnóstico)."));
    } else {
        out << QObject::tr("Últimas %1 linhas do log:").arg(tail.size());
        for (const auto& line : tail)
            out << QString::fromUtf8(line.data(), static_cast<qsizetype>(line.size()));
    }
    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace desktop
