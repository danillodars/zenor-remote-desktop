import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Aviso ao abrir um .rdp de origem desconhecida (PRD de paridade SEG-06):
// quem fez o arquivo não pode ser identificado. Lista os recursos deste
// computador que o arquivo pede, cada um com caixa para desmarcar, e
// destaca quando ele desliga a verificação de identidade ou pede a
// segurança antiga sem TLS.
ZDialog {
    id: root
    property var review: ({})
    property var allowed: ({})
    signal connectRequested(int allowedResources, bool allowNoServerAuth, bool allowLegacySecurity, bool remember)

    function load(info) {
        review = info
        var a = {}
        for (var i = 0; i < info.resources.length; ++i)
            a[info.resources[i].bit] = true
        allowed = a
        noAuth.checked = false
        legacy.checked = false
        dontAsk.checked = false
    }

    function mask() {
        var m = 0
        for (var key in allowed)
            if (allowed[key])
                m |= Number(key)
        return m
    }

    width: Math.min(540, parent ? parent.width - 2 * Theme.space4 : 540)
    height: Math.min(implicitHeight, parent ? parent.height - 2 * Theme.space4 : 680)
    iconName: "file"
    tone: "warning"
    title: qsTr("Conectar com este arquivo?")
    subtitle: qsTr("Não dá para saber quem criou este arquivo. Só continue se ele veio do suporte ou de alguém de confiança.")

    ScrollView {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Theme.space3

            ZCard {
                padding: Theme.space3
                color: Theme.surfaceAlt
                spacing: Theme.space1
                Layout.fillWidth: true
                Repeater {
                    model: [
                        { k: qsTr("Computador"), v: root.review.computer || "" },
                        { k: qsTr("Gateway"), v: root.review.gateway || "" },
                        { k: qsTr("Arquivo"), v: root.review.file || "" },
                        { k: qsTr("Assinatura"), v: root.review.signed ? qsTr("assinado (a assinatura não é verificada pelo Zenor)")
                                                                     : qsTr("sem assinatura") }
                    ]
                    RowLayout {
                        required property var modelData
                        visible: modelData.v !== ""
                        spacing: Theme.space2
                        Layout.fillWidth: true
                        ZText { text: modelData.k; muted: true; Layout.preferredWidth: 110 }
                        ZText { text: modelData.v; elide: Text.ElideMiddle; wrapMode: Text.NoWrap; Layout.fillWidth: true }
                    }
                }
            }

            ZText {
                visible: root.review.resources !== undefined && root.review.resources.length > 0
                text: qsTr("O arquivo quer que o computador remoto use estes recursos deste computador:")
                font.weight: Font.Medium
                Layout.fillWidth: true
            }
            Repeater {
                model: root.review.resources || []
                ZCheckBox {
                    required property var modelData
                    text: modelData.label
                    description: modelData.detail || ""
                    checked: root.allowed[modelData.bit] === true
                    onToggled: {
                        var a = root.allowed
                        a[modelData.bit] = checked
                        root.allowed = a
                    }
                    Layout.fillWidth: true
                }
            }

            Rectangle {
                visible: root.review.disablesServerAuth === true || root.review.requestsLegacySecurity === true
                Layout.fillWidth: true
                implicitHeight: dangerColumn.implicitHeight + 2 * Theme.space3
                color: Theme.dangerSurface
                border.color: Theme.danger
                radius: Theme.radius
                ColumnLayout {
                    id: dangerColumn
                    x: Theme.space3
                    y: Theme.space3
                    width: parent.width - 2 * Theme.space3
                    spacing: Theme.space2
                    RowLayout {
                        spacing: Theme.space2
                        Layout.fillWidth: true
                        ZIcon { name: "alert"; color: Theme.danger }
                        ZText {
                            text: qsTr("Este arquivo pede para reduzir a segurança da conexão:")
                            font.weight: Font.DemiBold
                            Layout.fillWidth: true
                        }
                    }
                    ZCheckBox {
                        id: noAuth
                        visible: root.review.disablesServerAuth === true
                        text: qsTr("Conectar mesmo sem confirmar a identidade do computador")
                        Layout.fillWidth: true
                    }
                    ZCheckBox {
                        id: legacy
                        visible: root.review.requestsLegacySecurity === true
                        text: qsTr("Permitir a segurança antiga, sem TLS")
                        Layout.fillWidth: true
                    }
                    ZText {
                        text: qsTr("Sem marcar, a identidade do computador é verificada normalmente.")
                        role: "caption"
                        Layout.fillWidth: true
                    }
                }
            }

            ZCheckBox {
                id: dontAsk
                text: qsTr("Não perguntar de novo para este computador")
                Layout.fillWidth: true
            }
        }
    }

    footer: ZDialogFooter {
        ZButton { text: qsTr("Cancelar"); onClicked: root.reject() }
        ZButton { objectName: "reviewConnect"; text: qsTr("Co&nectar"); kind: "primary"; onClicked: root.accept() }
    }
    onAccepted: connectRequested(mask(), noAuth.checked, legacy.checked, dontAsk.checked)
}
