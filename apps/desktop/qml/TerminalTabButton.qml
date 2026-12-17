import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Uma aba (PRD SSH, ABA-01, ABA-03, LST-11): nome, estado com ícone e
// texto, ponto de texto novo e as marcas de produção, gravação e
// algoritmos antigos.
ItemDelegate {
    id: root
    required property TerminalSession session
    property bool current: false
    signal closeRequested()
    signal menuRequested()

    readonly property string stateText: session.status === "connecting" ? qsTr("conectando")
                                      : session.status === "lost" ? qsTr("caiu")
                                      : session.status === "ended" ? qsTr("encerrou") : ""

    implicitHeight: Theme.controlHeight + 2
    leftPadding: Theme.space3
    rightPadding: Theme.space1
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.PageTab
    Accessible.name: [session.name, session.production ? qsTr("produção") : "",
                      stateText !== "" ? stateText : qsTr("ativa"),
                      session.attention ? qsTr("texto novo") : "", session.logging ? qsTr("gravando") : ""]
                     .filter(function(t) { return t !== "" }).join(", ")
    Accessible.selected: current
    ToolTip.text: session.name + "\n" + session.server + (stateText !== "" ? "\n" + session.statusText : "")
                  + (session.legacyAlgorithms ? "\n" + qsTr("Aceita algoritmos antigos, menos seguros") : "")
    ToolTip.visible: hovered
    ToolTip.delay: 1000
    ToolTip.timeout: 4000

    contentItem: RowLayout {
        spacing: Theme.space2
        Rectangle {
            visible: root.session.color !== ""
            implicitWidth: 8
            implicitHeight: 8
            radius: 4
            color: root.session.color !== "" ? root.session.color : "transparent"
        }
        ZIcon {
            name: root.session.status === "connecting" ? "refresh" : root.session.status === "lost" ? "alert"
                : root.session.status === "ended" ? "power" : root.session.filesOnly ? "folder" : "terminal"
            size: Theme.iconSmall
            color: root.session.status === "lost" ? Theme.danger
                 : root.session.status === "active" ? (root.current ? Theme.accent : Theme.textMuted) : Theme.textMuted
        }
        Label {
            visible: root.session.production
            text: qsTr("Produção")
            color: Theme.danger
            font.pointSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
        Label {
            text: root.session.name
            textFormat: Text.PlainText
            color: Theme.text
            font.pointSize: Theme.fontBody
            font.weight: root.current ? Font.DemiBold : Font.Normal
            elide: Text.ElideRight
            Layout.fillWidth: true
            Layout.maximumWidth: 220
        }
        Label {
            visible: root.stateText !== ""
            text: root.stateText
            color: root.session.status === "lost" ? Theme.danger : Theme.textMuted
            font.pointSize: Theme.fontCaption
        }
        ZIcon { visible: root.session.logging; name: "record"; size: Theme.iconSmall; color: Theme.danger }
        ZIcon { visible: root.session.legacyAlgorithms; name: "shield"; size: Theme.iconSmall; color: Theme.warning }
        Rectangle {
            visible: root.session.attention && !root.current
            implicitWidth: 8
            implicitHeight: 8
            radius: 4
            color: Theme.accent
        }
        ZIconButton {
            iconName: "close"
            iconSize: Theme.iconSmall
            implicitWidth: 26
            implicitHeight: 26
            focusPolicy: Qt.NoFocus
            label: qsTr("Fechar %1").arg(root.session.name)
            onClicked: root.closeRequested()
        }
    }
    background: Rectangle {
        radius: Theme.radius
        color: root.current ? Theme.selection : root.hovered ? Theme.surfaceHover : Theme.surfaceAlt
        border.width: root.visualFocus ? 2 : root.current ? 1 : 0
        border.color: root.session.production ? Theme.danger : Theme.focus
    }
    Keys.onMenuPressed: root.menuRequested()
    Keys.onDeletePressed: root.closeRequested()
}
