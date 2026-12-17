import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor SSH > Terminal: aparência, teclas, comando ao entrar e a sessão
// mantida no servidor.
ColumnLayout {
    id: root
    readonly property SshController ssh: AppController.ssh
    readonly property var opts: ssh.options
    readonly property TerminalSettings settings: ssh.settings
    spacing: Theme.space4

    ZCard {
        title: qsTr("Se a conexão cair")
        Layout.fillWidth: true
        SshCheck {
            key: "persistentSession"
            text: qsTr("Manter a sessão rodando no servidor")
            description: qsTr("Uma queda de rede não encerra o seu programa: ao reconectar, a aba volta ao mesmo ponto. Precisa do tmux no servidor.")
            Layout.fillWidth: true
        }
        SshCheck {
            key: "autoReconnect"
            text: qsTr("Reconectar sozinho")
            description: qsTr("Sem a opção acima, é uma sessão nova: o programa que rodava pode ter sido encerrado.")
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Aparência")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "ssh_colorScheme"
            label: qsTr("Cores")
            readonly property var ids: [""].concat(root.settings.schemes.map(function(s) { return s.id }))
            model: [qsTr("As das Preferências")].concat(root.settings.schemes.map(function(s) { return s.name }))
            currentIndex: Math.max(0, ids.indexOf(root.opts.colorScheme))
            onActivated: function(index) { root.opts.colorScheme = ids[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_fontFamily"
            label: qsTr("Fonte")
            readonly property var families: [""].concat(root.settings.fontFamilies)
            model: [qsTr("A das Preferências")].concat(root.settings.fontFamilies)
            currentIndex: Math.max(0, families.indexOf(root.opts.fontFamily))
            onActivated: function(index) { root.opts.fontFamily = families[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_fontSize"
            label: qsTr("Tamanho da fonte")
            readonly property var sizes: [0, 8, 9, 10, 11, 12, 13, 14, 16, 18, 20, 24]
            model: sizes.map(function(s) { return s === 0 ? qsTr("O das Preferências") : String(s) })
            currentIndex: Math.max(0, sizes.indexOf(root.opts.fontSize))
            onActivated: function(index) { root.opts.fontSize = sizes[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_scrollback"
            label: qsTr("Linhas guardadas para rolar")
            readonly property var sizes: [0, 1000, 10000, 50000, 100000]
            model: sizes.map(function(s) { return s === 0 ? qsTr("As das Preferências") : s.toLocaleString(Qt.locale(), "f", 0) })
            currentIndex: Math.max(0, sizes.indexOf(root.opts.scrollback))
            onActivated: function(index) { root.opts.scrollback = sizes[index] }
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Ao entrar")
        Layout.fillWidth: true
        SshText {
            key: "command"
            label: qsTr("Comando a executar (opcional)")
            placeholderText: "htop"
            field.font.family: Theme.fontMono
            Layout.fillWidth: true
        }
        SshCheck {
            key: "keepOpenAfterCommand"
            text: qsTr("Manter a aba aberta quando o comando terminar")
            enabled: root.opts.command !== ""
            mobaName: "Do not exit after command ends"
            Layout.fillWidth: true
        }
        SshCheck {
            key: "logOutput"
            text: qsTr("Gravar a saída em arquivo")
            description: qsTr("Guarda tudo o que o terminal mostrar, em %1. A aba indica enquanto grava.").arg(root.settings.logDirectory)
            mobaName: "Log terminal output to"
            Layout.fillWidth: true
        }
        SshCheck {
            key: "monitor"
            text: qsTr("Mostrar o uso do servidor")
            description: qsTr("CPU, memória, disco e rede no rodapé. Nada é instalado no servidor.")
            mobaName: "Remote monitoring"
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Teclado e texto")
        Layout.fillWidth: true
        SshCheck {
            key: "backspaceCtrlH"
            text: qsTr("Backspace envia Ctrl+H")
            description: qsTr("Marque se o Backspace mostra ^? ou não apaga.")
            mobaName: "Backspace sends ^H"
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_charset"
            label: qsTr("Codificação do texto")
            helpText: qsTr("Mude só se os acentos aparecerem trocados.")
            readonly property var names: root.ssh.charsets()
            model: names
            currentIndex: Math.max(0, names.indexOf(root.opts.charset))
            onActivated: function(index) { root.opts.charset = index === 0 ? "" : names[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            objectName: "ssh_pasteDelayMs"
            label: qsTr("Intervalo entre linhas ao colar")
            helpText: qsTr("Para equipamentos lentos, que perdem parte do texto colado.")
            readonly property var delays: [0, 50, 100, 250, 500, 1000]
            model: delays.map(function(d) { return d === 0 ? qsTr("Sem intervalo") : qsTr("%1 ms").arg(d) })
            currentIndex: Math.max(0, delays.indexOf(root.opts.pasteDelayMs))
            onActivated: function(index) { root.opts.pasteDelayMs = delays[index] }
            Layout.fillWidth: true
        }
    }
}
