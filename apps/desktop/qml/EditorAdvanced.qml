import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor > Avançado: programa ao conectar e aviso de RemoteApp.
ColumnLayout {
    id: root
    readonly property var opts: AppController.options

    spacing: Theme.space4

    ZCard {
        title: qsTr("Programa ao conectar")
        subtitle: qsTr("Abre só este programa em vez da área de trabalho completa. O servidor precisa permitir.")
        Layout.fillWidth: true
        ZSwitch {
            id: startProgram
            text: qsTr("Iniciar um programa ao conectar")
            mstscName: qsTr("Programas > Iniciar o seguinte programa ao conectar")
            checked: root.opts.alternateShell !== ""
            onToggled: {
                if (!checked) {
                    root.opts.alternateShell = ""
                    root.opts.shellWorkingDirectory = ""
                }
            }
            Layout.fillWidth: true
        }
        ZTextField {
            objectName: "opt_alternateShell"
            visible: startProgram.checked
            label: qsTr("Programa")
            placeholderText: qsTr("ex.: C:\\Program Files\\App\\app.exe")
            mstscName: qsTr("Programas > Caminho e nome do arquivo do programa")
            text: root.opts.alternateShell
            onTextEdited: if (text !== root.opts.alternateShell) root.opts.alternateShell = text
            Layout.fillWidth: true
        }
        ZTextField {
            objectName: "opt_shellWorkingDirectory"
            visible: startProgram.checked
            label: qsTr("Iniciar na pasta")
            placeholderText: qsTr("ex.: C:\\Users\\maria")
            mstscName: qsTr("Programas > Iniciar na seguinte pasta")
            text: root.opts.shellWorkingDirectory
            onTextEdited: if (text !== root.opts.shellWorkingDirectory) root.opts.shellWorkingDirectory = text
            Layout.fillWidth: true
        }
        ZBanner {
            visible: root.opts.remoteApplicationMode
            tone: "info"
            text: qsTr("Este arquivo abre o RemoteApp \"%1\". Janelas integradas de RemoteApp ainda não são suportadas; o programa abre dentro da janela da sessão.")
                  .arg(root.opts.remoteApplicationName !== "" ? root.opts.remoteApplicationName
                                                             : root.opts.remoteApplicationProgram)
            Layout.fillWidth: true
        }
    }
}
