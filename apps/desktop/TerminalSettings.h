#pragma once

#include <QColor>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstdint>

// Esquema de cores do terminal (PRD SSH, TER-08).
struct ColorScheme {
    QString id;
    QString name;
    QRgb foreground = 0;
    QRgb background = 0;
    QRgb cursor = 0;
    QRgb selection = 0;
    std::array<QRgb, 16> ansi{};

    [[nodiscard]] bool dark() const { return qGray(background) < 128; }
    // Cor de uma célula: a padrão, uma da paleta de 256 ou 24 bits.
    [[nodiscard]] QRgb resolve(std::uint32_t color, bool background) const;
};

// Preferências do terminal, globais (PRD SSH, 7.2); a conexão pode trocar
// fonte, tamanho e cores. Gravadas no QSettings, nada é segredo.
class TerminalSettings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("exposto pelo SshController")

    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY changed)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY changed)
    Q_PROPERTY(QString colorScheme READ colorScheme WRITE setColorScheme NOTIFY changed) // "auto" = tema
    Q_PROPERTY(
        int cursorShape READ cursorShape WRITE setCursorShape NOTIFY changed) // 0 bloco, 1 sublinha, 2 barra
    Q_PROPERTY(bool cursorBlink READ cursorBlink WRITE setCursorBlink NOTIFY changed)
    Q_PROPERTY(int scrollback READ scrollback WRITE setScrollback NOTIFY changed)
    Q_PROPERTY(bool copyOnSelect READ copyOnSelect WRITE setCopyOnSelect NOTIFY changed)
    Q_PROPERTY(bool pasteOnRightClick READ pasteOnRightClick WRITE setPasteOnRightClick NOTIFY changed)
    Q_PROPERTY(bool warnMultilinePaste READ warnMultilinePaste WRITE setWarnMultilinePaste NOTIFY changed)
    Q_PROPERTY(bool allowClipboardWrite READ allowClipboardWrite WRITE setAllowClipboardWrite NOTIFY changed)
    Q_PROPERTY(bool notifyFinished READ notifyFinished WRITE setNotifyFinished NOTIFY changed)
    Q_PROPERTY(int notifyAfterSeconds READ notifyAfterSeconds WRITE setNotifyAfterSeconds NOTIFY changed)
    Q_PROPERTY(bool logAlways READ logAlways WRITE setLogAlways NOTIFY changed)
    Q_PROPERTY(QString logDirectory READ logDirectory WRITE setLogDirectory NOTIFY changed)
    Q_PROPERTY(bool restoreTabs READ restoreTabs WRITE setRestoreTabs NOTIFY changed)
    Q_PROPERTY(QStringList fontFamilies READ fontFamilies CONSTANT)
    Q_PROPERTY(QVariantList schemes READ schemes CONSTANT) // [{id, name}]

  public:
    explicit TerminalSettings(QObject* parent = nullptr);

    static constexpr int kMinFontSize = 6;
    static constexpr int kMaxFontSize = 40;

    [[nodiscard]] QString fontFamily() const;
    void setFontFamily(const QString& family);
    [[nodiscard]] int fontSize() const;
    void setFontSize(int size);
    [[nodiscard]] QString colorScheme() const;
    void setColorScheme(const QString& id);
    [[nodiscard]] int cursorShape() const;
    void setCursorShape(int shape);
    [[nodiscard]] bool cursorBlink() const;
    void setCursorBlink(bool blink);
    [[nodiscard]] int scrollback() const;
    void setScrollback(int lines);
    [[nodiscard]] bool copyOnSelect() const;
    void setCopyOnSelect(bool on);
    [[nodiscard]] bool pasteOnRightClick() const;
    void setPasteOnRightClick(bool on);
    [[nodiscard]] bool warnMultilinePaste() const;
    void setWarnMultilinePaste(bool on);
    [[nodiscard]] bool allowClipboardWrite() const;
    void setAllowClipboardWrite(bool on);
    [[nodiscard]] bool notifyFinished() const;
    void setNotifyFinished(bool on);
    [[nodiscard]] int notifyAfterSeconds() const;
    void setNotifyAfterSeconds(int seconds);
    [[nodiscard]] bool logAlways() const;
    void setLogAlways(bool on);
    [[nodiscard]] QString logDirectory() const;
    void setLogDirectory(const QString& directory);
    [[nodiscard]] bool restoreTabs() const;
    void setRestoreTabs(bool on);
    [[nodiscard]] QStringList fontFamilies() const;
    [[nodiscard]] QVariantList schemes() const;

    // Vazio ou "auto" = o claro ou o escuro do Zenor, conforme o tema.
    [[nodiscard]] static const ColorScheme& scheme(const QString& id, bool darkTheme);
    // {foreground, background, ansi[]} para a prévia das Preferências.
    Q_INVOKABLE QVariantMap preview(const QString& id, bool darkTheme) const;

  signals:
    void changed();

  private:
    void store(const QString& key, const QVariant& value);
    [[nodiscard]] QVariant load(const QString& key, const QVariant& fallback) const;

    QSettings settings_;
};
