import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Barra da sessão (PRD de paridade TEL-06; PRD do redesenho SES-03): fixar,
// nome do computador, qualidade da conexão, Ctrl+Alt+Del, arquivos, "Esta
// sessão", minimizar, tela inteira e desconectar. Ícones com nome e dica;
// recolhe sozinha quando não está fixada e reaparece ao encostar no topo
// ou com Ctrl+Alt+Home.
Rectangle {
    id: root
    width: layout.implicitWidth + 2 * Theme.space2
    height: 44
    radius: Theme.radiusLarge
    color: Theme.sessionBar
    border.color: Theme.sessionBarBorder
    y: shown ? -radius : -height - 2
    visible: available || y > -height - 2
    Behavior on y { NumberAnimation { duration: Theme.animationNormal } }
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Barra da sessão")

    property bool available: false
    property bool pinned: true
    property bool manuallyRevealed: false
    property bool revealed: false
    readonly property bool shown: available && (pinned || revealed || hover.hovered || menu.opened)
    property string title: ""
    property bool fullscreen: false
    property int quality: -1
    property string qualityText: ""
    property bool captureActive: false
    property bool captureSupported: true
    property bool smartSizing: false
    property int transferCount: 0

    signal minimizeRequested()
    signal restoreRequested()
    signal closeRequested()
    signal ctrlAltDelRequested()
    signal captureToggleRequested()
    signal smartSizingToggleRequested()
    signal resourcesRequested()
    signal transfersRequested()
    signal shortcutsRequested()

    function revealFor(ms) {
        if (!root.fullscreen)
            root.manuallyRevealed = true
        root.revealed = true
        hideTimer.interval = ms
        hideTimer.restart()
    }

    Timer {
        id: hideTimer
        onTriggered: {
            if (hover.hovered || menu.opened) {
                restart()
                return
            }
            root.revealed = false
            if (!root.fullscreen)
                root.manuallyRevealed = false
        }
    }
    HoverHandler { id: hover }

    RowLayout {
        id: layout
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 2
        height: 40
        spacing: 2

        ZIconButton {
            objectName: "toolbarPin"
            iconName: root.pinned ? "pin" : "pin-off"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: root.pinned ? qsTr("Recolher a barra sozinha") : qsTr("Manter a barra visível")
            onClicked: root.pinned = !root.pinned
        }
        ZText {
            text: root.title
            color: Theme.sessionText
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            wrapMode: Text.NoWrap
            Layout.maximumWidth: 280
            Layout.leftMargin: Theme.space2
            Layout.rightMargin: Theme.space2
        }
        // Qualidade da conexão: 4 barras, com o texto na dica e para o
        // leitor de tela.
        Item {
            implicitWidth: 28
            implicitHeight: 32
            Accessible.role: Accessible.StaticText
            Accessible.name: root.qualityText !== "" ? root.qualityText : qsTr("Qualidade da conexão ainda não medida")
            Row {
                anchors.centerIn: parent
                spacing: 2
                Repeater {
                    model: 4
                    Rectangle {
                        required property int index
                        width: 4
                        height: 4 + index * 4
                        anchors.bottom: parent.bottom
                        radius: 1
                        color: root.quality < 0 ? Theme.sessionTextMuted
                             : index < root.quality ? Theme.sessionText : Theme.sessionBarBorder
                    }
                }
            }
            HoverHandler { id: qualityHover }
            ToolTip.text: root.qualityText !== "" ? root.qualityText : qsTr("Qualidade da conexão: ainda não medida")
            ToolTip.visible: qualityHover.hovered
        }
        Rectangle { implicitWidth: 1; implicitHeight: 24; color: Theme.sessionBarBorder; Layout.leftMargin: Theme.space1; Layout.rightMargin: Theme.space1 }
        ZIconButton {
            objectName: "toolbarCtrlAltDel"
            iconName: "keyboard"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: qsTr("Enviar Ctrl+Alt+Del")
            onClicked: root.ctrlAltDelRequested()
        }
        ZIconButton {
            objectName: "toolbarTransfers"
            iconName: "upload"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: root.transferCount > 0 ? qsTr("Arquivos enviados (%1)").arg(root.transferCount)
                                          : qsTr("Arquivos enviados")
            onClicked: root.transfersRequested()
        }
        ZIconButton {
            objectName: "toolbarSession"
            iconName: "info"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: qsTr("Esta sessão: recursos e conexão")
            onClicked: root.resourcesRequested()
        }
        ZIconButton {
            id: moreButton
            iconName: "more"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: qsTr("Mais opções da sessão")
            onClicked: menu.popup(moreButton, 0, moreButton.height)
            Menu {
                id: menu
                MenuItem {
                    text: root.captureActive ? qsTr("Devolver Alt+Tab e a tecla Windows a este computador")
                                             : qsTr("Enviar Alt+Tab e a tecla Windows ao computador remoto")
                    enabled: root.captureSupported
                    onTriggered: root.captureToggleRequested()
                }
                MenuItem {
                    text: qsTr("Encolher a imagem para caber na tela")
                    checkable: true
                    checked: root.smartSizing
                    onTriggered: root.smartSizingToggleRequested()
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTr("Atalhos de teclado")
                    onTriggered: root.shortcutsRequested()
                }
                MenuItem {
                    text: qsTr("Desconectar")
                    onTriggered: root.closeRequested()
                }
            }
        }
        ZIcon {
            visible: !root.captureSupported
            name: "alert"
            color: Theme.sessionWarning
            HoverHandler { id: captureHover }
            ToolTip.text: qsTr("Neste ambiente (Wayland) o sistema mantém Alt+Tab e a tecla Windows; use Alt+Page Up, Alt+Home e os demais atalhos alternativos da Ajuda.")
            ToolTip.visible: captureHover.hovered
            Layout.leftMargin: Theme.space1
            Layout.rightMargin: Theme.space1
        }
        Rectangle { implicitWidth: 1; implicitHeight: 24; color: Theme.sessionBarBorder; Layout.leftMargin: Theme.space1; Layout.rightMargin: Theme.space1 }
        ZIconButton {
            objectName: "toolbarMinimize"
            iconName: "minimize"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: qsTr("Minimizar")
            onClicked: root.minimizeRequested()
        }
        ZIconButton {
            objectName: "toolbarFullscreen"
            iconName: root.fullscreen ? "fullscreen-exit" : "fullscreen"
            iconColor: Theme.sessionText
            sessionStyle: true
            label: root.fullscreen ? qsTr("Sair da tela inteira (Ctrl+Alt+Break)") : qsTr("Tela inteira (Ctrl+Alt+Break)")
            onClicked: root.restoreRequested()
        }
        ZIconButton {
            objectName: "toolbarDisconnect"
            iconName: "power"
            iconColor: Theme.sessionDanger
            sessionStyle: true
            label: qsTr("Desconectar")
            onClicked: root.closeRequested()
        }
    }
}
