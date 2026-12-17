#include "DesktopEnvironment.h"

#include "core/Paths.h"
#include "input/KeyboardLayouts.h"
#include "platform/X11Integration.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QScreen>

#include <unistd.h>

namespace desktop {

bool isX11() {
    return QGuiApplication::platformName() == QLatin1String("xcb");
}

bool isWayland() {
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

void* x11Display() {
    if (auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        return x11->display();
    return nullptr;
}

std::optional<std::uint16_t> lockStates() {
    return zenor::platform::x11LockStates(x11Display());
}

std::uint16_t lockStatesFromNativeModifiers(quint32 nativeModifiers) {
    std::uint16_t states = 0;
    if ((nativeModifiers & 0x02) != 0)
        states |= 0x04; // Caps Lock
    if ((nativeModifiers & 0x10) != 0)
        states |= 0x02; // Num Lock (Mod2 no keymap padrão)
    return states;
}

namespace {

std::optional<QString> readText(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    return QString::fromUtf8(f.readAll());
}

std::optional<zenor::input::XkbLayout> gnomeLayout() {
    // gsettings só existe em ambientes GNOME/derivados; tempo curto.
    for (const char* key : {"mru-sources", "sources"}) {
        QProcess p;
        p.start(QStringLiteral("gsettings"),
                {QStringLiteral("get"), QStringLiteral("org.gnome.desktop.input-sources"),
                 QString::fromLatin1(key)});
        if (!p.waitForFinished(1500) || p.exitCode() != 0)
            return std::nullopt;
        if (auto l = zenor::input::parseGnomeInputSources(p.readAllStandardOutput().toStdString()))
            return l;
    }
    return std::nullopt;
}

} // namespace

std::uint32_t keyboardLayoutId() {
    using namespace zenor::input;
    std::optional<XkbLayout> layout;

    unsigned group = 0;
    if (const auto raw = zenor::platform::x11XkbRulesNames(x11Display(), group))
        layout = parseXkbRulesNames(*raw, group);
    const QString desktopName = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    if (!layout && desktopName.contains(QLatin1String("GNOME"), Qt::CaseInsensitive))
        layout = gnomeLayout();
    if (!layout) {
        const QString kxkb =
            QString::fromStdString((zenor::core::homeDirectory() / ".config" / "kxkbrc").string());
        if (const auto text = readText(kxkb))
            layout = parseKxkbrc(text->toStdString());
    }
    if (!layout) {
        if (const auto text = readText(QStringLiteral("/etc/default/keyboard")))
            layout = parseEtcDefaultKeyboard(text->toStdString());
    }
    if (layout) {
        if (const auto id = windowsLayoutFor(*layout); id != 0)
            return id;
    }
    QString locale = qEnvironmentVariable("LC_ALL");
    if (locale.isEmpty())
        locale = qEnvironmentVariable("LANG");
    return windowsLayoutForLocale(locale.toStdString());
}

std::vector<zenor::display::Monitor> localMonitors() {
    std::vector<zenor::display::Monitor> monitors;
    const auto screens = QGuiApplication::screens();
    const QScreen* primary = QGuiApplication::primaryScreen();
    for (int i = 0; i < screens.size(); ++i) {
        const QScreen* screen = screens[i];
        const QRect g = screen->geometry();
        const double ratio = screen->devicePixelRatio();
        zenor::display::Monitor m;
        m.geometry = {static_cast<std::int32_t>(g.x() * ratio), static_cast<std::int32_t>(g.y() * ratio),
                      static_cast<std::int32_t>(g.width() * ratio),
                      static_cast<std::int32_t>(g.height() * ratio)};
        m.scale = ratio;
        m.primary = screen == primary;
        m.id = static_cast<std::uint32_t>(i);
        monitors.push_back(m);
    }
    return monitors;
}

std::vector<std::pair<std::string, std::string>> serialPorts() {
    std::vector<std::pair<std::string, std::string>> ports;
    const QDir dev(QStringLiteral("/dev"));
    QStringList names = dev.entryList({QStringLiteral("ttyUSB*"), QStringLiteral("ttyACM*")}, QDir::System);
    // Portas legadas só se houver hardware de verdade por trás.
    for (const auto& s : dev.entryList({QStringLiteral("ttyS*")}, QDir::System))
        if (QFile::exists(QStringLiteral("/sys/class/tty/%1/device/driver").arg(s)) &&
            !QFile::symLinkTarget(QStringLiteral("/sys/class/tty/%1/device/driver").arg(s))
                 .endsWith(QLatin1String("serial8250")))
            names << s;
    names.sort();
    int com = 1;
    for (const auto& name : names) {
        const QString path = QStringLiteral("/dev/") + name;
        if (::access(path.toLocal8Bit().constData(), R_OK | W_OK) != 0)
            continue; // sem permissão (grupo dialout)
        ports.emplace_back("COM" + std::to_string(com++), path.toStdString());
    }
    return ports;
}

} // namespace desktop
