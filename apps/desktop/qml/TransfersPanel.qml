import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Painel de arquivos enviados (PRD do redesenho, SES-05): fila com
// progresso, cancelar e repetir, e onde achar os arquivos no Windows.
Rectangle {
    id: root
    required property TransferManager manager
    signal closeRequested()

    color: Theme.surface
    border.color: Theme.border
    radius: Theme.radiusLarge
    implicitHeight: Math.min(layout.implicitHeight + 2 * Theme.space4, 340)
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Arquivos enviados")

    ColumnLayout {
        id: layout
        anchors.fill: parent
        anchors.margins: Theme.space4
        spacing: Theme.space2

        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            ZIcon { name: "upload"; color: Theme.accent }
            ZText {
                text: qsTr("Arquivos enviados")
                role: "emphasis"
                Layout.fillWidth: true
            }
            ZIconButton {
                iconName: "close"
                label: qsTr("Fechar o painel")
                onClicked: root.closeRequested()
            }
        }
        ZText {
            text: qsTr("No Windows, abra Este Computador: os arquivos estão na unidade Zenor (\\\\tsclient\\Zenor).")
            muted: true
            role: "caption"
            Layout.fillWidth: true
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(contentHeight, 180)
            clip: true
            model: root.manager
            spacing: Theme.space2
            ScrollBar.vertical: ScrollBar {}
            delegate: RowLayout {
                required property double transferId
                required property string fileName
                required property real progress
                required property string state
                required property string error
                width: ListView.view.width
                spacing: Theme.space2

                ZIcon {
                    name: state === "completed" ? "check" : state === "failed" ? "alert" : "file"
                    color: state === "completed" ? Theme.success : state === "failed" ? Theme.danger : Theme.textMuted
                    size: Theme.iconSmall
                }
                ColumnLayout {
                    spacing: 2
                    Layout.fillWidth: true
                    ZText {
                        text: fileName
                        elide: Text.ElideMiddle
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                    }
                    ProgressBar {
                        visible: state === "active" || state === "queued"
                        value: progress
                        Accessible.name: qsTr("Progresso de %1").arg(fileName)
                        Layout.fillWidth: true
                    }
                    ZText {
                        visible: state !== "active" && state !== "queued"
                        text: state === "completed" ? qsTr("Pronto no Windows")
                              : state === "canceled" ? qsTr("Cancelado")
                              : state === "failed" ? qsTr("Falhou: %1").arg(error)
                              : state
                        color: state === "failed" ? Theme.danger : Theme.textMuted
                        role: "caption"
                        elide: Text.ElideRight
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                    }
                }
                ZIconButton {
                    visible: state === "active" || state === "queued"
                    iconName: "close"
                    label: qsTr("Cancelar o envio de %1").arg(fileName)
                    onClicked: root.manager.cancel(transferId)
                }
                ZIconButton {
                    visible: state === "failed" || state === "canceled"
                    iconName: "refresh"
                    label: qsTr("Tentar de novo")
                    onClicked: root.manager.retry(transferId)
                }
            }
        }
        ZText {
            visible: list.count === 0
            text: qsTr("Arraste arquivos para a janela da sessão para enviá-los ao Windows.")
            muted: true
            Layout.fillWidth: true
        }

        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            ZButton {
                text: qsTr("Abrir a pasta")
                iconName: "folder"
                kind: "subtle"
                onClicked: Qt.openUrlExternally("file://" + root.manager.destinationDirectory)
            }
            ZButton {
                text: qsTr("Copiar caminho")
                iconName: "copy"
                kind: "subtle"
                onClicked: AppController.copyToClipboard("\\\\tsclient\\Zenor")
                ToolTip.text: qsTr("Copia \\\\tsclient\\Zenor para colar no Explorador de Arquivos do Windows")
                ToolTip.visible: hovered
            }
            Item { Layout.fillWidth: true }
            ZButton {
                visible: list.count > 0
                text: qsTr("Limpar")
                kind: "subtle"
                onClicked: root.manager.clearFinished()
            }
        }
    }
}
