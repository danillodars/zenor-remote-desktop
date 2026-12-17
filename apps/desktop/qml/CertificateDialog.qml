import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Aviso de identidade do computador remoto (PRD de paridade SEG-04,
// SEG-05; PRD do redesenho CRE-03). Duas situações com pesos diferentes:
// primeira conexão (pergunta normal: "Confiar e conectar") e certificado
// trocado (alerta vermelho; o botão destacado e o Enter ficam no "Não
// conectar"). "Lembrar" fixa o certificado; sem ela vale só esta vez.
ZDialog {
    id: root
    property var certificate: ({})
    readonly property bool changed: certificate.changed === true
    readonly property string hostName: certificate.host ? certificate.host
                                     : certificate.commonName ? certificate.commonName : ""
    signal decided(int decision)

    function show(info) {
        certificate = info
        dontAsk.checked = false
        open()
    }

    closePolicy: Popup.NoAutoClose
    width: Math.min(520, parent ? parent.width - 2 * Theme.space4 : 520)
    iconName: changed ? "alert" : "shield"
    tone: changed ? "danger" : "warning"
    title: changed ? qsTr("O certificado deste computador mudou")
         : certificate.forGateway ? qsTr("Confiar neste gateway?")
         : qsTr("Confiar neste computador?")
    subtitle: changed
              ? qsTr("Pode ser uma troca legítima feita pelo administrador ou alguém se passando pelo computador. Confirme com o suporte antes de continuar.")
              : certificate.forGateway
                ? qsTr("É a primeira vez que você conecta a este gateway, ou ele não tem um certificado confirmado por uma autoridade.")
                : qsTr("É a primeira vez que você conecta a este computador, ou ele não tem um certificado confirmado por uma autoridade. Isso é comum em redes de empresas.")

    onOpened: (changed ? noButton : yesButton).forceActiveFocus()

    ColumnLayout {
        width: parent ? parent.width : 440
        spacing: Theme.space3

        ZCard {
            padding: Theme.space3
            color: Theme.surfaceAlt
            Layout.fillWidth: true
            RowLayout {
                spacing: Theme.space2
                Layout.fillWidth: true
                ZIcon { name: "monitor"; color: Theme.textMuted }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    ZText { text: root.hostName; font.weight: Font.DemiBold; elide: Text.ElideMiddle; Layout.fillWidth: true }
                    ZText {
                        visible: (root.certificate.commonName || "") !== "" && root.certificate.commonName !== root.hostName
                        text: qsTr("Nome no certificado: %1").arg(root.certificate.commonName || "")
                        role: "caption"
                        muted: true
                        Layout.fillWidth: true
                    }
                }
            }
            ColumnLayout {
                spacing: Theme.space1
                Layout.fillWidth: true
                Repeater {
                    model: [
                        { on: root.changed, text: qsTr("O certificado é diferente do que você aceitou antes para este computador.") },
                        { on: root.certificate.untrustedIssuer === true, text: qsTr("O certificado não foi emitido por uma autoridade confiável.") },
                        { on: root.certificate.hostnameMismatch === true, text: qsTr("O nome no certificado é diferente do nome do computador.") }
                    ]
                    RowLayout {
                        required property var modelData
                        visible: modelData.on
                        spacing: Theme.space2
                        Layout.fillWidth: true
                        ZIcon {
                            name: "alert"
                            size: Theme.iconSmall
                            color: root.changed ? Theme.danger : Theme.warning
                            Layout.alignment: Qt.AlignTop
                        }
                        ZText { text: modelData.text; Layout.fillWidth: true }
                    }
                }
            }
            ZButton {
                text: qsTr("&Ver certificado")
                kind: "subtle"
                iconName: "file"
                onClicked: details.show(root.certificate)
            }
        }

        ZCheckBox {
            id: dontAsk
            text: root.changed ? qsTr("Confiar no novo certificado daqui em diante")
                               : qsTr("Lembrar e não perguntar de novo para este computador")
            Layout.fillWidth: true
        }
    }

    footer: ZDialogFooter {
        ZButton {
            id: noButton
            objectName: "certificateNo"
            text: qsTr("&Não conectar")
            kind: root.changed ? "primary" : "secondary"
            onClicked: {
                root.decided(SessionViewModel.Reject)
                root.close()
            }
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }
        ZButton {
            id: yesButton
            objectName: "certificateYes"
            text: root.changed ? qsTr("Conectar mesmo assim") : qsTr("&Confiar e conectar")
            kind: root.changed ? "danger" : "primary"
            onClicked: {
                root.decided(dontAsk.checked ? SessionViewModel.AcceptAndPin : SessionViewModel.AcceptOnce)
                root.close()
            }
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }
    }

    CertificateDetailsDialog { id: details }
}
