import QtQuick
import QtQuick.Layouts
import Zenor

// Rodapé de diálogo: botões alinhados à direita (o principal por último).
// 'leading' recebe itens alinhados à esquerda.
Item {
    id: root
    default property alias buttons: row.data
    property alias leading: lead.data

    implicitHeight: Math.max(row.implicitHeight, lead.implicitHeight) + Theme.space4 + Theme.space5
    implicitWidth: row.implicitWidth + lead.implicitWidth + 2 * Theme.space5

    RowLayout {
        id: lead
        anchors.left: parent.left
        anchors.leftMargin: Theme.space5
        anchors.verticalCenter: row.verticalCenter
        spacing: Theme.space2
    }
    RowLayout {
        id: row
        anchors.right: parent.right
        anchors.rightMargin: Theme.space5
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.space5
        spacing: Theme.space2
    }
}
