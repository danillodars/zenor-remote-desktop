import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Zenor

// Chaves e servidores conhecidos (PRD SSH, CHV-01 a CHV-06).
ZDialog {
    id: root
    objectName: "keysDialog"
    readonly property SshController ssh: AppController.ssh
    property string stage: "keys"       // keys | new | import | install | hosts
    property var keys: []
    property var hosts: []
    property var target: ({})           // chave a instalar
    property var sessions: []           // sessões abertas, dadas por quem abre
    property url importFile
    property bool working: false
    property string step: ""

    function start(openSessions) {
        sessions = openSessions
        stage = "keys"
        notice.text = ""
        reload()
        open()
    }
    function reload() {
        keys = ssh.keys()
        hosts = ssh.knownHosts()
    }
    function say(tone, text) {
        notice.tone = tone
        notice.text = text
    }
    onClosed: {
        phrase.text = ""
        phraseAgain.text = ""
        importPhrase.text = ""
        if (step === "installing" || step === "testing")
            ssh.cancelInstall()
        step = ""
    }

    Connections {
        target: root.ssh
        enabled: root.visible
        function onKeyReady(file, problem) {
            root.working = false
            if (problem !== "") {
                root.say("danger", problem)
                return
            }
            phrase.text = ""
            phraseAgain.text = ""
            importPhrase.text = ""
            root.reload()
            root.stage = "keys"
            root.say("success", qsTr("Chave guardada em %1").arg(file))
        }
        function onInstallProgress(stage, message) {
            root.step = stage
            root.say(stage === "done" ? "success" : stage === "failed" ? "danger" : "info", message)
        }
    }

    width: Math.min(680, parent ? parent.width - 2 * Theme.space4 : 680)
    height: Math.min(600, parent ? parent.height - 2 * Theme.space4 : 600)
    title: stage === "new" ? qsTr("Criar chave") : stage === "import" ? qsTr("Importar chave")
         : stage === "install" ? qsTr("Instalar %1 num servidor").arg(target.name || "")
         : stage === "hosts" ? qsTr("Servidores conhecidos") : qsTr("Chaves")
    iconName: stage === "hosts" ? "shield" : "key"
    subtitle: stage === "keys" ? qsTr("Uma chave entra no servidor sem senha. A parte privada nunca sai deste computador.") : ""

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space3
        ZBanner { id: notice; objectName: "keysNotice"; visible: text !== ""; Layout.fillWidth: true }

        // Lista de chaves.
        ListView {
            visible: root.stage === "keys"
            model: root.keys
            clip: true
            ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Chaves")
            Layout.fillWidth: true
            Layout.fillHeight: true
            delegate: ZListRow {
                id: key
                required property var modelData
                width: ListView.view.width
                iconName: "key"
                title: modelData.name + " · " + modelData.type + (modelData.comment !== "" ? " · " + modelData.comment : "")
                subtitle: modelData.fingerprint
                meta: modelData.passphrase ? qsTr("com frase") : qsTr("sem frase")
                trailing: [
                    ZButton {
                        text: qsTr("Copiar a pública")
                        kind: "subtle"
                        enabled: key.modelData.hasPublic
                        onClicked: {
                            AppController.copyToClipboard(root.ssh.publicKey(key.modelData.file))
                            root.say("success", qsTr("Chave pública copiada. Só ela pode ser entregue a outras pessoas."))
                        }
                    },
                    ZButton {
                        text: qsTr("Instalar...")
                        kind: "subtle"
                        enabled: key.modelData.hasPublic
                        onClicked: { root.target = key.modelData; notice.text = ""; root.stage = "install" }
                    }
                ]
            }
            ZText {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.space4
                visible: root.keys.length === 0
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Nenhuma chave em ~/.ssh. Crie uma ou importe a que você já usa.")
                muted: true
            }
        }

        // Criar.
        ColumnLayout {
            visible: root.stage === "new"
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.fillHeight: true
            ZTextField { id: newName; objectName: "newKeyName"; label: qsTr("Nome do arquivo"); text: "id_ed25519"; helpText: qsTr("Fica em ~/.ssh. Uma chave que já existe nunca é substituída."); Layout.fillWidth: true }
            ZComboBox {
                id: kind
                label: qsTr("Tipo")
                model: [qsTr("Ed25519 (recomendado)"), qsTr("RSA 4096 (servidores antigos)"), "ECDSA 256"]
                onActivated: function(index) {
                    var names = ["id_ed25519", "id_rsa", "id_ecdsa"]
                    if (names.indexOf(newName.text) >= 0)
                        newName.text = names[index]
                }
                Layout.fillWidth: true
            }
            ZTextField { id: comment; label: qsTr("Comentário (opcional)"); helpText: qsTr("Ajuda a reconhecer a chave no servidor."); Layout.fillWidth: true }
            ZTextField { id: phrase; objectName: "newKeyPhrase"; label: qsTr("Frase de proteção"); echoMode: TextInput.Password; helpText: qsTr("Quem copiar o arquivo não consegue usá-lo sem a frase."); Layout.fillWidth: true }
            ZTextField {
                id: phraseAgain
                label: qsTr("Repita a frase")
                echoMode: TextInput.Password
                errorText: text !== "" && text !== phrase.text ? qsTr("As frases são diferentes.") : ""
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
        }

        // Importar (CHV-02, CHV-04).
        ColumnLayout {
            visible: root.stage === "import"
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.fillHeight: true
            ZText { text: decodeURIComponent(root.importFile.toString().replace("file://", "")); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            ZTextField { id: importName; label: qsTr("Nome do arquivo em ~/.ssh"); Layout.fillWidth: true }
            ZTextField {
                id: importPhrase
                label: qsTr("Frase de proteção da chave")
                echoMode: TextInput.Password
                visible: root.stage === "import" && root.importFile.toString() !== "" && root.ssh.keyNeedsPassphrase(root.importFile)
                Layout.fillWidth: true
            }
            ZText {
                visible: root.importFile.toString().toLowerCase().endsWith(".ppk") && !root.ssh.puttygenAvailable
                text: qsTr("Para ler uma chave do PuTTY (.ppk), instale o pacote putty-tools.")
                color: Theme.warning
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
        }

        // Instalar no servidor (CHV-03).
        ColumnLayout {
            visible: root.stage === "install"
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.fillHeight: true
            ZText {
                text: root.sessions.length === 0
                      ? qsTr("Abra antes uma sessão no servidor, com a senha. O Zenor usa essa sessão para instalar a chave.")
                      : qsTr("O Zenor acrescenta a chave pública ao arquivo ~/.ssh/authorized_keys do servidor e confere se a entrada com ela funciona.")
                Layout.fillWidth: true
            }
            ZComboBox {
                id: sessionBox
                objectName: "installSession"
                visible: root.sessions.length > 0
                label: qsTr("Sessão")
                model: root.sessions.map(function(s) { return s.name + " (" + s.server + ")" })
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
        }

        // Servidores conhecidos (CHV-06).
        ListView {
            visible: root.stage === "hosts"
            model: root.hosts
            clip: true
            ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Servidores conhecidos")
            Layout.fillWidth: true
            Layout.fillHeight: true
            delegate: ZListRow {
                id: host
                required property var modelData
                width: ListView.view.width
                iconName: modelData.revoked ? "alert" : "server"
                iconColor: modelData.revoked ? Theme.danger : Theme.textMuted
                title: modelData.hashed ? qsTr("Nome oculto") : modelData.hosts
                subtitle: modelData.type + " · " + modelData.fingerprint
                meta: modelData.revoked ? qsTr("revogada") : ""
                trailing: ZIconButton {
                    iconName: "trash"
                    label: qsTr("Esquecer %1").arg(host.title)
                    onClicked: forget.ask(host.modelData)
                }
            }
            ZText {
                anchors.centerIn: parent
                visible: root.hosts.length === 0
                text: qsTr("Nenhum servidor conhecido ainda.")
                muted: true
            }
        }
    }

    footer: ZDialogFooter {
        leading: RowLayout {
            spacing: Theme.space2
            ZButton {
                visible: root.stage === "keys"
                objectName: "newKeyButton"
                text: qsTr("Criar...")
                iconName: "plus"
                onClicked: { notice.text = ""; root.stage = "new"; newName.field.forceActiveFocus() }
            }
            ZButton { visible: root.stage === "keys"; text: qsTr("Importar..."); onClicked: importDialog.open() }
            ZButton {
                visible: root.stage === "keys"
                objectName: "knownHostsButton"
                text: qsTr("Servidores conhecidos")
                kind: "subtle"
                onClicked: { notice.text = ""; root.stage = "hosts" }
            }
        }
        ZButton {
            text: root.stage === "keys" ? qsTr("Fechar") : qsTr("Voltar")
            onClicked: {
                if (root.stage === "keys") {
                    root.close()
                    return
                }
                if (root.step === "installing" || root.step === "testing")
                    root.ssh.cancelInstall()
                root.step = ""
                notice.text = ""
                root.stage = "keys"
            }
        }
        ZButton {
            objectName: "createKeyButton"
            visible: root.stage === "new"
            enabled: !root.working && newName.text.trim() !== "" && phrase.text === phraseAgain.text
            text: root.working ? qsTr("Criando...") : phrase.text === "" ? qsTr("Criar sem frase") : qsTr("Criar chave")
            kind: "primary"
            onClicked: { root.working = true; root.ssh.generateKey(newName.text, kind.currentIndex, phrase.text, comment.text) }
        }
        ZButton {
            visible: root.stage === "import"
            enabled: !root.working && importName.text.trim() !== ""
            text: qsTr("Importar chave")
            kind: "primary"
            onClicked: { root.working = true; root.ssh.importKey(root.importFile, importName.text, importPhrase.text) }
        }
        ZButton {
            objectName: "installKeyButton"
            visible: root.stage === "install" && root.sessions.length > 0
            enabled: root.step !== "installing" && root.step !== "testing"
            text: qsTr("Instalar chave")
            kind: "primary"
            onClicked: root.ssh.installKey(root.sessions[sessionBox.currentIndex], root.target.file)
        }
    }

    ZDialog {
        id: forget
        property var host: ({})
        function ask(entry) { host = entry; open() }
        title: qsTr("Esquecer este servidor?")
        subtitle: (host.hashed ? "" : (host.hosts || "") + "\n") + qsTr("Na próxima conexão, o Zenor vai perguntar de novo se a identidade dele é de confiança.")
        iconName: "shield"
        tone: "warning"
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: forget.close() }
            ZButton {
                text: qsTr("Esquecer")
                kind: "danger"
                onClicked: {
                    if (!root.ssh.removeKnownHost(forget.host.line))
                        root.say("danger", qsTr("Não foi possível alterar o arquivo ~/.ssh/known_hosts."))
                    root.reload()
                    forget.close()
                }
            }
        }
    }
    FileDialog {
        id: importDialog
        title: qsTr("Importar chave")
        onAccepted: {
            root.importFile = selectedFile
            importName.text = decodeURIComponent(selectedFile.toString()).split("/").pop().replace(/\.(ppk|pem)$/i, "")
            notice.text = ""
            root.stage = "import"
        }
    }
}
