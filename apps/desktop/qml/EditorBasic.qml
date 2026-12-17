import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor > Básico: nome, computador, usuário, grupo, senha e reconexão
// (antes na aba Geral e em Experiência do MSTSC).
ColumnLayout {
    id: root
    readonly property var opts: AppController.options
    signal editCredentialsRequested()

    spacing: Theme.space4

    ZCard {
        title: qsTr("Conexão")
        Layout.fillWidth: true

        ZTextField {
            objectName: "opt_name"
            label: qsTr("Nome")
            placeholderText: qsTr("ex.: Servidor do escritório")
            helpText: qsTr("Como a conexão aparece na lista. Dar um nome guarda a conexão nas favoritas.")
            mstscName: qsTr("Favoritos do Zenor > Nome")
            text: root.opts.name
            onTextEdited: if (text !== root.opts.name) root.opts.name = text
            onEditingFinished: {
                // Uma conexão nova entra na lista ao receber um nome (EDI-06).
                if (root.opts.name.trim() !== "" && AppController.editingFavorite === ""
                        && root.opts.address.trim() !== "")
                    AppController.saveFavorite()
            }
            Layout.fillWidth: true
        }

        ColumnLayout {
            objectName: "opt_address"
            spacing: Theme.space1
            Layout.fillWidth: true
            ZText { text: qsTr("Computador"); font.weight: Font.Medium }
            ComputerField {
                id: editorComputer
                Layout.fillWidth: true
                ToolTip.text: qsTr("No Windows: Geral > Computador")
            }
            ZText {
                readonly property string problem: AppController.addressProblem(root.opts.address)
                text: problem !== "" ? problem : qsTr("Nome, nome:porta, endereço IP ou [IPv6]:porta.")
                color: problem !== "" ? Theme.danger : Theme.textMuted
                role: "caption"
                Layout.fillWidth: true
            }
        }

        ZTextField {
            objectName: "opt_username"
            label: qsTr("Usuário")
            placeholderText: qsTr("ex.: EMPRESA\\maria")
            helpText: qsTr("Formatos: usuário, DOMÍNIO\\usuário ou usuário@domínio. Para uma conta local do Windows, use .\\usuário.")
            errorText: AppController.usernameProblem(text)
            mstscName: qsTr("Geral > Nome de usuário")
            text: root.opts.username
            onTextEdited: if (text !== root.opts.username) root.opts.username = text
            Layout.fillWidth: true
        }

        ZTextField {
            objectName: "opt_group"
            label: qsTr("Grupo (opcional)")
            placeholderText: qsTr("ex.: Trabalho")
            helpText: qsTr("Organiza a lista de favoritas.")
            text: root.opts.group
            onTextEdited: if (text !== root.opts.group) root.opts.group = text
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Senha")
        Layout.fillWidth: true

        // Senha salva para este computador (SEG-02).
        RowLayout {
            visible: AppController.hasSavedCredentials
            spacing: Theme.space3
            Layout.fillWidth: true
            ZIcon { name: "key"; color: Theme.success }
            ZText {
                text: qsTr("Senha salva neste computador para %1.").arg(AppController.savedCredentialUser)
                Layout.fillWidth: true
            }
            ZButton {
                text: qsTr("&Editar")
                kind: "subtle"
                onClicked: root.editCredentialsRequested()
            }
            ZButton {
                text: qsTr("Apa&gar")
                kind: "danger"
                onClicked: AppController.forgetSavedCredentials()
            }
        }
        ZText {
            visible: !AppController.hasSavedCredentials && AppController.credentialVaultAvailable
            text: qsTr("A senha é pedida ao conectar. Marque \"Lembrar neste computador\" no pedido de senha para não digitá-la de novo.")
            muted: true
            Layout.fillWidth: true
        }
        // Indisponível: diz o motivo e como resolver (EDI-04).
        RowLayout {
            objectName: "vaultUnavailable"
            visible: !AppController.credentialVaultAvailable
            spacing: Theme.space2
            Layout.fillWidth: true
            ZIcon { name: "info"; color: Theme.textMuted; Layout.alignment: Qt.AlignTop }
            ZText {
                text: qsTr("Indisponível: lembrar a senha precisa de um cofre de senhas neste computador. A senha é pedida a cada conexão.")
                muted: true
                Layout.fillWidth: true
            }
            ZHelpTip {
                topic: qsTr("cofre de senhas")
                tip: qsTr("Instale o gnome-keyring (GNOME) ou o KWallet (KDE) e o pacote libsecret-tools, entre de novo na sessão do Linux e abra o Zenor.")
            }
        }
        ZCheckBox {
            objectName: "opt_promptForCredentials"
            text: qsTr("Sempre pedir a senha, mesmo se houver uma salva")
            mstscName: qsTr("Geral > Sempre solicitar credenciais")
            checked: root.opts.promptForCredentials
            onToggled: root.opts.promptForCredentials = checked
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Se a conexão cair")
        Layout.fillWidth: true
        ZSwitch {
            objectName: "opt_autoReconnect"
            text: qsTr("Reconectar automaticamente")
            description: qsTr("Tenta voltar à sessão quando a rede cai, sem fechar a janela.")
            mstscName: qsTr("Experiência > Reconectar se a conexão cair")
            checked: root.opts.autoReconnect
            onToggled: root.opts.autoReconnect = checked
            Layout.fillWidth: true
        }
    }
}
