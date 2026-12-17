import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// "Ver certificado": dados do certificado do computador remoto.
ZDialog {
    id: root
    title: qsTr("Certificado")
    iconName: "shield"
    width: Math.min(580, parent ? parent.width - 2 * Theme.space4 : 580)
    height: Math.min(560, parent ? parent.height - 2 * Theme.space4 : 560)
    footer: ZDialogFooter {
        ZButton { text: qsTr("Fechar"); kind: "primary"; onClicked: root.close() }
    }
    property var certificate: ({})

    function show(info) {
        certificate = info
        open()
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        GridLayout {
            width: scroll.availableWidth
            columns: 2
            columnSpacing: Theme.space3
            rowSpacing: Theme.space2

            Label { text: qsTr("Emitido para:"); font.weight: Font.DemiBold }
            Label { text: root.certificate.subject || root.certificate.commonName || ""; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            Label { text: qsTr("Emitido por:"); font.weight: Font.DemiBold }
            Label { text: root.certificate.issuer || ""; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            Label { text: qsTr("Válido a partir de:"); font.weight: Font.DemiBold }
            Label { text: root.certificate.validFrom || "—"; Layout.fillWidth: true }
            Label { text: qsTr("Válido até:"); font.weight: Font.DemiBold }
            Label { text: root.certificate.validTo || "—"; Layout.fillWidth: true }
            Label { text: qsTr("Nomes alternativos:"); font.weight: Font.DemiBold }
            Label {
                text: root.certificate.dnsNames && root.certificate.dnsNames.length > 0
                      ? root.certificate.dnsNames.join(", ") : "—"
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }
            Label { text: qsTr("Impressão digital (SHA-256):"); font.weight: Font.DemiBold }
            Label {
                text: root.certificate.fingerprint || ""
                font.family: Theme.fontMono
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }
            Label {
                visible: (root.certificate.previousFingerprint || "") !== ""
                text: qsTr("Impressão digital aceita antes:")
                font.weight: Font.DemiBold
            }
            Label {
                visible: (root.certificate.previousFingerprint || "") !== ""
                text: root.certificate.previousFingerprint || ""
                font.family: Theme.fontMono
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }
            Label { text: qsTr("Certificado (PEM):"); font.weight: Font.DemiBold; Layout.columnSpan: 2; visible: pem.text !== "" }
            TextArea {
                id: pem
                visible: text !== ""
                Layout.columnSpan: 2
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                font.family: Theme.fontMono
                font.pointSize: Theme.fontCaption
                text: root.certificate.pem || ""
            }
        }
    }
}
