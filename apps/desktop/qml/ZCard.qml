import QtQuick
import QtQuick.Layouts
import Zenor

// Cartão: superfície com borda e cantos arredondados; o conteúdo vai numa
// coluna com espaçamento padrão.
Rectangle {
    id: root
    default property alias content: column.data
    property alias spacing: column.spacing
    property int padding: Theme.space4
    property string title: ""
    property string subtitle: ""

    color: Theme.surface
    radius: Theme.radiusLarge
    border.color: Theme.border
    implicitWidth: column.implicitWidth + 2 * padding
    implicitHeight: column.implicitHeight + 2 * padding

    ColumnLayout {
        id: column
        x: root.padding
        y: root.padding
        width: root.width - 2 * root.padding
        spacing: Theme.space3
        ZText {
            visible: root.title !== ""
            text: root.title
            role: "emphasis"
            Layout.fillWidth: true
            Accessible.role: Accessible.Heading
        }
        ZText {
            visible: root.subtitle !== ""
            text: root.subtitle
            muted: true
            Layout.fillWidth: true
            Layout.topMargin: -Theme.space2
        }
    }
}
