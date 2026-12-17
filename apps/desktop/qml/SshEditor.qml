import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor da conexão SSH (PRD SSH, LST-03): mesmas regras do editor RDP
// (seções, busca de opções, salvamento automático). A busca encontra também
// o nome da opção no MobaXterm.
Item {
    id: editor
    objectName: "sshEditor"
    property bool showBack: false
    readonly property SshController ssh: AppController.ssh
    readonly property var opts: ssh.options
    property string problem: ""
    readonly property var sections: [
        { title: qsTr("Básico"), icon: "server" },
        { title: qsTr("Terminal"), icon: "terminal" },
        { title: qsTr("Arquivos"), icon: "folder" },
        { title: qsTr("Túneis e X11"), icon: "tunnel" },
        { title: qsTr("Segurança e rede"), icon: "shield" },
        { title: qsTr("Avançado"), icon: "settings" }
    ]
    property alias currentSection: sidebar.currentIndex

    signal backRequested()
    signal connectRequested()
    signal removeRequested()
    signal duplicateRequested()
    signal manageTunnelsRequested()

    function showSection(index) {
        sidebar.currentIndex = index
        scroller.ScrollBar.vertical.position = 0
    }
    function save() {
        problem = ssh.save()
        if (problem === "")
            savedNote.flash()
    }

    readonly property var searchIndex: [
        { t: qsTr("Nome da conexão"), s: 0, o: "ssh_name", k: "name session name" },
        { t: qsTr("Servidor"), s: 0, o: "ssh_host", k: "remote host endereço computador" },
        { t: qsTr("Porta"), s: 0, o: "ssh_port", k: "port 22" },
        { t: qsTr("Usuário"), s: 0, o: "ssh_username", k: "specify username login user" },
        { t: qsTr("Grupo"), s: 0, o: "ssh_group", k: "folder pasta sessions folder" },
        { t: qsTr("Chave"), s: 0, o: "ssh_identityFile", k: "use private key identityfile pem ppk" },
        { t: qsTr("Sempre pedir a senha"), s: 0, o: "ssh_promptForPassword", k: "password senha" },
        { t: qsTr("Servidor de produção"), s: 0, o: "ssh_production", k: "production proteção confirmação" },
        { t: qsTr("Cor da aba"), s: 0, o: "ssh_color", k: "tab color cor borda" },
        { t: qsTr("Manter a sessão rodando no servidor"), s: 1, o: "ssh_persistentSession", k: "tmux screen persistente queda" },
        { t: qsTr("Reconectar sozinho"), s: 1, o: "ssh_autoReconnect", k: "reconnect queda automático" },
        { t: qsTr("Cores do terminal"), s: 1, o: "ssh_colorScheme", k: "terminal colors scheme esquema tema" },
        { t: qsTr("Fonte do terminal"), s: 1, o: "ssh_fontFamily", k: "terminal font fonte" },
        { t: qsTr("Tamanho da fonte"), s: 1, o: "ssh_fontSize", k: "font size" },
        { t: qsTr("Linhas guardadas"), s: 1, o: "ssh_scrollback", k: "scrollback histórico rolar" },
        { t: qsTr("Comando ao entrar"), s: 1, o: "ssh_command", k: "execute command macro at session start" },
        { t: qsTr("Manter a aba aberta"), s: 1, o: "ssh_keepOpenAfterCommand", k: "do not exit after command ends" },
        { t: qsTr("Gravar a saída"), s: 1, o: "ssh_logOutput", k: "log terminal output gravação" },
        { t: qsTr("Uso do servidor"), s: 1, o: "ssh_monitor", k: "remote monitoring cpu memória" },
        { t: qsTr("Backspace envia Ctrl+H"), s: 1, o: "ssh_backspaceCtrlH", k: "backspace sends ^h" },
        { t: qsTr("Codificação do texto"), s: 1, o: "ssh_charset", k: "charset utf-8 latin acentos" },
        { t: qsTr("Intervalo ao colar"), s: 1, o: "ssh_pasteDelayMs", k: "paste delay between lines" },
        { t: qsTr("Painel de arquivos"), s: 2, o: "ssh_filesPanel", k: "ssh-browser sftp scp" },
        { t: qsTr("Só arquivos"), s: 2, o: "ssh_filesOnly", k: "sftp session" },
        { t: qsTr("Túneis"), s: 3, o: "ssh_tunnels", k: "tunnel port forwarding mobasshtunnel encaminhamento" },
        { t: qsTr("Programas gráficos (X11)"), s: 3, o: "ssh_x11", k: "x11-forwarding x server janelas" },
        { t: qsTr("Servidores de salto"), s: 4, o: "ssh_jumps", k: "gateway jump host ssh gateway proxyjump bastion" },
        { t: qsTr("Proxy"), s: 4, o: "ssh_proxyKind", k: "proxy socks http" },
        { t: qsTr("Manter a conexão viva"), s: 4, o: "ssh_keepAliveSeconds", k: "ssh keepalive" },
        { t: qsTr("Comprimir os dados"), s: 4, o: "ssh_compression", k: "compression" },
        { t: qsTr("Agente de chaves"), s: 4, o: "ssh_useAgent", k: "mobagent pageant ssh agent" },
        { t: qsTr("Encaminhar o agente"), s: 4, o: "ssh_agentForwarding", k: "allow agent forwarding" },
        { t: qsTr("Algoritmos antigos"), s: 4, o: "ssh_legacyAlgorithms", k: "legacy ssh-rsa sha1 cbc cisco" },
        { t: qsTr("Idioma no servidor"), s: 5, o: "ssh_sendLocale", k: "adapt locales on remote server lang lc_all" },
        { t: qsTr("Variáveis de ambiente"), s: 5, o: "ssh_environment", k: "environment variables setenv" }
    ]
    function searchOptions(text) {
        var q = text.trim().toLowerCase()
        if (q === "")
            return []
        var out = []
        for (var i = 0; i < searchIndex.length; ++i) {
            var e = searchIndex[i]
            if (e.t.toLowerCase().indexOf(q) >= 0 || e.k.indexOf(q) >= 0)
                out.push(e)
        }
        return out
    }

    // Grava já o que espera o salvamento automático: antes de abrir outra
    // conexão no editor.
    function flush() {
        if (autoSaveTimer.running) {
            autoSaveTimer.stop()
            ssh.autoSave()
        }
    }

    // Salvamento automático das conexões da lista (EDI-06).
    Timer {
        id: autoSaveTimer
        interval: 700
        onTriggered: {
            editor.problem = editor.ssh.problems().join(" ")
            if (editor.problem === "")
                editor.save()
        }
    }
    Connections {
        target: editor.opts
        function onEdited() {
            editor.problem = ""
            if (editor.ssh.editing !== "")
                autoSaveTimer.restart()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Cabeçalho: voltar, nome, estado de salvamento e ações.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: header.implicitHeight + 2 * Theme.space3
            color: Theme.surface
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
            RowLayout {
                id: header
                anchors.fill: parent
                anchors.leftMargin: Theme.space3
                anchors.rightMargin: Theme.space4
                spacing: Theme.space2
                ZIconButton {
                    visible: editor.showBack
                    iconName: "arrow-left"
                    label: qsTr("Voltar para a lista")
                    onClicked: editor.backRequested()
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Layout.leftMargin: editor.showBack ? 0 : Theme.space2
                    ZText {
                        text: editor.opts.name !== "" ? editor.opts.name
                            : editor.opts.host !== "" ? editor.opts.host : qsTr("Nova conexão SSH")
                        role: "title"
                        elide: Text.ElideRight
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                        Accessible.role: Accessible.Heading
                    }
                    ZText {
                        id: savedNote
                        property bool justSaved: false
                        function flash() { justSaved = true; savedTimer.restart() }
                        Timer { id: savedTimer; interval: 2500; onTriggered: savedNote.justSaved = false }
                        text: editor.problem !== "" ? editor.problem
                              : editor.ssh.editing !== ""
                              ? (justSaved ? qsTr("Alterações salvas") : qsTr("Salva na lista · as alterações são salvas sozinhas"))
                              : qsTr("Não salva · dê um nome para guardá-la na lista")
                        color: editor.problem !== "" ? Theme.danger : Theme.textMuted
                        role: "caption"
                        elide: Text.ElideMiddle
                        wrapMode: Text.NoWrap
                        Layout.fillWidth: true
                    }
                }
                ZButton {
                    objectName: "sshEditorSaveButton"
                    visible: editor.ssh.editing === ""
                    text: qsTr("&Salvar na lista")
                    iconName: "star"
                    enabled: editor.opts.host.trim() !== "" && !AppController.publicMode
                    onClicked: editor.save()
                }
                ZButton {
                    objectName: "sshEditorConnectButton"
                    text: qsTr("Co&nectar")
                    kind: "primary"
                    iconName: "play"
                    enabled: editor.opts.host.trim() !== ""
                    onClicked: editor.connectRequested()
                }
                ZIconButton {
                    id: editorMore
                    objectName: "sshEditorMenuButton"
                    visible: editor.ssh.editing !== ""
                    iconName: "more"
                    label: qsTr("Mais ações")
                    onClicked: editorMenu.popup(editorMore, 0, editorMore.height)
                }
                Menu {
                    id: editorMenu
                    MenuItem { text: qsTr("Duplicar"); onTriggered: editor.duplicateRequested() }
                    MenuItem { text: qsTr("Remover da lista"); onTriggered: editor.removeRequested() }
                }
            }
        }

        RowLayout {
            spacing: 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Seções e busca.
            Rectangle {
                color: Theme.background
                Layout.fillHeight: true
                implicitWidth: editor.width < 640 ? 64 : 220
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.space3
                    spacing: Theme.space3
                    TextField {
                        id: optionSearch
                        objectName: "sshOptionSearch"
                        visible: editor.width >= 640
                        Layout.fillWidth: true
                        implicitHeight: Theme.controlHeight
                        leftPadding: Theme.space2 + Theme.iconSmall + Theme.space2
                        placeholderText: qsTr("Buscar opção")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        font.pointSize: Theme.fontBody
                        selectByMouse: true
                        Accessible.name: qsTr("Buscar opção")
                        Keys.onDownPressed: results.forceActiveFocus()
                        onAccepted: if (results.count > 0) editor.pickResult(results.model[0])
                        background: Rectangle {
                            radius: Theme.radius
                            color: Theme.surface
                            border.width: optionSearch.activeFocus ? 2 : 1
                            border.color: optionSearch.activeFocus ? Theme.focus : Theme.borderStrong
                            ZIcon {
                                x: Theme.space2
                                anchors.verticalCenter: parent.verticalCenter
                                name: "search"
                                size: Theme.iconSmall
                                color: Theme.textMuted
                            }
                        }
                    }
                    ListView {
                        id: results
                        objectName: "sshOptionSearchResults"
                        visible: optionSearch.text.trim() !== ""
                        model: editor.searchOptions(optionSearch.text)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        keyNavigationEnabled: true
                        Accessible.role: Accessible.List
                        Accessible.name: qsTr("Opções encontradas")
                        delegate: ItemDelegate {
                            id: hit
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            hoverEnabled: true
                            highlighted: ListView.isCurrentItem && results.activeFocus
                            Accessible.name: modelData.t + ", " + editor.sections[modelData.s].title
                            onClicked: editor.pickResult(modelData)
                            Keys.onReturnPressed: editor.pickResult(modelData)
                            contentItem: ColumnLayout {
                                spacing: 0
                                Label {
                                    text: hit.modelData.t
                                    color: Theme.text
                                    font.pointSize: Theme.fontBody
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: editor.sections[hit.modelData.s].title
                                    color: Theme.textMuted
                                    font.pointSize: Theme.fontCaption
                                }
                            }
                            background: Rectangle {
                                radius: Theme.radius
                                color: hit.highlighted || hit.hovered ? Theme.surfaceHover : "transparent"
                            }
                        }
                    }
                    ZText {
                        visible: results.visible && results.count === 0
                        text: qsTr("Nenhuma opção com esse nome.")
                        muted: true
                        role: "caption"
                        Layout.fillWidth: true
                    }
                    ZSidebar {
                        id: sidebar
                        objectName: "sshEditorSections"
                        visible: !results.visible
                        model: editor.sections
                        currentIndex: 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Accessible.name: qsTr("Seções da conexão")
                        compact: editor.width < 640
                    }
                }
            }

            ScrollView {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                Item {
                    id: pages
                    readonly property var current: [basicPage, terminalPage, filesPage, tunnelsPage,
                                                    networkPage, advancedPage][sidebar.currentIndex]
                    readonly property real pageWidth: Math.min(720, width - 2 * Theme.space5)
                    width: scroller.availableWidth
                    implicitHeight: (current ? current.implicitHeight : 0) + 2 * Theme.space5
                    Rectangle {
                        id: flash
                        objectName: "sshOptionHighlight"
                        z: 10
                        opacity: 0
                        radius: Theme.radius
                        color: "transparent"
                        border.width: 2
                        border.color: Theme.accent
                        SequentialAnimation {
                            id: flashAnimation
                            NumberAnimation { target: flash; property: "opacity"; to: 1; duration: Theme.animationFast }
                            PauseAnimation { duration: 1200 }
                            NumberAnimation { target: flash; property: "opacity"; to: 0; duration: Theme.animationNormal }
                        }
                    }
                    SshEditorBasic {
                        id: basicPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === basicPage
                        onSaveRequested: editor.save()
                    }
                    SshEditorTerminal {
                        id: terminalPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === terminalPage
                    }
                    SshEditorFiles {
                        id: filesPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === filesPage
                    }
                    SshEditorTunnels {
                        id: tunnelsPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === tunnelsPage
                        onManageTunnelsRequested: editor.manageTunnelsRequested()
                    }
                    SshEditorNetwork {
                        id: networkPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === networkPage
                    }
                    SshEditorAdvanced {
                        id: advancedPage
                        x: Theme.space5; y: Theme.space5; width: pages.pageWidth
                        visible: pages.current === advancedPage
                    }
                }
            }
        }
    }

    function pickResult(entry) {
        optionSearch.text = ""
        showSection(entry.s)
        if (entry.o !== "")
            Qt.callLater(highlightOption, entry.o)
    }

    function findByName(item, name) {
        if (item.objectName === name)
            return item
        for (var i = 0; i < item.children.length; ++i) {
            var found = findByName(item.children[i], name)
            if (found !== null)
                return found
        }
        return null
    }

    // Leva a opção encontrada para a vista e a destaca por um instante.
    function highlightOption(name) {
        var target = findByName(pages.current, name)
        if (target === null)
            return
        var pos = target.mapToItem(pages, 0, 0)
        var flick = scroller.contentItem
        flick.contentY = Math.max(0, Math.min(pos.y - Theme.space5, flick.contentHeight - flick.height))
        flash.x = pos.x - Theme.space2
        flash.y = pos.y - Theme.space2
        flash.width = target.width + 2 * Theme.space2
        flash.height = target.height + 2 * Theme.space2
        flashAnimation.restart()
        target.forceActiveFocus()
    }
}
