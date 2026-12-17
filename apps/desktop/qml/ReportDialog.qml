import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Relatório de diagnóstico: o usuário vê o conteúdo antes de copiar (PRD de
// robustez, seção 13).
ZDialog {
    id: root
    objectName: "reportDialog"
    property string report: ""

    function showReport() {
        report = AppController.diagnosticReport()
        open()
    }

    title: qsTr("Relatório para o suporte")
    subtitle: qsTr("Versões, último erro e as últimas 200 linhas do log. Confira antes de enviar: não há senhas nele.")
    iconName: "file"
    width: Math.min(680, parent ? parent.width - 2 * Theme.space4 : 680)
    height: Math.min(560, parent ? parent.height - 2 * Theme.space4 : 560)

    ScrollView {
        anchors.fill: parent
        clip: true
        TextArea {
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.NoWrap
            color: Theme.text
            font.family: Theme.fontMono
            font.pointSize: Theme.fontCaption
            text: root.report
            Accessible.name: qsTr("Relatório")
            background: Rectangle {
                color: Theme.surfaceAlt
                radius: Theme.radius
                border.color: Theme.border
            }
        }
    }

    footer: ZDialogFooter {
        ZButton { text: qsTr("Fechar"); onClicked: root.close() }
        ZButton {
            objectName: "copyReportButton"
            text: reportCopied.running ? qsTr("Copiado") : qsTr("Copiar")
            iconName: reportCopied.running ? "check" : "copy"
            kind: "primary"
            onClicked: { AppController.copyToClipboard(root.report); reportCopied.restart() }
            Timer { id: reportCopied; interval: 2000 }
        }
    }
}
