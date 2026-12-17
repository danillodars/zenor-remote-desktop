import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Zenor

// Preferências > Terminal (PRD SSH, TER-05 a TER-11, TER-17): o padrão de
// todas as conexões; cada uma pode ter cores, fonte e histórico próprios.
ColumnLayout {
    id: root
    readonly property TerminalSettings settings: AppController.ssh.settings
    spacing: Theme.space4

    component Option: ZSwitch {
        id: option
        required property string key
        checked: root.settings[key]
        onToggled: {
            var on = checked
            checked = Qt.binding(function() { return root.settings[option.key] })
            root.settings[key] = on
        }
        Layout.fillWidth: true
    }

    ZCard {
        title: qsTr("Aparência")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "terminalScheme"
            label: qsTr("Cores")
            readonly property var ids: root.settings.schemes.map(function(s) { return s.id })
            model: root.settings.schemes.map(function(s) { return s.name })
            currentIndex: Math.max(0, ids.indexOf(root.settings.colorScheme))
            onActivated: function(index) { root.settings.colorScheme = ids[index] }
            Layout.fillWidth: true
        }
        Rectangle {
            readonly property var colors: root.settings.preview(root.settings.colorScheme, Theme.dark)
            implicitHeight: sample.implicitHeight + 2 * Theme.space2
            radius: Theme.radius
            color: colors.background
            border.color: Theme.border
            Accessible.ignored: true
            Layout.fillWidth: true
            // Quebra de linha: as 16 cores não cabem numa só com fonte grande.
            Flow {
                id: sample
                x: Theme.space3
                y: Theme.space2
                width: parent.width - 2 * Theme.space3
                spacing: Theme.space2
                Label {
                    id: prompt
                    text: "maria@servidor01:~$"
                    color: sample.parent.colors.foreground
                    font.family: root.settings.fontFamily
                    font.pointSize: root.settings.fontSize
                }
                Repeater {
                    model: sample.parent.colors.ansi
                    Item {
                        id: swatch
                        required property color modelData
                        implicitWidth: 14
                        implicitHeight: prompt.implicitHeight
                        Rectangle {
                            width: 14
                            height: 14
                            radius: 3
                            anchors.centerIn: parent
                            color: swatch.modelData
                        }
                    }
                }
            }
        }
        ZComboBox {
            label: qsTr("Fonte")
            model: root.settings.fontFamilies
            currentIndex: root.settings.fontFamilies.indexOf(root.settings.fontFamily)
            onActivated: function(index) { root.settings.fontFamily = root.settings.fontFamilies[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            label: qsTr("Tamanho da fonte")
            readonly property var sizes: [8, 9, 10, 11, 12, 13, 14, 16, 18, 20, 24]
            model: sizes
            currentIndex: sizes.indexOf(root.settings.fontSize)
            onActivated: function(index) { root.settings.fontSize = sizes[index] }
            Layout.fillWidth: true
        }
        ZComboBox {
            label: qsTr("Cursor")
            model: [qsTr("Bloco"), qsTr("Sublinhado"), qsTr("Barra")]
            currentIndex: root.settings.cursorShape
            onActivated: function(index) { root.settings.cursorShape = index }
            Layout.fillWidth: true
        }
        Option { key: "cursorBlink"; text: qsTr("Cursor piscando") }
        ZComboBox {
            label: qsTr("Linhas guardadas para rolar")
            readonly property var sizes: [1000, 10000, 50000, 100000]
            model: sizes.map(function(s) { return s.toLocaleString(Qt.locale(), "f", 0) })
            currentIndex: Math.max(0, sizes.indexOf(root.settings.scrollback))
            onActivated: function(index) { root.settings.scrollback = sizes[index] }
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Copiar e colar")
        Layout.fillWidth: true
        Option { key: "copyOnSelect"; text: qsTr("Copiar ao selecionar") }
        Option { key: "pasteOnRightClick"; text: qsTr("Colar com o botão direito"); description: qsTr("Shift + botão direito abre o menu.") }
        Option {
            key: "warnMultilinePaste"
            text: qsTr("Confirmar antes de colar várias linhas")
            description: qsTr("Mostra o texto antes. Em servidores de produção a confirmação aparece sempre.")
        }
        Option {
            key: "allowClipboardWrite"
            text: qsTr("Deixar o servidor escrever na área de transferência")
            description: qsTr("Usado por alguns editores (OSC 52). O servidor nunca consegue ler o que você copiou.")
        }
    }

    ZCard {
        title: qsTr("Avisos e abas")
        Layout.fillWidth: true
        Option {
            key: "notifyFinished"
            text: qsTr("Avisar quando um comando demorado terminar")
            description: qsTr("Só quando a aba não está em foco. O texto do comando não aparece no aviso.")
        }
        ZComboBox {
            label: qsTr("A partir de")
            enabled: root.settings.notifyFinished
            readonly property var values: [10, 30, 60, 300]
            model: [qsTr("10 segundos"), qsTr("30 segundos"), qsTr("1 minuto"), qsTr("5 minutos")]
            currentIndex: values.indexOf(root.settings.notifyAfterSeconds)
            onActivated: function(index) { root.settings.notifyAfterSeconds = values[index] }
            Layout.fillWidth: true
        }
        Option { key: "restoreTabs"; text: qsTr("Reabrir as abas da última vez"); description: qsTr("Ao abrir o Zenor.") }
    }

    ZCard {
        title: qsTr("Gravação da saída")
        subtitle: qsTr("Guarda em arquivo o que o terminal mostra. Uma senha que o servidor mostrar na tela também vai para o arquivo.")
        Layout.fillWidth: true
        Option { key: "logAlways"; text: qsTr("Gravar todas as sessões") }
        ZText { text: root.settings.logDirectory; font.family: Theme.fontMono; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
        ZButton { text: qsTr("Escolher a pasta..."); iconName: "folder"; onClicked: folderDialog.open() }
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("Pasta das gravações")
        onAccepted: root.settings.logDirectory = decodeURIComponent(selectedFolder.toString().replace("file://", ""))
    }
}
