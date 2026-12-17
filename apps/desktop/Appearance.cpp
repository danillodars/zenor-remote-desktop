#include "Appearance.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>

namespace {

constexpr const char* kService = "org.freedesktop.portal.Desktop";
constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kInterface = "org.freedesktop.portal.Settings";
constexpr const char* kGroup = "org.freedesktop.appearance";
constexpr const char* kKey = "color-scheme";

// O portal devolve o valor embrulhado em uma ou duas camadas de variante,
// conforme a versão: desembrulha até chegar ao número.
QVariant unwrap(QVariant value) {
    for (int i = 0; i < 3; ++i) {
        if (value.canConvert<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        else if (value.canConvert<QDBusArgument>()) {
            QDBusVariant inner;
            value.value<QDBusArgument>() >> inner;
            value = inner.variant();
        } else
            break;
    }
    return value;
}

} // namespace

Appearance::Appearance(QObject* parent) : QObject(parent) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    QDBusInterface portal(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                          QString::fromLatin1(kInterface), bus);
    if (portal.isValid()) {
        portal.setTimeout(1000);
        const QDBusMessage reply =
            portal.call(QStringLiteral("Read"), QString::fromLatin1(kGroup), QString::fromLatin1(kKey));
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
            apply(reply.arguments().constFirst());
    }
    bus.connect(QString::fromLatin1(kService), QString::fromLatin1(kPath), QString::fromLatin1(kInterface),
                QStringLiteral("SettingChanged"), this,
                SLOT(onSettingChanged(QString, QString, QDBusVariant)));
}

void Appearance::onSettingChanged(const QString& group, const QString& key, const QDBusVariant& value) {
    if (group == QLatin1String(kGroup) && key == QLatin1String(kKey))
        apply(QVariant::fromValue(value));
}

void Appearance::apply(const QVariant& value) {
    // 0 = sem preferência, 1 = escuro, 2 = claro.
    const bool dark = unwrap(value).toUInt() == 1;
    if (dark == systemDark_)
        return;
    systemDark_ = dark;
    emit changed();
}
