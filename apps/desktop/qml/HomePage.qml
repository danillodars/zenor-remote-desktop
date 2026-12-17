import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Tela inicial (PRD do redesenho, INI-01 a INI-06): campo único para
// conectar e buscar, lista de conexões e, na primeira execução, o estado
// vazio que ensina o que digitar.
Item {
    id: page
    objectName: "homePage"
    property alias computerField: field
    property alias list: connectionList
    property string statusMessage: ""
    property string statusTone: "danger"
    // Ao lado do editor: só o que cabe; o resto fica no menu "Nova conexão".
    readonly property bool narrow: width < 520
    readonly property bool empty: AppController.connections.totalCount === 0

    signal connectRequested()
    signal connectRow(int row, bool otherUser)
    signal editRow(int row)
    signal exportRow(int row)
    signal renameRow(int row, string name)
    signal removeRow(int row)
    signal newConnectionRequested()
    signal openFileRequested()
    signal rdpDropped(url file)
    // SSH (PRD SSH).
    signal sshRequested(string address)
    signal newSshConnectionRequested(string address)
    signal importRequested()
    signal toolRequested(string name)       // local | tunnels | keys | run | export
    signal openGroupRequested(string group)
    signal runInGroupRequested(string group)
    readonly property bool ssh: AppController.ssh.isSsh(AppController.options.address)

    // Enter na tela inicial: com o filtro deixando uma conexão só, conecta
    // a ela; senão, ao endereço digitado.
    function submit() {
        var c = AppController.connections
        if (c.filter !== "" && c.count === 1
                && c.get(0).address.toLowerCase() !== AppController.options.address.trim().toLowerCase()) {
            page.connectRow(0, false)
            return
        }
        if (page.ssh) {
            page.sshRequested(AppController.options.address.trim())
            return
        }
        page.connectRequested()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space5
        spacing: Theme.space3

        ZText {
            text: page.empty ? qsTr("Conecte-se a um computador") : qsTr("Conectar")
            role: page.empty ? "display" : "title"
            horizontalAlignment: page.empty ? Text.AlignHCenter : Text.AlignLeft
            Layout.fillWidth: true
            Layout.topMargin: page.empty ? Theme.space6 : 0
            Accessible.role: Accessible.Heading
        }
        ZText {
            visible: page.empty
            text: qsTr("Digite o nome ou o endereço que o suporte passou e clique em Conectar.")
            muted: true
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
        }

        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            Layout.maximumWidth: page.empty ? 560 : -1
            Layout.alignment: Qt.AlignHCenter
            ComputerField {
                id: field
                allProtocols: true
                Layout.fillWidth: true
                placeholderText: page.empty ? qsTr("ex.: servidor01")
                                            : qsTr("Computador ou conexão salva")
                onTextEdited: function(text) { AppController.connections.filter = text }
                onSubmitted: page.submit()
                Keys.onDownPressed: if (connectionList.count > 0) {
                    connectionList.currentIndex = 0
                    connectionList.forceActiveFocus()
                }
            }
            ZButton {
                objectName: "homeConnectButton"
                text: qsTr("Co&nectar")
                kind: "primary"
                iconName: "play"
                enabled: AppController.options.address.trim() !== ""
                onClicked: page.submit()
            }
        }
        ZText {
            readonly property string problem: page.ssh ? AppController.ssh.addressProblem(AppController.options.address)
                                                       : AppController.addressProblem(AppController.options.address)
            text: problem !== "" ? problem
                                 : page.ssh ? qsTr("Conexão SSH")
                                 : qsTr("Windows: servidor01 ou servidor01:3390. SSH: ssh usuario@servidor01")
            color: problem !== "" ? Theme.danger : Theme.textMuted
            role: "caption"
            horizontalAlignment: page.empty ? Text.AlignHCenter : Text.AlignLeft
            Layout.fillWidth: true
            Layout.maximumWidth: page.empty ? 560 : -1
            Layout.alignment: Qt.AlignHCenter
        }

        ZBanner {
            objectName: "homeStatus"
            visible: page.statusMessage !== ""
            tone: page.statusTone
            text: page.statusMessage
            Layout.fillWidth: true
        }

        // Primeira execução (INI-03).
        ZEmptyState {
            visible: page.empty
            iconName: "monitor"
            title: ""
            text: qsTr("A Área de Trabalho Remota precisa estar ativada no Windows (Configurações > Sistema > Área de Trabalho Remota).")
            Layout.fillWidth: true
            Layout.maximumWidth: 560
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.space4
            RowLayout {
                spacing: Theme.space2
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                ZText { text: qsTr("Tem um arquivo .rdp?"); muted: true; wrapMode: Text.NoWrap }
                ZButton {
                    text: qsTr("&Abrir arquivo")
                    kind: "subtle"
                    iconName: "file"
                    onClicked: page.openFileRequested()
                }
                Item { Layout.fillWidth: true }
            }
        }

        RowLayout {
            visible: !page.empty
            spacing: Theme.space2
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            ZText {
                text: AppController.connections.filter !== ""
                      ? qsTr("Conexões encontradas: %1").arg(AppController.connections.count)
                      : qsTr("Suas conexões")
                role: "emphasis"
                Layout.fillWidth: true
            }
            ZComboBox {
                objectName: "protocolFilter"
                visible: AppController.connections.hasBothProtocols
                readonly property var values: ["", "rdp", "ssh"]
                model: [qsTr("Todos os tipos"), qsTr("Windows (RDP)"), qsTr("Servidores (SSH)")]
                box.Accessible.name: qsTr("Tipo de conexão")
                currentIndex: Math.max(0, values.indexOf(AppController.connections.protocol))
                onActivated: function(index) { AppController.connections.protocol = values[index] }
                Layout.fillWidth: false
                Layout.preferredWidth: 180
            }
            ZButton {
                visible: AppController.connections.filter !== ""
                text: qsTr("Mostrar todas")
                kind: "subtle"
                onClicked: AppController.connections.filter = ""
            }
        }

        ConnectionList {
            id: connectionList
            visible: !page.empty
            Layout.fillWidth: true
            Layout.fillHeight: true
            onEditRequested: function(row) { page.editRow(row) }
            onConnectRequested: function(row, otherUser) { page.connectRow(row, otherUser) }
            onExportRequested: function(row) { page.exportRow(row) }
            onRenameRequested: function(row, name) { page.renameRow(row, name) }
            onRemoveRequested: function(row) { page.removeRow(row) }
            onOpenGroupRequested: function(group) { page.openGroupRequested(group) }
            onRunInGroupRequested: function(group) { page.runInGroupRequested(group) }
        }
        ZText {
            visible: !page.empty && AppController.connections.count === 0
            text: qsTr("Nenhuma conexão salva corresponde a \"%1\". Enter conecta a esse endereço.")
                  .arg(AppController.connections.filter)
            muted: true
            Layout.fillWidth: true
        }
        Item {
            visible: page.empty
            Layout.fillHeight: true
        }

        RowLayout {
            spacing: Theme.space2
            Layout.fillWidth: true
            Item { visible: page.empty; Layout.fillWidth: true }
            ZButton {
                id: newButton
                objectName: "newConnectionButton"
                text: qsTr("No&va conexão")
                iconName: "plus"
                onClicked: newMenu.popup(newButton, 0, newButton.height)
                // O tipo vem antes do formulário (PRD SSH, LST-02).
                Menu {
                    id: newMenu
                    MenuItem { objectName: "newRdpItem"; text: qsTr("Computador Windows (RDP)"); onTriggered: page.newConnectionRequested() }
                    MenuItem { objectName: "newSshItem"; text: qsTr("Servidor SSH"); onTriggered: page.newSshConnectionRequested("") }
                    MenuSeparator {}
                    MenuItem { text: qsTr("Abrir arquivo .rdp..."); onTriggered: page.openFileRequested() }
                    MenuItem { objectName: "importItem"; text: qsTr("Importar conexões..."); onTriggered: page.importRequested() }
                }
            }
            ZButton {
                visible: !page.empty && !page.narrow
                text: qsTr("Abrir arquivo .&rdp")
                iconName: "file"
                kind: "subtle"
                onClicked: page.openFileRequested()
            }
            Item { Layout.fillWidth: true }
            ZButton {
                id: toolsButton
                objectName: "sshToolsButton"
                visible: AppController.ssh.used
                text: qsTr("Ferramentas SSH")
                iconName: "terminal"
                kind: "subtle"
                onClicked: toolsMenu.popup(toolsButton, 0, toolsButton.height)
                Menu {
                    id: toolsMenu
                    MenuItem { text: qsTr("Túneis..."); onTriggered: page.toolRequested("tunnels") }
                    MenuItem { text: qsTr("Chaves e servidores conhecidos..."); onTriggered: page.toolRequested("keys") }
                    MenuItem { text: qsTr("Executar em um grupo..."); onTriggered: page.toolRequested("run") }
                    MenuItem { text: qsTr("Terminal deste computador"); onTriggered: page.toolRequested("local") }
                    MenuSeparator {}
                    MenuItem { text: qsTr("Exportar as conexões SSH..."); onTriggered: page.toolRequested("export") }
                }
            }
        }
    }

    // Arrastar um .rdp para a janela importa o arquivo (INI-06).
    DropArea {
        id: drop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: function(event) {
            if (!event.hasUrls)
                return
            for (var i = 0; i < event.urls.length; ++i) {
                var u = event.urls[i].toString()
                if (u.toLowerCase().endsWith(".rdp")) {
                    event.accept()
                    page.rdpDropped(event.urls[i])
                    return
                }
            }
        }
    }
    Rectangle {
        anchors.fill: parent
        anchors.margins: Theme.space2
        visible: drop.containsDrag
        radius: Theme.radiusLarge
        color: Theme.infoSurface
        border.color: Theme.accent
        border.width: 2
        opacity: 0.92
        ColumnLayout {
            anchors.centerIn: parent
            spacing: Theme.space2
            ZIcon { name: "file"; size: 40; color: Theme.accent; Layout.alignment: Qt.AlignHCenter }
            ZText { text: qsTr("Solte o arquivo .rdp para importar"); role: "emphasis" }
        }
    }
}
