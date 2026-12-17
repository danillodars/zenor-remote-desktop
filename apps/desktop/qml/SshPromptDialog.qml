import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// As perguntas de uma conexão SSH (PRD SSH, SSH-02, SSH-05, SSH-06,
// SSH-08): a identidade do servidor e a entrada (senha, frase da chave,
// perguntas do servidor). Segue 'link.prompt': abre quando há pergunta e
// fecha quando ela acaba, inclusive se a conexão cair na espera.
ZDialog {
    id: root
    objectName: "sshPromptDialog"
    property SshLink link: null
    readonly property var prompt: link !== null ? link.prompt : ({})
    // O que está na tela; não muda enquanto o diálogo fecha.
    property var shown: ({})
    readonly property bool hostKey: shown.kind === "hostKey"
    readonly property bool changed: hostKey && shown.changed === true
    property var values: []
    property bool answering: false

    onPromptChanged: sync()
    Component.onCompleted: sync()

    function sync() {
        if (prompt.kind === undefined) {
            answering = true
            close()
            answering = false
            return
        }
        shown = prompt
        values = (shown.fields || []).map(function() { return "" })
        sure.checked = false
        remember.checked = false
        open()
        Qt.callLater(focusFirst)
    }
    function focusFirst() {
        if (!visible)
            return
        if (hostKey)
            (changed ? cancelButton : trustButton).forceActiveFocus()
        else if (fields.count > 0)
            fields.itemAt(0).field.forceActiveFocus()
    }
    function answerHostKey(choice) {
        answering = true
        link.answerHostKey(choice)
        answering = false
    }
    function answerAuth() {
        if (hostKey || link === null)
            return
        answering = true
        var given = values
        values = []
        link.answerAuth(given, remember.checked)
        answering = false
    }

    closePolicy: Popup.CloseOnEscape
    width: Math.min(540, parent ? parent.width - 2 * Theme.space4 : 540)
    iconName: changed ? "alert" : hostKey ? "shield" : "lock"
    tone: changed ? "danger" : hostKey ? "warning" : "info"
    title: {
        if (changed)
            return qsTr("A identidade deste servidor mudou")
        if (hostKey)
            return shown.jump ? qsTr("Confiar neste servidor de salto?") : qsTr("Confiar neste servidor?")
        if (shown.kind === "user")
            return qsTr("Com que usuário entrar em %1?").arg(shown.server || "")
        if (shown.kind === "passphrase")
            return qsTr("Digite a frase de proteção da chave")
        if (shown.kind === "interactive")
            return qsTr("%1 pede uma confirmação").arg(shown.server || "")
        return qsTr("Digite a senha de %1").arg(shown.server || "")
    }
    subtitle: {
        if (changed)
            return qsTr("Pode ser uma troca legítima feita por quem administra o servidor, ou alguém se passando por ele. Nenhuma senha foi enviada.")
        if (hostKey)
            return qsTr("É a primeira vez que você conecta a %1. Compare a impressão digital com a informada por quem administra o servidor.").arg(shown.server || "")
        if (shown.kind === "passphrase")
            return shown.keyFile || ""
        var who = shown.user ? qsTr("Usuário: %1").arg(shown.user) : ""
        return shown.jump ? qsTr("Servidor de salto, antes do destino.") + (who !== "" ? " " + who : "") : who
    }

    onRejected: if (!answering && link !== null) link.cancelPrompt()

    ColumnLayout {
        width: parent ? parent.width : 460
        spacing: Theme.space3

        ZBanner {
            visible: root.shown.retry === true
            tone: "danger"
            text: root.shown.kind === "passphrase" ? qsTr("A frase não confere. Tente de novo.")
                                                   : qsTr("O servidor não aceitou. Confira e tente de novo.")
            Layout.fillWidth: true
        }

        // Identidade do servidor.
        ZCard {
            visible: root.hostKey
            padding: Theme.space3
            color: Theme.surfaceAlt
            Layout.fillWidth: true
            ZText { text: root.shown.server || ""; font.weight: Font.DemiBold; Layout.fillWidth: true }
            ZText {
                text: root.changed ? qsTr("Impressão digital apresentada agora") : qsTr("Impressão digital")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
            TextEdit {
                objectName: "hostKeyFingerprint"
                text: root.shown.fingerprint || ""
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                color: root.changed ? Theme.danger : Theme.text
                selectionColor: Theme.accent
                selectedTextColor: Theme.textOnAccent
                font.family: Theme.fontMono
                font.pointSize: Theme.fontBody
                Accessible.name: qsTr("Impressão digital")
                Layout.fillWidth: true
            }
            ZText {
                visible: root.changed
                text: qsTr("Guardada neste computador")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
            Repeater {
                model: root.shown.known || []
                ZText {
                    required property string modelData
                    text: modelData
                    font.family: Theme.fontMono
                    wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true
                }
            }
            ZText {
                text: qsTr("Tipo: %1").arg(root.shown.keyType || "")
                role: "caption"
                muted: true
                Layout.fillWidth: true
            }
        }
        ZCheckBox {
            id: sure
            objectName: "hostKeySure"
            visible: root.changed
            text: qsTr("Confirmei a nova impressão digital com quem administra o servidor")
            Layout.fillWidth: true
        }

        // Entrada. O texto do servidor aparece identificado como dele.
        ZCard {
            visible: root.shown.kind === "interactive"
                     && ((root.shown.title || "") !== "" || (root.shown.instruction || "") !== "")
            padding: Theme.space3
            color: Theme.surfaceAlt
            Layout.fillWidth: true
            ZText { text: qsTr("Mensagem do servidor"); role: "caption"; muted: true; Layout.fillWidth: true }
            ZText {
                text: [root.shown.title || "", root.shown.instruction || ""].filter(function(t) { return t !== "" }).join("\n")
                textFormat: Text.PlainText
                Layout.fillWidth: true
            }
        }
        Repeater {
            id: fields
            model: root.hostKey ? [] : (root.shown.fields || [])
            ZTextField {
                required property var modelData
                required property int index
                objectName: "sshPromptField" + index
                label: root.shown.kind === "interactive" ? qsTr("O servidor pergunta: %1").arg(modelData.label) : modelData.label
                echoMode: modelData.echo ? TextInput.Normal : TextInput.Password
                Layout.fillWidth: true
                onTextEdited: {
                    var v = root.values.slice()
                    v[index] = text
                    root.values = v
                }
                onAccepted: {
                    if (index + 1 < fields.count)
                        fields.itemAt(index + 1).field.forceActiveFocus()
                    else
                        root.answerAuth()
                }
            }
        }
        ZCheckBox {
            id: remember
            objectName: "sshPromptRemember"
            visible: !root.hostKey && root.shown.canRemember === true
            text: root.shown.kind === "passphrase" ? qsTr("Lembrar a frase no cofre de senhas do sistema")
                                                   : qsTr("Lembrar a senha no cofre de senhas do sistema")
            Layout.fillWidth: true
        }
    }

    footer: ZDialogFooter {
        ZButton {
            id: cancelButton
            objectName: "sshPromptCancel"
            text: root.changed ? qsTr("Não conectar") : qsTr("Cancelar")
            kind: root.changed ? "primary" : "secondary"
            onClicked: root.reject()
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }
        ZButton {
            objectName: "hostKeyOnce"
            visible: root.hostKey
            enabled: !root.changed || sure.checked
            text: qsTr("Só desta vez")
            onClicked: root.answerHostKey(SshLink.Once)
        }
        ZButton {
            id: trustButton
            objectName: "hostKeySave"
            visible: root.hostKey
            enabled: !root.changed || sure.checked
            text: root.changed ? qsTr("Trocar e conectar") : qsTr("Confiar e conectar")
            kind: root.changed ? "danger" : "primary"
            onClicked: root.answerHostKey(SshLink.Save)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }
        ZButton {
            objectName: "sshPromptAnswer"
            visible: !root.hostKey
            text: qsTr("Continuar")
            kind: "primary"
            onClicked: root.answerAuth()
        }
    }
}
