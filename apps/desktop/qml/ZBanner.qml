import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Faixa de aviso: tone "info", "warning", "danger" ou "success". Ícone e
// texto, nunca só cor (ACE-03). Ação opcional à direita.
Rectangle {
    id: root
    property string tone: "info"
    property string title: ""
    property string text: ""
    property string actionText: ""
    signal actionTriggered()

    radius: Theme.radius
    color: Theme.toneSurface(tone)
    border.color: Theme.toneColor(tone)
    border.width: 1
    implicitWidth: row.implicitWidth + 2 * Theme.space3
    implicitHeight: row.implicitHeight + 2 * Theme.space3
    Accessible.role: Accessible.AlertMessage
    Accessible.name: title !== "" ? title + ". " + text : text

    RowLayout {
        id: row
        x: Theme.space3
        y: Theme.space3
        width: root.width - 2 * Theme.space3
        spacing: Theme.space3
        ZIcon {
            name: root.tone === "success" ? "check" : root.tone === "info" ? "info" : "alert"
            color: Theme.toneColor(root.tone)
            Layout.alignment: Qt.AlignTop
        }
        ColumnLayout {
            spacing: 2
            Layout.fillWidth: true
            ZText {
                visible: root.title !== ""
                text: root.title
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            ZText {
                visible: root.text !== ""
                text: root.text
                Layout.fillWidth: true
            }
        }
        ZButton {
            visible: root.actionText !== ""
            text: root.actionText
            kind: "subtle"
            onClicked: root.actionTriggered()
            Layout.alignment: Qt.AlignTop
        }
    }
}
