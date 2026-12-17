#pragma once

#include "ssh/SshProfile.h"

#include <QQmlPropertyMap>
#include <QVariantMap>

// Opções da conexão SSH em edição, expostas ao QML como propriedades
// (AppController.ssh.options.<chave>), como ConnectionOptions faz no RDP.
class SshOptions : public QQmlPropertyMap {
    Q_OBJECT

  public:
    explicit SshOptions(QObject* parent = nullptr);

    void load(const zenor::ssh::SshProfile& profile);
    [[nodiscard]] zenor::ssh::SshProfile profile() const;

    static QVariantMap toMap(const zenor::ssh::SshProfile& profile);
    static void applyMap(const QVariantMap& map, zenor::ssh::SshProfile& profile);

  signals:
    void edited(); // mudança feita pela pessoa; carregar não emite
};
