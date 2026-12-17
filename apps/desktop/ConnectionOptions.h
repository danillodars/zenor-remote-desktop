#pragma once

#include "core/ConnectionProfile.h"
#include "core/RdpFile.h"

#include <QQmlPropertyMap>
#include <QString>
#include <QVariantMap>

// Opções da conexão em edição, expostas ao QML como propriedades
// (AppController.options.<chave>). É a única fonte de verdade da janela de
// conexão: os campos editáveis ficam no mapa; o restante do perfil (chaves
// sem controle na interface) e o documento .rdp de origem ficam guardados
// para que salvar não perca nada (PRD RDP-04).
class ConnectionOptions : public QQmlPropertyMap {
    Q_OBJECT

  public:
    explicit ConnectionOptions(QObject* parent = nullptr);

    // Carrega um perfil. 'document' é o arquivo de onde ele veio (vazio =
    // novo). 'needsReview' = as opções vieram de um arquivo que este usuário
    // não gravou pelo Zenor: o aviso de confiança é exigido antes de
    // conectar (PRD SEG-06). Quem decide isso é o AppController, pelo
    // RdpTrustStore; nada dentro do arquivo dispensa o aviso.
    void load(const zenor::core::ConnectionProfile& profile, const zenor::core::RdpFileDocument& document,
              bool needsReview);

    // Perfil atual = perfil base + valores editados.
    [[nodiscard]] zenor::core::ConnectionProfile profile() const;
    [[nodiscard]] const zenor::core::RdpFileDocument& document() const { return document_; }

    [[nodiscard]] bool needsReview() const { return needsReview_; }
    // O usuário respondeu ao aviso: 'decided' é o perfil com o que ele aceitou.
    void markReviewed(const zenor::core::ConnectionProfile& decided);

    // Aplica a predefinição da velocidade da conexão às seis opções.
    Q_INVOKABLE void applyConnectionTypePreset(int connectionType);
    // A velocidade é esta e as seis opções estão como a predefinição dela
    // (escolhas simples de Desempenho, PRD do redesenho EDI-03).
    Q_INVOKABLE bool matchesConnectionTypePreset(int connectionType) const;

    static QVariantMap toMap(const zenor::core::ConnectionProfile& profile);
    static void applyMap(const QVariantMap& map, zenor::core::ConnectionProfile& profile);

  signals:
    void reviewStateChanged();
    // O usuário mudou uma opção (pela interface ou por uma predefinição).
    // Carregar uma conexão não emite: base do salvamento automático (EDI-06).
    void edited();

  private:
    zenor::core::ConnectionProfile base_;
    zenor::core::RdpFileDocument document_;
    bool needsReview_ = false;
};
