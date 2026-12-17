import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Fila de envio e recebimento (PRD SSH, ARQ-04).
Rectangle {
    id: root
    objectName: "remoteTransfers"
    required property RemoteFiles files
    readonly property RemoteTransfers transfers: files.transfers

    color: Theme.surface
    border.color: Theme.border
    radius: Theme.radius
    implicitHeight: column.implicitHeight + 2 * Theme.space2
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Transferências")

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space2
        spacing: Theme.space1
        RowLayout {
            spacing: 0
            Layout.fillWidth: true
            ZText {
                text: root.transfers.activeCount > 0 ? qsTr("Transferindo: %1").arg(root.transfers.activeCount)
                    : root.transfers.failedCount > 0 ? qsTr("Falharam: %1").arg(root.transfers.failedCount)
                    : qsTr("Transferências concluídas")
                font.weight: Font.Medium
                elide: Text.ElideRight
                wrapMode: Text.NoWrap
                Layout.fillWidth: true
            }
            ZIconButton {
                visible: root.transfers.failedCount > 0
                iconName: "refresh"
                label: qsTr("Tentar de novo as que falharam")
                onClicked: root.files.retryFailed()
            }
            // Um botão só, que muda de função: com dois trocando de
            // visibilidade enquanto o painel aparece, o layout não se refaz e
            // um deles fica por cima do título.
            ZIconButton {
                readonly property bool busy: root.transfers.activeCount > 0
                iconName: busy ? "close" : "trash"
                label: busy ? qsTr("Cancelar todas") : qsTr("Limpar a lista")
                onClicked: busy ? root.files.cancelAll() : root.files.clearFinished()
            }
        }
        ListView {
            id: list
            model: root.transfers
            clip: true
            spacing: Theme.space1
            ScrollBar.vertical: ScrollBar {}
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 160)
            delegate: RowLayout {
                id: row
                required property double transferId
                required property string fileName
                required property bool upload
                required property real progress
                required property string transferState
                required property string detail
                width: ListView.view.width
                spacing: Theme.space2
                ZIcon {
                    name: row.transferState === "completed" ? "check" : row.transferState === "failed" ? "alert"
                        : row.upload ? "upload" : "download"
                    color: row.transferState === "completed" ? Theme.success
                         : row.transferState === "failed" ? Theme.danger : Theme.textMuted
                    size: Theme.iconSmall
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Label {
                        text: row.fileName
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.pointSize: Theme.fontCaption
                        elide: Text.ElideMiddle
                        Layout.fillWidth: true
                    }
                    ProgressBar {
                        visible: row.transferState === "active"
                        value: row.progress
                        Accessible.name: qsTr("Progresso de %1").arg(row.fileName)
                        Layout.fillWidth: true
                    }
                    Label {
                        text: row.transferState === "queued" ? qsTr("Na fila")
                            : row.transferState === "canceled" ? qsTr("Cancelada")
                            : row.transferState === "skipped" ? qsTr("Pulada") : row.detail
                        textFormat: Text.PlainText
                        color: row.transferState === "failed" ? Theme.danger : Theme.textMuted
                        font.pointSize: Theme.fontCaption
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
                ZIconButton {
                    visible: row.transferState === "active" || row.transferState === "queued"
                    iconName: "close"
                    iconSize: Theme.iconSmall
                    label: qsTr("Cancelar %1").arg(row.fileName)
                    onClicked: root.files.cancelTransfer(row.transferId)
                }
                ZIconButton {
                    visible: row.transferState === "failed" || row.transferState === "canceled" || row.transferState === "skipped"
                    iconName: "refresh"
                    iconSize: Theme.iconSmall
                    label: qsTr("Tentar %1 de novo").arg(row.fileName)
                    onClicked: root.files.retryTransfer(row.transferId)
                }
            }
        }
    }
}
