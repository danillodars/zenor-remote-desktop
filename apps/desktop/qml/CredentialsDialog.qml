import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Pedido de senha (PRD de paridade SEG-01, SEG-02; PRD do redesenho
// CRE-01, CRE-02): "Entrar em <computador>", usuário (aceita DOMÍNIO\usuário,
// usuário@domínio e .\usuário), senha com "mostrar", aviso de Caps Lock e
// "Lembrar neste computador". A senha nunca é registrada.
ZDialog {
    id: root
    // computer | gateway | pin | edit
    property string mode: "computer"
    property string computer: ""
    property alias username: userField.text
    property alias password: passwordField.text
    property alias remember: rememberBox.checked
    property bool vaultAvailable: false
    property string errorText: ""
    // Caps Lock: o estado do sistema quando se sabe (X11); senão, deduzido
    // das letras digitadas (Wayland).
    property int capsLock: -1

    title: mode === "pin" ? qsTr("PIN do cartão inteligente")
         : mode === "edit" ? qsTr("Editar a senha salva")
         : mode === "gateway" ? qsTr("Entrar no gateway")
         : qsTr("Entrar em %1").arg(computer)
    subtitle: mode === "gateway" ? qsTr("O gateway da empresa pede usuário e senha antes de chegar ao computador.")
            : mode === "pin" ? qsTr("O cartão inteligente usado no logon pede o PIN.")
            : mode === "edit" ? qsTr("Usada ao conectar a %1.").arg(computer)
            : qsTr("Use o usuário e a senha do Windows desse computador.")
    iconName: mode === "pin" ? "key" : "lock"
    width: Math.min(440, parent ? parent.width - 2 * Theme.space4 : 440)

    onOpened: {
        showPassword.checked = false
        capsLock = AppController.capsLockState()
        if (mode !== "pin" && username === "")
            userField.field.forceActiveFocus()
        else
            passwordField.field.forceActiveFocus()
    }
    onClosed: rememberBox.checked = false

    function updateCapsLock(event) {
        var known = AppController.capsLockState()
        if (known >= 0) {
            capsLock = known
            return
        }
        if (event.key === Qt.Key_CapsLock) {
            capsLock = capsLock === 1 ? 0 : 1
            return
        }
        var t = event.text
        if (t.length !== 1 || t.toLowerCase() === t.toUpperCase())
            return
        var upper = t === t.toUpperCase()
        var shift = (event.modifiers & Qt.ShiftModifier) !== 0
        capsLock = upper !== shift ? 1 : 0
    }

    ColumnLayout {
        width: parent ? parent.width : 380
        spacing: Theme.space3

        ZBanner {
            objectName: "credentialsError"
            visible: root.errorText !== ""
            tone: "danger"
            text: root.errorText
            Layout.fillWidth: true
        }
        ZTextField {
            id: userField
            visible: root.mode !== "pin"
            label: qsTr("Usuário")
            placeholderText: qsTr("ex.: EMPRESA\\maria")
            helpText: qsTr("Conta da empresa: DOMÍNIO\\usuário ou usuário@domínio. Conta local do Windows: .\\usuário.")
            errorText: AppController.usernameProblem(text)
            onAccepted: passwordField.field.forceActiveFocus()
            Layout.fillWidth: true
        }
        ColumnLayout {
            spacing: Theme.space1
            Layout.fillWidth: true
            RowLayout {
                spacing: Theme.space1
                Layout.fillWidth: true
                ZTextField {
                    id: passwordField
                    label: root.mode === "pin" ? qsTr("PIN") : qsTr("Senha")
                    echoMode: showPassword.checked ? TextInput.Normal : TextInput.Password
                    onAccepted: root.accept()
                    Layout.fillWidth: true
                    onKeyPressed: function(event) { root.updateCapsLock(event) }
                }
                ZIconButton {
                    id: showPassword
                    objectName: "showPassword"
                    checkable: true
                    iconName: checked ? "eye-off" : "eye"
                    label: checked ? qsTr("Ocultar a senha") : qsTr("Mostrar a senha")
                    Layout.alignment: Qt.AlignBottom
                }
            }
            RowLayout {
                objectName: "capsLockWarning"
                visible: root.capsLock === 1
                spacing: Theme.space1
                ZIcon { name: "alert"; size: Theme.iconSmall; color: Theme.warning }
                ZText { text: qsTr("Caps Lock está ativado."); role: "caption" }
            }
        }
        ZCheckBox {
            id: rememberBox
            visible: root.mode === "computer"
            text: qsTr("Lembrar neste computador")
            description: root.vaultAvailable
                         ? qsTr("A senha fica no cofre de senhas do sistema e pode ser apagada em Preferências.")
                         : qsTr("Indisponível: não há cofre de senhas neste computador.")
            enabled: root.vaultAvailable
            Layout.fillWidth: true
        }
    }

    footer: ZDialogFooter {
        ZButton {
            text: qsTr("Cancelar")
            onClicked: root.reject()
        }
        ZButton {
            objectName: "credentialsOk"
            text: root.mode === "edit" ? qsTr("Salvar") : qsTr("Entrar")
            kind: "primary"
            onClicked: root.accept()
        }
    }
}
