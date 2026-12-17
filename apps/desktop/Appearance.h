#pragma once

#include <QDBusVariant>
#include <QObject>

// Esquema de cores pedido pelo sistema (claro ou escuro), lido do portal
// XDG (org.freedesktop.portal.Settings, chave "color-scheme" de
// "org.freedesktop.appearance"), que o GNOME, o KDE e outros publicam. O Qt
// 6.4 não expõe isso (Qt.styleHints.colorScheme só existe a partir do 6.5).
// Sem portal (sessão sem D-Bus, testes), vale o tema claro.
class Appearance : public QObject {
    Q_OBJECT

  public:
    explicit Appearance(QObject* parent = nullptr);

    [[nodiscard]] bool systemPrefersDark() const { return systemDark_; }

  signals:
    void changed();

  private slots:
    void onSettingChanged(const QString& group, const QString& key, const QDBusVariant& value);

  private:
    void apply(const QVariant& value);
    bool systemDark_ = false;
};
