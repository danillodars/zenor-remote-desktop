import QtQuick
import QtQuick.Layouts
import Zenor

// Estado vazio: ícone, título e texto que dizem o que fazer (INI-03).
ColumnLayout {
    id: root
    property string iconName: "monitor"
    property string title: ""
    property string text: ""
    default property alias extra: slot.data

    spacing: Theme.space3

    Rectangle {
        implicitWidth: 64
        implicitHeight: 64
        radius: 32
        color: Theme.infoSurface
        Layout.alignment: Qt.AlignHCenter
        ZIcon {
            anchors.centerIn: parent
            name: root.iconName
            size: 32
            color: Theme.accent
        }
    }
    ZText {
        visible: root.title !== ""
        text: root.title
        role: "title"
        horizontalAlignment: Text.AlignHCenter
        Layout.fillWidth: true
        Accessible.role: Accessible.Heading
    }
    ZText {
        visible: root.text !== ""
        text: root.text
        muted: true
        horizontalAlignment: Text.AlignHCenter
        Layout.fillWidth: true
    }
    ColumnLayout {
        id: slot
        spacing: Theme.space3
        Layout.fillWidth: true
    }
}
