import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Zenor

// Editor > Recursos (aba Recursos Locais do MSTSC e os diálogos de áudio e
// de dispositivos): som, teclado, área de transferência, impressoras,
// arquivos, pastas e dispositivos.
ColumnLayout {
    id: root
    readonly property var opts: AppController.options
    property var volumes: []

    spacing: Theme.space4
    Component.onCompleted: volumes = AppController.mountedVolumes()
    onVisibleChanged: if (visible) volumes = AppController.mountedVolumes()

    function hasDrive(entry) {
        return root.opts.redirectedDrives.indexOf(entry) >= 0
    }
    function setDrive(entry, on) {
        var drives = root.opts.redirectedDrives.slice()
        var pos = drives.indexOf(entry)
        if (on && pos < 0)
            drives.push(entry)
        if (!on && pos >= 0)
            drives.splice(pos, 1)
        root.opts.redirectedDrives = drives
    }
    // Pasta pessoal e "todas as unidades" pedem confirmação (PRD SEG-08).
    function requestSensitive(entry, checkbox) {
        confirm.entry = entry
        confirm.checkbox = checkbox
        confirm.text = entry === "%"
                ? qsTr("O computador remoto poderá ler e alterar todos os arquivos da sua pasta pessoal, inclusive configurações e chaves. Prefira compartilhar só uma subpasta.")
                : qsTr("O computador remoto poderá ler e alterar os arquivos de todos os volumes montados neste computador e dos que você conectar durante a sessão.")
        confirm.open()
    }

    ZCard {
        title: qsTr("Som")
        Layout.fillWidth: true
        ZText { text: qsTr("Som do computador remoto"); font.weight: Font.Medium }
        ColumnLayout {
            objectName: "opt_audioMode"
            spacing: 0
            ZRadio {
                text: qsTr("Tocar neste computador")
                mstscName: qsTr("Áudio remoto > Reproduzir neste computador")
                helpTip: qsTr("O som dos programas do Windows sai pelas caixas ou fones deste computador. Use \"Tocar no computador remoto\" se alguém estiver junto dele.")
                checked: root.opts.audioMode === 0
                onToggled: if (checked) root.opts.audioMode = 0
            }
            ZRadio {
                text: qsTr("Tocar no computador remoto")
                checked: root.opts.audioMode === 1
                onToggled: if (checked) root.opts.audioMode = 1
            }
            ZRadio {
                text: qsTr("Não tocar")
                checked: root.opts.audioMode === 2
                onToggled: if (checked) root.opts.audioMode = 2
            }
        }
        ZSwitch {
            objectName: "opt_audioCapture"
            text: qsTr("Usar o microfone deste computador")
            mstscName: qsTr("Áudio remoto > Gravar deste computador")
            checked: root.opts.audioCapture
            onToggled: root.opts.audioCapture = checked
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Teclado")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "opt_keyboardHook"
            label: qsTr("Atalhos do Windows (Alt+Tab, tecla Windows)")
            mstscName: qsTr("Recursos Locais > Aplicar combinações de teclas do Windows")
            helpTip: qsTr("Define quem recebe Alt+Tab, a tecla Windows e outros atalhos: este computador ou o Windows remoto. O Ctrl+Alt+Del do teclado fica sempre aqui; use Ctrl+Alt+End para mandá-lo.")
            model: [qsTr("Ficam neste computador"), qsTr("Vão para o computador remoto"),
                    qsTr("Vão para o computador remoto só em tela inteira")]
            currentIndex: root.opts.keyboardHook
            onActivated: function(index) { root.opts.keyboardHook = index }
            Layout.fillWidth: true
        }
        ZBanner {
            visible: AppController.wayland
            tone: "warning"
            text: qsTr("Nesta sessão Wayland o sistema mantém Alt+Tab e a tecla Windows. Use os atalhos alternativos (Alt+Page Up, Alt+Home...) listados na Ajuda.")
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Copiar, colar e imprimir")
        Layout.fillWidth: true
        ZSwitch {
            objectName: "opt_redirectClipboard"
            text: qsTr("Área de transferência")
            description: qsTr("Copiar aqui e colar lá, e o contrário: textos, imagens e arquivos.")
            mstscName: qsTr("Recursos Locais > Área de Transferência")
            checked: root.opts.redirectClipboard
            onToggled: root.opts.redirectClipboard = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_redirectPrinters"
            text: qsTr("Impressoras")
            description: qsTr("As impressoras deste computador aparecem no Windows.")
            mstscName: qsTr("Recursos Locais > Impressoras")
            checked: root.opts.redirectPrinters
            onToggled: root.opts.redirectPrinters = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_fileDropEnabled"
            text: qsTr("Arrastar arquivos para a sessão")
            description: qsTr("Arquivos soltos na janela aparecem no Windows, em Este Computador, na unidade Zenor.")
            helpTip: qsTr("Os arquivos são copiados para uma pasta deste computador só desta conexão, compartilhada com o Windows como \\\\tsclient\\Zenor. No Windows, copie de lá para onde quiser.")
            checked: root.opts.fileDropEnabled
            onToggled: root.opts.fileDropEnabled = checked
            Layout.fillWidth: true
        }
    }

    ZCard {
        objectName: "opt_redirectedDrives"
        title: qsTr("Pastas e unidades")
        subtitle: qsTr("Aparecem no Windows em Este Computador. O computador remoto pode ler e alterar os arquivos.")
        Layout.fillWidth: true
        ZCheckBox {
            id: homeBox
            text: qsTr("Pasta pessoal (%1)").arg(AppController.homePath())
            mstscName: qsTr("Dispositivos e recursos locais > Unidades")
            checked: root.hasDrive("%")
            onToggled: checked ? root.requestSensitive("%", homeBox) : root.setDrive("%", false)
            Layout.fillWidth: true
        }
        Repeater {
            model: root.volumes
            ZCheckBox {
                required property var modelData
                text: qsTr("%1 (%2)").arg(modelData.label).arg(modelData.path)
                checked: root.hasDrive(modelData.path) || root.hasDrive("*")
                enabled: !root.hasDrive("*")
                onToggled: root.setDrive(modelData.path, checked)
                Layout.fillWidth: true
            }
        }
        ZCheckBox {
            id: allBox
            text: qsTr("Todas as unidades, inclusive as que eu conectar depois")
            checked: root.hasDrive("*")
            onToggled: checked ? root.requestSensitive("*", allBox) : root.setDrive("*", false)
            Layout.fillWidth: true
        }
        ZCheckBox {
            text: qsTr("Unidades que eu conectar depois (pendrives)")
            checked: root.hasDrive("DynamicDrives") || root.hasDrive("*")
            enabled: !root.hasDrive("*")
            onToggled: root.setDrive("DynamicDrives", checked)
            Layout.fillWidth: true
        }
        Repeater {
            model: root.opts.redirectedDrives.filter(function(d) {
                return d !== "%" && d !== "*" && d !== "DynamicDrives"
                       && root.volumes.every(function(v) { return v.path !== d })
            })
            ZListRow {
                required property string modelData
                iconName: "folder"
                title: AppController.classifyDrive(modelData).label
                Layout.fillWidth: true
                trailing: ZIconButton {
                    iconName: "close"
                    label: qsTr("Parar de compartilhar %1").arg(modelData)
                    onClicked: root.setDrive(modelData, false)
                }
            }
        }
        ZButton {
            text: qsTr("&Adicionar pasta...")
            iconName: "plus"
            onClicked: folderPicker.open()
        }
        ZBanner {
            id: folderWarning
            visible: text !== ""
            tone: "danger"
            text: ""
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Outros dispositivos")
        Layout.fillWidth: true
        ZSwitch {
            objectName: "opt_redirectSmartcards"
            text: qsTr("Cartões inteligentes")
            description: qsTr("Para entrar no Windows com cartão e PIN.")
            mstscName: qsTr("Dispositivos e recursos locais > Cartões inteligentes")
            checked: root.opts.redirectSmartcards
            onToggled: root.opts.redirectSmartcards = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_redirectWebAuthn"
            text: qsTr("Chaves de segurança e Windows Hello (WebAuthn)")
            checked: root.opts.redirectWebAuthn
            onToggled: root.opts.redirectWebAuthn = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_redirectCameras"
            text: qsTr("Câmeras")
            checked: root.opts.redirectCameras
            onToggled: root.opts.redirectCameras = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_redirectComPorts"
            text: qsTr("Portas seriais")
            mstscName: qsTr("Dispositivos e recursos locais > Portas")
            checked: root.opts.redirectComPorts
            onToggled: root.opts.redirectComPorts = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_redirectUsb"
            text: qsTr("Outros dispositivos USB conectados durante a sessão")
            checked: root.opts.redirectUsb
            onToggled: root.opts.redirectUsb = checked
            Layout.fillWidth: true
        }
        ZText {
            text: qsTr("O servidor pode bloquear qualquer um destes recursos. Nesse caso ele não aparece no Windows, e o painel \"Esta sessão\" mostra o motivo.")
            role: "caption"
            muted: true
            Layout.fillWidth: true
        }
    }

    FolderDialog {
        id: folderPicker
        title: qsTr("Escolher pasta para compartilhar")
        onAccepted: {
            var path = AppController.toLocalPath(selectedFolder)
            var info = AppController.classifyDrive(path)
            folderWarning.text = ""
            if (info.kind === "root") {
                folderWarning.text = qsTr("Compartilhar a raiz do sistema não é permitido.")
                return
            }
            if (info.kind === "home") {
                root.requestSensitive("%", null)
                return
            }
            root.setDrive(path, true)
        }
    }

    ZDialog {
        id: confirm
        property string entry: ""
        property var checkbox: null
        property alias text: confirmText.text
        title: qsTr("Compartilhar com o computador remoto?")
        iconName: "alert"
        tone: "warning"
        ZText {
            id: confirmText
            width: parent ? parent.width : 400
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: confirm.reject() }
            ZButton { text: qsTr("Compartilhar"); kind: "primary"; onClicked: confirm.accept() }
        }
        onAccepted: root.setDrive(entry, true)
        onRejected: {
            if (checkbox !== null)
                checkbox.checked = false
        }
    }
}
