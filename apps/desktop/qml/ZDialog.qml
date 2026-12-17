import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Diálogo do Zenor: título que descreve a ação, ícone opcional com o tom
// (info, warning, danger), conteúdo e rodapé (ZDialogFooter).
Dialog {
    id: root
    property string iconName: ""
    property string tone: "info"
    property string subtitle: ""

    modal: true
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent ? parent.width - 2 * Theme.space4 : 480)
    padding: Theme.space5
    topPadding: Theme.space3
    bottomPadding: Theme.space4
    closePolicy: Popup.CloseOnEscape

    header: RowLayout {
        spacing: Theme.space3
        Item { implicitWidth: Theme.space5 - Theme.space3; implicitHeight: 1 }
        Rectangle {
            visible: root.iconName !== ""
            implicitWidth: 36
            implicitHeight: 36
            radius: 18
            color: Theme.toneSurface(root.tone)
            Layout.topMargin: Theme.space5
            Layout.alignment: Qt.AlignTop
            ZIcon {
                anchors.centerIn: parent
                name: root.iconName
                color: Theme.toneColor(root.tone)
            }
        }
        ColumnLayout {
            spacing: 2
            Layout.fillWidth: true
            Layout.topMargin: Theme.space5
            Layout.rightMargin: Theme.space5
            ZText {
                text: root.title
                role: "title"
                Layout.fillWidth: true
                Accessible.role: Accessible.Heading
            }
            ZText {
                visible: root.subtitle !== ""
                text: root.subtitle
                muted: true
                Layout.fillWidth: true
            }
        }
    }

    background: Rectangle {
        color: Theme.surface
        radius: Theme.radiusLarge
        border.color: Theme.border
    }

    Overlay.modal: Rectangle { color: Theme.scrim }
}
