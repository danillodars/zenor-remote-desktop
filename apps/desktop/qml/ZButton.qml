import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Botão do Zenor (PRD do redesenho, VIS-02). kind: "primary" (a ação
// principal da tela), "secondary", "subtle" (sem contorno) ou "danger".
// As teclas de acesso (&) continuam funcionando; o "&" não aparece.
Button {
    id: root
    property string kind: "secondary"
    property string iconName: ""
    readonly property string plainText: text.replace(/&&/g, "\u0001").replace(/&/g, "").replace(/\u0001/g, "&")

    implicitHeight: Math.max(Theme.controlHeight, implicitContentHeight + topPadding + bottomPadding)
    implicitWidth: Math.max(Theme.controlHeight, implicitContentWidth + leftPadding + rightPadding)
    leftPadding: plainText === "" ? Theme.space2 : Theme.space4
    rightPadding: plainText === "" ? Theme.space2 : Theme.space4
    topPadding: Theme.space2
    bottomPadding: Theme.space2
    focusPolicy: Qt.StrongFocus
    Accessible.name: plainText
    hoverEnabled: true

    readonly property color foreground: !enabled ? Theme.textDisabled
                                      : kind === "primary" ? Theme.textOnAccent
                                      : kind === "danger" ? Theme.danger
                                      : kind === "subtle" ? Theme.accent : Theme.text

    contentItem: RowLayout {
        spacing: Theme.space2
        ZIcon {
            visible: root.iconName !== ""
            name: root.iconName
            color: root.foreground
            size: Theme.iconSmall + 2
            Layout.alignment: Qt.AlignVCenter
        }
        Label {
            visible: root.plainText !== ""
            text: root.plainText
            color: root.foreground
            font.pointSize: Theme.fontBody
            font.weight: root.kind === "primary" ? Font.DemiBold : Font.Medium
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
        }
    }

    background: Rectangle {
        radius: Theme.radius
        color: {
            if (root.kind === "primary") {
                if (!root.enabled)
                    return Theme.surfaceAlt
                return root.down ? Theme.accentPressed : root.hovered ? Theme.accentHover : Theme.accent
            }
            if (root.down)
                return Theme.surfacePressed
            if (root.hovered || root.checked)
                return Theme.surfaceHover
            return root.kind === "subtle" ? "transparent" : Theme.surface
        }
        border.width: root.kind === "subtle" || (root.kind === "primary" && root.enabled) ? 0 : 1
        border.color: root.kind === "danger" && root.enabled ? Theme.danger : Theme.borderStrong
        // Anel de foco do teclado (ACE-01).
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: Theme.radius + 3
            color: "transparent"
            border.width: 2
            border.color: Theme.focus
            visible: root.visualFocus
        }
    }
}
