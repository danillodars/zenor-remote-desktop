#include "TerminalSettings.h"

#include "terminal/Terminal.h"

#include <QDir>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QVariantMap>

#include <algorithm>
#include <vector>

namespace {

const std::vector<ColorScheme>& allSchemes() {
    // Os dois do Zenor e cinco conhecidos; os valores são os publicados por
    // cada projeto.
    static const std::vector<ColorScheme> schemes = {
        {QStringLiteral("zenor-light"),
         {},
         0xff1b1f24,
         0xffffffff,
         0xff1565c0,
         0xffbcd7f7,
         {0xff1b1f24, 0xffc62828, 0xff2e7d32, 0xff8a6100, 0xff1565c0, 0xff8e24aa, 0xff00757f, 0xff5f6873,
          0xff565f6b, 0xffd32f2f, 0xff388e3c, 0xffa06a00, 0xff1e78d0, 0xffab47bc, 0xff00838f, 0xff16181c}},
        {QStringLiteral("zenor-dark"),
         {},
         0xffe8eaed,
         0xff16181c,
         0xff64b5f6,
         0xff2c4f78,
         {0xff2e333a, 0xfff28b82, 0xff81c784, 0xffffd54f, 0xff64b5f6, 0xffce93d8, 0xff4dd0e1, 0xffd5d9de,
          0xff7a8390, 0xffff9e95, 0xffa5d6a7, 0xffffe082, 0xff90caf9, 0xffe1bee7, 0xff80deea, 0xffffffff}},
        {QStringLiteral("solarized-light"),
         "Solarized Light",
         0xff657b83,
         0xfffdf6e3,
         0xff586e75,
         0xffeee8d5,
         {0xff073642, 0xffdc322f, 0xff859900, 0xffb58900, 0xff268bd2, 0xffd33682, 0xff2aa198, 0xffeee8d5,
          0xff002b36, 0xffcb4b16, 0xff586e75, 0xff657b83, 0xff839496, 0xff6c71c4, 0xff93a1a1, 0xfffdf6e3}},
        {QStringLiteral("solarized-dark"),
         "Solarized Dark",
         0xff839496,
         0xff002b36,
         0xff93a1a1,
         0xff073642,
         {0xff073642, 0xffdc322f, 0xff859900, 0xffb58900, 0xff268bd2, 0xffd33682, 0xff2aa198, 0xffeee8d5,
          0xff002b36, 0xffcb4b16, 0xff586e75, 0xff657b83, 0xff839496, 0xff6c71c4, 0xff93a1a1, 0xfffdf6e3}},
        {QStringLiteral("dracula"),
         "Dracula",
         0xfff8f8f2,
         0xff282a36,
         0xfff8f8f2,
         0xff44475a,
         {0xff21222c, 0xffff5555, 0xff50fa7b, 0xfff1fa8c, 0xffbd93f9, 0xffff79c6, 0xff8be9fd, 0xfff8f8f2,
          0xff6272a4, 0xffff6e6e, 0xff69ff94, 0xffffffa5, 0xffd6acff, 0xffff92df, 0xffa4ffff, 0xffffffff}},
        {QStringLiteral("gruvbox-dark"),
         "Gruvbox Dark",
         0xffebdbb2,
         0xff282828,
         0xffebdbb2,
         0xff504945,
         {0xff282828, 0xffcc241d, 0xff98971a, 0xffd79921, 0xff458588, 0xffb16286, 0xff689d6a, 0xffa89984,
          0xff928374, 0xfffb4934, 0xffb8bb26, 0xfffabd2f, 0xff83a598, 0xffd3869b, 0xff8ec07c, 0xffebdbb2}},
        {QStringLiteral("nord"),
         "Nord",
         0xffd8dee9,
         0xff2e3440,
         0xffd8dee9,
         0xff434c5e,
         {0xff3b4252, 0xffbf616a, 0xffa3be8c, 0xffebcb8b, 0xff81a1c1, 0xffb48ead, 0xff88c0d0, 0xffe5e9f0,
          0xff4c566a, 0xffbf616a, 0xffa3be8c, 0xffebcb8b, 0xff81a1c1, 0xffb48ead, 0xff8fbcbb, 0xffeceff4}},
    };
    return schemes;
}

} // namespace

QRgb ColorScheme::resolve(std::uint32_t color, bool asBackground) const {
    using namespace zenor::terminal;
    if ((color & kRgbFlag) != 0)
        return 0xff000000U | (color & 0xffffffU);
    if ((color & kPaletteFlag) == 0)
        return asBackground ? background : foreground;
    const auto index = color & 0xffU;
    if (index < 16)
        return ansi[index];
    if (index >= 232) {
        const int gray = 8 + static_cast<int>(index - 232) * 10;
        return qRgb(gray, gray, gray);
    }
    const auto level = [](std::uint32_t v) { return v == 0 ? 0 : static_cast<int>(55 + v * 40); };
    const std::uint32_t n = index - 16;
    return qRgb(level(n / 36), level(n / 6 % 6), level(n % 6));
}

TerminalSettings::TerminalSettings(QObject* parent) : QObject(parent) {}

void TerminalSettings::store(const QString& key, const QVariant& value) {
    const QString path = QStringLiteral("terminal/") + key;
    if (settings_.value(path) == value)
        return;
    settings_.setValue(path, value);
    emit changed();
}

QVariant TerminalSettings::load(const QString& key, const QVariant& fallback) const {
    return settings_.value(QStringLiteral("terminal/") + key, fallback);
}

QString TerminalSettings::fontFamily() const {
    const QString family = load(QStringLiteral("font"), {}).toString();
    return family.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family() : family;
}
void TerminalSettings::setFontFamily(const QString& family) {
    store(QStringLiteral("font"), family);
}
int TerminalSettings::fontSize() const {
    return std::clamp(load(QStringLiteral("fontSize"), 11).toInt(), kMinFontSize, kMaxFontSize);
}
void TerminalSettings::setFontSize(int size) {
    store(QStringLiteral("fontSize"), std::clamp(size, kMinFontSize, kMaxFontSize));
}
QString TerminalSettings::colorScheme() const {
    return load(QStringLiteral("colors"), QStringLiteral("auto")).toString();
}
void TerminalSettings::setColorScheme(const QString& id) {
    store(QStringLiteral("colors"), id);
}
int TerminalSettings::cursorShape() const {
    return std::clamp(load(QStringLiteral("cursor"), 0).toInt(), 0, 2);
}
void TerminalSettings::setCursorShape(int shape) {
    store(QStringLiteral("cursor"), std::clamp(shape, 0, 2));
}
bool TerminalSettings::cursorBlink() const {
    return load(QStringLiteral("cursorBlink"), true).toBool();
}
void TerminalSettings::setCursorBlink(bool blink) {
    store(QStringLiteral("cursorBlink"), blink);
}
int TerminalSettings::scrollback() const {
    return std::clamp(load(QStringLiteral("scrollback"), 10000).toInt(), 0,
                      zenor::terminal::Terminal::kMaxScrollback);
}
void TerminalSettings::setScrollback(int lines) {
    store(QStringLiteral("scrollback"), std::clamp(lines, 0, zenor::terminal::Terminal::kMaxScrollback));
}
bool TerminalSettings::copyOnSelect() const {
    return load(QStringLiteral("copyOnSelect"), false).toBool();
}
void TerminalSettings::setCopyOnSelect(bool on) {
    store(QStringLiteral("copyOnSelect"), on);
}
bool TerminalSettings::pasteOnRightClick() const {
    return load(QStringLiteral("pasteOnRightClick"), false).toBool();
}
void TerminalSettings::setPasteOnRightClick(bool on) {
    store(QStringLiteral("pasteOnRightClick"), on);
}
bool TerminalSettings::warnMultilinePaste() const {
    return load(QStringLiteral("warnMultilinePaste"), true).toBool();
}
void TerminalSettings::setWarnMultilinePaste(bool on) {
    store(QStringLiteral("warnMultilinePaste"), on);
}
bool TerminalSettings::allowClipboardWrite() const {
    return load(QStringLiteral("clipboardWrite"), false).toBool();
}
void TerminalSettings::setAllowClipboardWrite(bool on) {
    store(QStringLiteral("clipboardWrite"), on);
}
bool TerminalSettings::notifyFinished() const {
    return load(QStringLiteral("notifyFinished"), true).toBool();
}
void TerminalSettings::setNotifyFinished(bool on) {
    store(QStringLiteral("notifyFinished"), on);
}
int TerminalSettings::notifyAfterSeconds() const {
    return std::clamp(load(QStringLiteral("notifyAfter"), 30).toInt(), 1, 86400);
}
void TerminalSettings::setNotifyAfterSeconds(int seconds) {
    store(QStringLiteral("notifyAfter"), std::clamp(seconds, 1, 86400));
}
bool TerminalSettings::logAlways() const {
    return load(QStringLiteral("logAlways"), false).toBool();
}
void TerminalSettings::setLogAlways(bool on) {
    store(QStringLiteral("logAlways"), on);
}
QString TerminalSettings::logDirectory() const {
    const QString dir = load(QStringLiteral("logDirectory"), {}).toString();
    if (!dir.isEmpty())
        return dir;
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/Zenor");
}
void TerminalSettings::setLogDirectory(const QString& directory) {
    store(QStringLiteral("logDirectory"), directory);
}
bool TerminalSettings::restoreTabs() const {
    return load(QStringLiteral("restoreTabs"), false).toBool();
}
void TerminalSettings::setRestoreTabs(bool on) {
    store(QStringLiteral("restoreTabs"), on);
}

QStringList TerminalSettings::fontFamilies() const {
    QStringList out;
    const QString system = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    const auto families = QFontDatabase::families();
    for (const auto& f : families)
        if (QFontDatabase::isFixedPitch(f) && !QFontDatabase::isPrivateFamily(f))
            out << f;
    if (!out.contains(system))
        out.prepend(system);
    return out;
}

QVariantList TerminalSettings::schemes() const {
    QVariantList out{QVariantMap{{"id", QStringLiteral("auto")}, {"name", tr("Acompanhar o tema do Zenor")}}};
    for (const auto& s : allSchemes())
        out << QVariantMap{{"id", s.id},
                           {"name", !s.name.isEmpty() ? s.name
                                    : s.dark()        ? tr("Zenor escuro")
                                                      : tr("Zenor claro")}};
    return out;
}

const ColorScheme& TerminalSettings::scheme(const QString& id, bool darkTheme) {
    for (const auto& s : allSchemes())
        if (s.id == id)
            return s;
    return allSchemes()[darkTheme ? 1 : 0];
}

QVariantMap TerminalSettings::preview(const QString& id, bool darkTheme) const {
    const auto& s = scheme(id, darkTheme);
    QVariantList ansi;
    for (const QRgb c : s.ansi)
        ansi << QColor(c);
    return {{"foreground", QColor(s.foreground)}, {"background", QColor(s.background)}, {"ansi", ansi}};
}
