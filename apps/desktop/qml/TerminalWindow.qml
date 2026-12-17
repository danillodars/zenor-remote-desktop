import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import Zenor

// Janela de terminais (PRD SSH, seção 7.2, 7.3): abas, divisão em até
// quatro, painel de arquivos e túneis, digitação em vários terminais,
// macros, comandos salvos e monitor do servidor.
ApplicationWindow {
    id: root
    readonly property SshController ssh: AppController.ssh
    readonly property TerminalSession current: tabs.current
    property alias tabs: tabs
    property string sidePanel: ""        // "" | "files" | "tunnels"
    property real sideWidth: 320
    property real splitX: 0.5
    property real splitY: 0.5
    property int otherWindows: 0         // para oferecer "Juntar"
    property bool closing: false
    property int modeBeforeFullscreen: Window.Windowed

    signal newConnectionRequested()
    signal detachRequested(TerminalSession session)
    signal joinRequested(TerminalSession session)
    signal openRequested(TerminalSession session)
    signal tabListChanged()              // abriu ou fechou uma aba: para reabrir depois
    signal manageTunnelsRequested()
    signal finished()                    // sem abas: a janela pode ser destruída

    title: current !== null ? (current.title !== "" ? current.title + " — " : "") + current.name + " — Zenor" : "Zenor"
    width: 1040
    height: 680
    minimumWidth: 480
    minimumHeight: 320
    color: Theme.background

    function addSession(session, begin) {
        tabs.add(session)
        if (session.filesPanel && !session.filesOnly && sidePanel === "")
            sidePanel = "files"
        if (begin)
            session.start()
        tabListChanged()
        Qt.callLater(focusCurrent)
    }
    function paneOf(session) {
        for (var i = 0; i < paneList.count; ++i)
            if (paneList.itemAt(i) !== null && paneList.itemAt(i).session === session)
                return paneList.itemAt(i)
        return null
    }
    function focusCurrent() {
        if (current !== null && !focusInPopup)
            paneOf(current).focusTerminal()
    }
    function toggleFullscreen() {
        if (visibility === Window.FullScreen) {
            visibility = modeBeforeFullscreen
        } else {
            modeBeforeFullscreen = visibility === Window.Maximized ? Window.Maximized : Window.Windowed
            visibility = Window.FullScreen
        }
    }
    function togglePanel(name) {
        sidePanel = sidePanel === name ? "" : name
        if (sidePanel === "")
            focusCurrent()
    }
    function duplicateCurrent() {
        if (current !== null)
            openRequested(ssh.duplicate(current))
    }

    // --- Fechar (ABA-02, SSH-19) ---------------------------------------------
    function busy(session) {
        return session.active || session.status === "connecting" || session.files.transfers.activeCount > 0
    }
    function requestClose(sessions, wholeWindow) {
        var alive = sessions.filter(busy)
        var kept = alive.some(function(s) { return s.persistent })
        if (alive.length === 0 || (!AppController.confirmDisconnect && !kept)) {
            closeNow(sessions, false, wholeWindow)
            return
        }
        closeDialog.sessions = sessions
        closeDialog.alive = alive
        closeDialog.kept = kept
        closeDialog.wholeWindow = wholeWindow
        closeDialog.open()
    }
    function closeNow(sessions, endOnServer, wholeWindow) {
        if (wholeWindow)
            closing = true
        for (var i = 0; i < sessions.length; ++i)
            sessions[i].close(endOnServer)
    }
    function sessionClosed(session) {
        tabs.take(session)
        ssh.dispose(session)
        if (!closing)
            tabListChanged()
        if (tabs.count === 0)
            finished()
        else
            Qt.callLater(focusCurrent)
    }
    onClosing: function(close) {
        if (tabs.count === 0)
            return
        close.accepted = false
        requestClose(tabs.sessions(), true)
    }

    // --- Vários terminais (ABA-06, LST-11) --------------------------------------
    function setMultiExec(on) {
        if (!on) {
            tabs.multiExec = false
            return
        }
        var production = tabs.productionNames()
        if (production.length === 0) {
            tabs.multiExec = true
            return
        }
        productionDialog.ask(production, function() { tabs.multiExec = true })
    }
    function setParticipating(session, on) {
        if (on && session.production)
            productionDialog.ask([session.name], function() { session.participating = true })
        else
            session.participating = on
    }

    onActiveChanged: if (active) focusCurrent()

    // O foco está num menu ou diálogo: os atalhos do terminal não valem.
    readonly property bool focusInPopup: {
        for (let item = root.activeFocusItem; item; item = item.parent)
            if (item === Overlay.overlay)
                return true
        return false
    }

    TerminalTabs {
        id: tabs
        onPanesChanged: Qt.callLater(root.focusCurrent)
    }
    // Só a aba em foco, na janela em foco, está "sendo vista".
    Instantiator {
        model: tabs
        delegate: Binding {
            required property TerminalSession session
            target: session
            property: "focused"
            value: root.active && root.current === session
            restoreMode: Binding.RestoreNone
        }
    }

    // --- Cabeçalho --------------------------------------------------------------
    header: Rectangle {
        color: Theme.surface
        implicitHeight: strip.implicitHeight + 2 * Theme.space1
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            id: strip
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.space2
            anchors.rightMargin: Theme.space2
            spacing: Theme.space1

            ListView {
                id: tabList
                objectName: "terminalTabs"
                orientation: ListView.Horizontal
                model: tabs
                spacing: Theme.space1
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                currentIndex: tabs.currentIndex
                highlightFollowsCurrentItem: false
                implicitHeight: Theme.controlHeight + 2
                Accessible.role: Accessible.PageTabList
                Accessible.name: qsTr("Terminais abertos")
                Layout.fillWidth: true
                Layout.maximumWidth: contentWidth + 1
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                delegate: TerminalTabButton {
                    id: tab
                    required property int index
                    current: root.current === session
                    onClicked: tabs.activate(index)
                    onDoubleClicked: renameDialog.ask(session)
                    onCloseRequested: root.requestClose([session], false)
                    onMenuRequested: { tabMenu.session = session; tabMenu.popup(tab, 0, tab.height) }
                    // Arrastar muda a ordem; botão do meio fecha; o direito abre o menu.
                    MouseArea {
                        anchors.fill: parent
                        anchors.rightMargin: 30
                        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                        property real startX: 0
                        onPressed: function(mouse) {
                            startX = mouse.x
                            if (mouse.button === Qt.LeftButton)
                                tabs.activate(tab.index)
                        }
                        onPositionChanged: function(mouse) {
                            if (!(pressedButtons & Qt.LeftButton) || Math.abs(mouse.x - startX) < 12)
                                return
                            var p = mapToItem(tabList.contentItem, mouse.x, 4)
                            var over = tabList.indexAt(p.x, p.y)
                            if (over >= 0 && over !== tab.index)
                                tabs.move(tab.index, over)
                        }
                        onClicked: function(mouse) {
                            if (mouse.button === Qt.MiddleButton)
                                root.requestClose([tab.session], false)
                            else if (mouse.button === Qt.RightButton)
                                tab.menuRequested()
                        }
                        onDoubleClicked: function(mouse) {
                            if (mouse.button === Qt.LeftButton)
                                renameDialog.ask(tab.session)
                        }
                    }
                }
            }
            ZIconButton {
                id: addButton
                objectName: "newTabButton"
                iconName: "plus"
                label: qsTr("Nova aba")
                onClicked: addMenu.popup(addButton, 0, addButton.height)
                Menu {
                    id: addMenu
                    MenuItem {
                        text: qsTr("Duplicar esta conexão")
                        enabled: root.current !== null
                        onTriggered: root.duplicateCurrent()
                    }
                    MenuItem { text: qsTr("Escolher outra conexão..."); onTriggered: root.newConnectionRequested() }
                    MenuItem { text: qsTr("Terminal deste computador"); onTriggered: root.openRequested(root.ssh.openLocal()) }
                }
            }
            Item { Layout.fillWidth: true }

            ZText {
                visible: tabs.recording
                text: tabs.recordingPaused ? qsTr("Gravação pausada: senha") : qsTr("Gravando macro")
                color: Theme.danger
                wrapMode: Text.NoWrap
            }
            ZButton {
                objectName: "stopRecordingButton"
                visible: tabs.recording
                text: qsTr("Parar")
                onClicked: {
                    var text = tabs.stopRecording()
                    if (text === "")
                        toast.show(qsTr("Nada foi digitado na gravação."))
                    else
                        macros.edit("", text, "")
                }
            }
            ZIconButton {
                objectName: "multiExecButton"
                iconName: "broadcast"
                checkable: true
                checked: tabs.multiExec
                enabled: tabs.count > 1
                iconColor: tabs.multiExec ? Theme.warning : Theme.text
                label: tabs.multiExec ? qsTr("Parar de digitar em vários terminais") : qsTr("Digitar em vários terminais")
                onClicked: {
                    var wanted = !tabs.multiExec
                    checked = Qt.binding(function() { return tabs.multiExec })
                    root.setMultiExec(wanted)
                }
            }
            ZIconButton {
                id: splitButton
                objectName: "splitButton"
                iconName: tabs.layout === TerminalTabs.Stacked ? "split-rows" : tabs.layout === TerminalTabs.Grid ? "grid" : "split-columns"
                label: qsTr("Dividir a janela")
                onClicked: splitMenu.popup(splitButton, 0, splitButton.height)
                Menu {
                    id: splitMenu
                    Repeater {
                        model: [qsTr("Um terminal"), qsTr("Dois, lado a lado"), qsTr("Dois, um sobre o outro"), qsTr("Quatro")]
                        MenuItem {
                            required property string modelData
                            required property int index
                            text: modelData
                            checkable: true
                            checked: tabs.layout === index
                            onTriggered: tabs.layout = index
                        }
                    }
                    MenuSeparator {}
                    MenuItem {
                        text: qsTr("Igualar os tamanhos")
                        enabled: tabs.layout !== TerminalTabs.Single
                        onTriggered: { root.splitX = 0.5; root.splitY = 0.5 }
                    }
                }
            }
            ZIconButton {
                objectName: "filesButton"
                iconName: "folder"
                checkable: true
                checked: root.sidePanel === "files"
                enabled: root.current !== null && !root.current.local && !root.current.filesOnly
                label: qsTr("Arquivos do servidor")
                onClicked: { checked = Qt.binding(function() { return root.sidePanel === "files" }); root.togglePanel("files") }
            }
            ZIconButton {
                objectName: "tunnelsButton"
                iconName: "tunnel"
                checkable: true
                checked: root.sidePanel === "tunnels"
                enabled: root.current !== null && !root.current.local
                label: qsTr("Túneis e portas")
                onClicked: { checked = Qt.binding(function() { return root.sidePanel === "tunnels" }); root.togglePanel("tunnels") }
            }
            ZIconButton {
                id: moreButton
                objectName: "terminalMenuButton"
                iconName: "menu"
                label: qsTr("Mais ações")
                onClicked: terminalMenu.popup(moreButton, 0, moreButton.height)
            }
        }
    }

    // --- Conteúdo ------------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            objectName: "multiExecBanner"
            visible: tabs.multiExec
            color: Theme.warningSurface
            border.color: Theme.warning
            implicitHeight: bannerRow.implicitHeight + 2 * Theme.space2
            Accessible.role: Accessible.AlertMessage
            Accessible.name: bannerText.text
            Layout.fillWidth: true
            RowLayout {
                id: bannerRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: Theme.space3
                spacing: Theme.space2
                ZIcon { name: "broadcast"; color: Theme.warning }
                ZText {
                    id: bannerText
                    text: tabs.participants === 1 ? qsTr("Digitando em 1 terminal") : qsTr("Digitando em %1 terminais").arg(tabs.participants)
                    font.weight: Font.DemiBold
                    wrapMode: Text.NoWrap
                }
                // Cada terminal sai (ou volta) com um clique.
                Flow {
                    spacing: Theme.space1
                    Layout.fillWidth: true
                    Repeater {
                        model: tabs
                        ZButton {
                            required property TerminalSession session
                            visible: !session.filesOnly
                            text: session.name
                            iconName: session.participating ? "check" : "plus"
                            kind: session.participating ? "secondary" : "subtle"
                            focusPolicy: Qt.TabFocus
                            Accessible.name: session.participating ? qsTr("Retirar %1").arg(session.name) : qsTr("Incluir %1").arg(session.name)
                            onClicked: root.setParticipating(session, !session.participating)
                        }
                    }
                }
                ZButton { text: qsTr("Parar"); focusPolicy: Qt.TabFocus; onClicked: root.setMultiExec(false) }
            }
        }

        RowLayout {
            spacing: 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Painel lateral: um por sessão, criado quando é pedido, para
            // guardar a pasta e a escolha de cada aba.
            Rectangle {
                id: side
                visible: root.sidePanel !== "" && root.current !== null && !root.current.local
                         && !(root.sidePanel === "files" && root.current.filesOnly)
                color: Theme.background
                Layout.preferredWidth: Math.min(root.sideWidth, root.width * 0.6)
                Layout.fillHeight: true
                Repeater {
                    model: tabs
                    Item {
                        id: holder
                        required property TerminalSession session
                        readonly property bool shown: side.visible && root.current === session
                        anchors.fill: parent
                        visible: shown
                        Loader {
                            property bool used: false
                            readonly property bool wanted: holder.shown && root.sidePanel === "files"
                            onWantedChanged: if (wanted) used = true
                            Component.onCompleted: if (wanted) used = true
                            anchors.fill: parent
                            active: used && !holder.session.filesOnly
                            visible: root.sidePanel === "files"
                            sourceComponent: FilesPanel { session: holder.session }
                        }
                        Loader {
                            anchors.fill: parent
                            active: holder.shown && root.sidePanel === "tunnels"
                            visible: active
                            sourceComponent: TunnelsPanel {
                                session: holder.session
                                onManageRequested: root.manageTunnelsRequested()
                            }
                        }
                    }
                }
            }
            Rectangle {
                visible: side.visible
                implicitWidth: 5
                color: sideGrip.containsMouse || sideGrip.pressed ? Theme.accent : Theme.border
                Layout.fillHeight: true
                MouseArea {
                    id: sideGrip
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.SplitHCursor
                    preventStealing: true
                    onPositionChanged: function(mouse) {
                        if (pressed)
                            root.sideWidth = Math.max(220, Math.min(root.width * 0.6, mapToItem(root.contentItem, mouse.x, 0).x))
                    }
                }
            }

            // Os terminais. Cada sessão tem o seu item desde que abre; a
            // divisão só muda a posição, e nada se perde ao trocar de aba.
            Item {
                id: area
                objectName: "terminalArea"
                readonly property int gap: 5
                readonly property bool columns: tabs.layout === TerminalTabs.SideBySide || tabs.layout === TerminalTabs.Grid
                readonly property bool lines: tabs.layout === TerminalTabs.Stacked || tabs.layout === TerminalTabs.Grid
                readonly property real firstWidth: columns ? Math.round((width - gap) * root.splitX) : width
                readonly property real firstHeight: lines ? Math.round((height - gap) * root.splitY) : height
                function rectOf(pane) {
                    var right = columns && pane % 2 === 1
                    var below = tabs.layout === TerminalTabs.Stacked ? pane === 1 : tabs.layout === TerminalTabs.Grid && pane >= 2
                    return Qt.rect(right ? firstWidth + gap : 0, below ? firstHeight + gap : 0,
                                   right ? width - firstWidth - gap : firstWidth,
                                   below ? height - firstHeight - gap : firstHeight)
                }
                clip: true
                Layout.fillWidth: true
                Layout.fillHeight: true

                Repeater {
                    id: paneList
                    model: tabs
                    TerminalPane {
                        id: pane
                        readonly property int slot: tabs.panes.indexOf(session)
                        readonly property rect place: area.rectOf(Math.max(0, slot))
                        x: place.x
                        y: place.y
                        width: place.width
                        height: place.height
                        visible: slot >= 0
                        current: root.current === session
                        split: tabs.layout !== TerminalTabs.Single
                        multiExec: tabs.multiExec
                        onFocusGained: if (slot >= 0) tabs.focusedPane = slot
                        onContextMenuRequested: function(x, y) { terminalMenu.popup(pane, x, y) }
                        onPathActivated: function(path) {
                            root.sidePanel = "files"
                            session.files.reveal(path)
                        }
                        onParticipationRequested: function(on) { root.setParticipating(session, on) }
                        Connections {
                            target: pane.session
                            function onClosedForGood() { root.sessionClosed(pane.session) }
                            function onPasteConfirmation(info) { pasteDialog.ask(pane.session, info) }
                            function onPersistentChoices(list) { persistentDialog.enqueue(pane.session, list) }
                            function onShellIntegrationOffered(shell, command) { integrationDialog.ask(pane.session, shell, command) }
                            function onTunnelFailed(message) { toast.show(message) }
                        }
                    }
                }
                // Lugares ainda sem terminal.
                Repeater {
                    model: tabs.panes.length
                    Rectangle {
                        required property int index
                        readonly property rect place: area.rectOf(index)
                        visible: !tabs.panes[index]
                        x: place.x
                        y: place.y
                        width: place.width
                        height: place.height
                        color: Theme.background
                        border.color: tabs.focusedPane === index ? Theme.accent : Theme.border
                        MouseArea { anchors.fill: parent; onClicked: tabs.focusedPane = index }
                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 2 * Theme.space4)
                            spacing: Theme.space2
                            ZText {
                                text: qsTr("Abra outro terminal para usar este espaço.")
                                muted: true
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                            }
                            ZButton {
                                text: qsTr("Duplicar esta conexão")
                                iconName: "plus"
                                Layout.alignment: Qt.AlignHCenter
                                onClicked: { tabs.focusedPane = index; root.duplicateFrom(index) }
                            }
                        }
                    }
                }
                // Divisórias ajustáveis (ABA-04).
                Rectangle {
                    visible: area.columns
                    x: area.firstWidth
                    width: area.gap
                    height: area.height
                    color: gripX.containsMouse || gripX.pressed ? Theme.accent : Theme.border
                    MouseArea {
                        id: gripX
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: Qt.SplitHCursor
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                root.splitX = Math.max(0.15, Math.min(0.85, mapToItem(area, mouse.x, 0).x / area.width))
                        }
                        onDoubleClicked: root.splitX = 0.5
                    }
                }
                Rectangle {
                    visible: area.lines
                    y: area.firstHeight
                    width: area.width
                    height: area.gap
                    color: gripY.containsMouse || gripY.pressed ? Theme.accent : Theme.border
                    MouseArea {
                        id: gripY
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: Qt.SplitVCursor
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                root.splitY = Math.max(0.15, Math.min(0.85, mapToItem(area, 0, mouse.y).y / area.height))
                        }
                        onDoubleClicked: root.splitY = 0.5
                    }
                }
            }
        }

        // Monitor do servidor (MON-01).
        Rectangle {
            id: monitorBar
            objectName: "monitorBar"
            readonly property var m: root.current !== null ? root.current.monitor : ({})
            visible: root.current !== null && root.current.monitorEnabled && root.current.active
            color: Theme.surface
            implicitHeight: monitorRow.implicitHeight + 2 * Theme.space1
            Layout.fillWidth: true
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Flow {
                id: monitorRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Theme.space3
                anchors.rightMargin: Theme.space3
                spacing: Theme.space5
                Repeater {
                    model: {
                        var m = monitorBar.m
                        if (m.available === false)
                            return [qsTr("Este servidor não informa o uso de CPU e memória.")]
                        if (m.memoryText === undefined)
                            return [qsTr("Medindo o servidor...")]
                        var out = []
                        if (m.cpu !== undefined)
                            out.push(qsTr("CPU %1%").arg(Math.round(m.cpu)))
                        out.push(qsTr("Memória %1% (%2)").arg(Math.round(m.memory)).arg(m.memoryText))
                        out.push(qsTr("Disco / %1% (%2)").arg(Math.round(m.disk)).arg(m.diskText))
                        if (m.received !== undefined)
                            out.push(qsTr("Rede ↓ %1 ↑ %2").arg(m.received).arg(m.sent))
                        out.push(qsTr("Usuários: %1").arg(m.users))
                        out.push(qsTr("Ligado há %1").arg(m.uptime))
                        return out
                    }
                    ZText {
                        required property string modelData
                        text: modelData
                        role: "caption"
                        wrapMode: Text.NoWrap
                    }
                }
            }
        }
    }
    function duplicateFrom(pane) {
        var list = tabs.sessions()
        if (list.length > 0)
            openRequested(ssh.duplicate(list[list.length - 1]))
    }

    // --- Menus ------------------------------------------------------------------------
    Menu {
        id: tabMenu
        property TerminalSession session: null
        readonly property int row: session !== null ? tabs.indexOf(session) : -1
        MenuItem { text: qsTr("Renomear..."); onTriggered: renameDialog.ask(tabMenu.session) }
        MenuItem { text: qsTr("Duplicar"); onTriggered: root.openRequested(root.ssh.duplicate(tabMenu.session)) }
        MenuItem {
            text: qsTr("Mover para a esquerda")
            enabled: tabMenu.row > 0
            onTriggered: tabs.move(tabMenu.row, tabMenu.row - 1)
        }
        MenuItem {
            text: qsTr("Mover para a direita")
            enabled: tabMenu.row >= 0 && tabMenu.row < tabs.count - 1
            onTriggered: tabs.move(tabMenu.row, tabMenu.row + 1)
        }
        MenuItem {
            objectName: "detachTab"
            text: qsTr("Separar em outra janela")
            enabled: tabs.count > 1
            onTriggered: root.detachRequested(tabMenu.session)
        }
        MenuItem {
            text: qsTr("Juntar à outra janela")
            enabled: root.otherWindows > 0
            onTriggered: root.joinRequested(tabMenu.session)
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Fechar"); onTriggered: root.requestClose([tabMenu.session], false) }
        MenuItem {
            text: qsTr("Fechar as outras")
            enabled: tabs.count > 1
            onTriggered: root.requestClose(tabs.sessions().filter(function(s) { return s !== tabMenu.session }), false)
        }
    }

    Menu {
        id: terminalMenu
        readonly property bool terminal: root.current !== null && !root.current.filesOnly
        readonly property var view: root.current !== null && root.paneOf(root.current) !== null ? root.paneOf(root.current).terminal : null
        onClosed: Qt.callLater(root.focusCurrent)
        MenuItem { text: qsTr("Copiar"); enabled: terminalMenu.terminal && terminalMenu.view !== null && terminalMenu.view.hasSelection; onTriggered: terminalMenu.view.copy() }
        MenuItem { text: qsTr("Colar"); enabled: terminalMenu.terminal && root.current.active; onTriggered: root.current.pasteClipboard() }
        MenuItem { text: qsTr("Selecionar tudo"); enabled: terminalMenu.terminal; onTriggered: terminalMenu.view.selectAll() }
        MenuItem { text: qsTr("Buscar..."); enabled: terminalMenu.terminal; onTriggered: root.paneOf(root.current).openSearch() }
        MenuSeparator {}
        MenuItem { text: qsTr("Comandos salvos..."); enabled: terminalMenu.terminal; onTriggered: palette.start(false) }
        MenuItem {
            text: tabs.recording ? qsTr("Parar de gravar a macro") : qsTr("Gravar macro")
            enabled: terminalMenu.terminal
            onTriggered: {
                if (!tabs.recording) {
                    tabs.startRecording()
                    return
                }
                var text = tabs.stopRecording()
                if (text !== "")
                    macros.edit("", text, "")
            }
        }
        MenuItem { text: qsTr("Macros..."); onTriggered: macros.open() }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Avisar quando um comando terminar")
            enabled: terminalMenu.terminal && root.current.active && !root.current.shellIntegration
            onTriggered: root.current.offerShellIntegration()
        }
        MenuItem {
            text: qsTr("Mostrar o uso do servidor")
            checkable: true
            enabled: root.current !== null && !root.current.local
            checked: root.current !== null && root.current.monitorEnabled
            onTriggered: root.current.monitorEnabled = checked
        }
        MenuItem {
            objectName: "logMenuItem"
            text: root.current !== null && root.current.logging ? qsTr("Parar de gravar a saída") : qsTr("Gravar a saída em arquivo")
            enabled: terminalMenu.terminal
            onTriggered: {
                if (root.current.logging) {
                    root.current.stopLogging()
                } else if (root.current.startLogging()) {
                    toast.show(qsTr("Gravando a saída em %1").arg(root.current.logFile))
                } else {
                    toast.show(qsTr("Não foi possível criar o arquivo de gravação."))
                }
            }
        }
        MenuItem { text: qsTr("Salvar o texto..."); enabled: terminalMenu.terminal; onTriggered: saveTextDialog.open() }
        MenuItem { text: qsTr("Limpar o histórico"); enabled: terminalMenu.terminal; onTriggered: root.current.clearScrollback() }
        MenuItem { text: qsTr("Restaurar o terminal"); enabled: terminalMenu.terminal; onTriggered: root.current.resetTerminal() }
        MenuSeparator {}
        MenuItem { text: root.visibility === Window.FullScreen ? qsTr("Sair da tela inteira") : qsTr("Tela inteira"); onTriggered: root.toggleFullscreen() }
    }

    // --- Atalhos --------------------------------------------------------------------------
    readonly property bool tabKeys: !focusInPopup && current !== null
    readonly property bool terminalKeys: tabKeys && !current.filesOnly
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.copy() }
    Shortcut { sequence: "Ctrl+Shift+V"; enabled: root.terminalKeys; onActivated: root.current.pasteClipboard() }
    Shortcut { sequence: "Ctrl+Shift+F"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).openSearch() }
    Shortcut { sequence: "Ctrl+Shift+P"; enabled: root.terminalKeys; onActivated: palette.start(false) }
    Shortcut { sequence: "Ctrl+Shift+T"; enabled: root.tabKeys; onActivated: root.duplicateCurrent() }
    Shortcut { sequence: "Ctrl+Shift+W"; enabled: root.tabKeys; onActivated: root.requestClose([root.current], false) }
    Shortcut { sequence: "Ctrl+Tab"; enabled: root.tabKeys; onActivated: tabs.activateNext(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+Shift+Backtab"]; enabled: root.tabKeys; onActivated: tabs.activateNext(-1) }
    Shortcut { sequence: "Ctrl+Shift+Up"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.jumpToCommand(false) }
    Shortcut { sequence: "Ctrl+Shift+Down"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.jumpToCommand(true) }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: root.terminalKeys && !root.current.local; onActivated: root.togglePanel("files") }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.zoom(1) }
    Shortcut { sequence: "Ctrl+-"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.zoom(-1) }
    Shortcut { sequence: "Ctrl+0"; enabled: root.terminalKeys; onActivated: root.paneOf(root.current).terminal.zoom(0) }
    Shortcut { sequence: "F11"; onActivated: root.toggleFullscreen() }
    // Macros com atalho (ABA-07).
    Instantiator {
        model: root.ssh.macros.filter(function(m) { return m.shortcut !== "" })
        delegate: Shortcut {
            required property var modelData
            sequence: modelData.shortcut
            enabled: root.terminalKeys
            onActivated: root.playMacro(modelData.text)
        }
    }
    function playMacro(text) {
        var production = tabs.multiExec && current.participating ? tabs.productionNames()
                                                                  : current.production ? [current.name] : []
        if (production.length > 0)
            productionDialog.ask(production, function() { tabs.playMacro(text) })
        else
            tabs.playMacro(text)
    }

    // --- Diálogos ----------------------------------------------------------------------------
    SshPromptDialog { link: tabs.promptLink; onClosed: Qt.callLater(root.focusCurrent) }
    CommandPalette {
        id: palette
        onPicked: function(text) { if (root.current !== null) root.current.insertText(text) }
        onClosed: Qt.callLater(root.focusCurrent)
    }
    MacrosDialog {
        id: macros
        canPlay: root.current !== null && root.current.active && !root.current.filesOnly
        onPlayRequested: function(text) { root.playMacro(text) }
        onClosed: Qt.callLater(root.focusCurrent)
    }
    ZToast { id: toast; parent: Overlay.overlay }

    ZDialog {
        id: closeDialog
        objectName: "closeSessionsDialog"
        property var sessions: []
        property var alive: []
        property bool kept: false
        property bool wholeWindow: false
        title: alive.length === 1 ? qsTr("Encerrar %1?").arg(alive[0] ? alive[0].name : "") : qsTr("Encerrar %1 sessões?").arg(alive.length)
        iconName: "power"
        tone: "warning"
        subtitle: kept ? qsTr("Uma sessão mantida no servidor pode continuar rodando para você voltar a ela depois.")
                       : qsTr("Os programas que estiverem rodando nelas serão encerrados.")
        onClosed: { sessions = []; alive = []; Qt.callLater(root.focusCurrent) }
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space1
            Repeater {
                model: closeDialog.alive
                ZText {
                    required property var modelData
                    readonly property int moving: modelData ? modelData.files.transfers.activeCount : 0
                    text: !modelData ? "" : "• " + modelData.name + (modelData.name !== modelData.server ? " (" + modelData.server + ")" : "")
                          + (modelData.persistent ? " · " + qsTr("mantida no servidor") : "")
                          + (moving > 0 ? " · " + qsTr("transferindo %1 arquivos").arg(moving) : "")
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                }
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: closeDialog.close() }
            ZButton {
                objectName: "keepOnServer"
                visible: closeDialog.kept
                text: qsTr("Deixar rodando")
                kind: "primary"
                onClicked: closeDialog.finish(false)
            }
            ZButton {
                objectName: "confirmCloseSessions"
                text: closeDialog.kept ? qsTr("Encerrar no servidor") : qsTr("Encerrar")
                kind: closeDialog.kept ? "danger" : "primary"
                onClicked: closeDialog.finish(true)
            }
        }
        function finish(end) {
            var list = sessions
            var whole = wholeWindow
            close()
            root.closeNow(list, end, whole)
        }
    }

    ZDialog {
        id: productionDialog
        objectName: "productionDialog"
        property var names: []
        property var action: null
        function ask(list, then) {
            names = list
            action = then
            open()
        }
        title: names.length === 1 ? qsTr("Digitar em %1, que é de produção?").arg(names[0] || "") : qsTr("Digitar em servidores de produção?")
        iconName: "alert"
        tone: "danger"
        subtitle: qsTr("O que você digitar será executado também em: %1.").arg(names.join(", "))
        onClosed: { action = null; Qt.callLater(root.focusCurrent) }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: productionDialog.close() }
            ZButton {
                objectName: "confirmProduction"
                text: qsTr("Digitar em produção")
                kind: "danger"
                onClicked: { var then = productionDialog.action; productionDialog.close(); then() }
            }
        }
    }

    ZDialog {
        id: pasteDialog
        objectName: "pasteDialog"
        property TerminalSession session: null
        property var info: ({})
        property bool answered: false
        readonly property int servers: info.servers || 1
        readonly property int lines: info.lines || 1
        readonly property string target: info.names && info.names.length > 0 ? info.names.join(", ") : (session ? session.name : "")
        function ask(from, data) {
            if (visible)
                answer(false)
            session = from
            info = data
            answered = false
            open()
        }
        function answer(yes) {
            if (answered)
                return
            answered = true
            if (session !== null)
                session.confirmPaste(yes)
            close()
        }
        onClosed: { answer(false); info = ({}); Qt.callLater(root.focusCurrent) }
        width: Math.min(620, parent ? parent.width - 2 * Theme.space4 : 620)
        title: lines > 1 ? qsTr("Colar %1 linhas?").arg(lines) : qsTr("Colar este texto?")
        iconName: info.production === true ? "alert" : "copy"
        tone: info.production === true ? "danger" : "warning"
        subtitle: (info.production === true ? qsTr("Servidor de produção: %1.").arg(target)
                 : servers > 1 ? qsTr("Vai para %1 servidores: %2.").arg(servers).arg(target)
                               : qsTr("Vai para %1.").arg(target))
                  + (lines > 1 || (info.text || "").endsWith("\n") ? " " + qsTr("Cada linha pode ser executada na hora.") : "")
        ColumnLayout {
            width: parent ? parent.width : 560
            spacing: Theme.space2
            ZBanner {
                visible: pasteDialog.info.changed === true
                tone: "warning"
                text: qsTr("O texto copiado tinha caracteres invisíveis de controle. O Zenor os retirou: confira abaixo o que será enviado.")
                Layout.fillWidth: true
            }
            ScrollView {
                clip: true
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(260, pasteText.implicitHeight)
                TextArea {
                    id: pasteText
                    objectName: "pasteText"
                    readOnly: true
                    text: pasteDialog.info.text || ""
                    textFormat: TextEdit.PlainText
                    color: Theme.text
                    font.family: Theme.fontMono
                    font.pointSize: Theme.fontBody
                    wrapMode: TextEdit.NoWrap
                    Accessible.name: qsTr("Texto a colar")
                    background: Rectangle { radius: Theme.radius; color: Theme.surfaceAlt }
                }
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: pasteDialog.close() }
            ZButton {
                objectName: "confirmPaste"
                text: qsTr("Colar")
                kind: pasteDialog.info.production === true ? "danger" : "primary"
                onClicked: pasteDialog.answer(true)
            }
        }
    }

    ZDialog {
        id: persistentDialog
        objectName: "persistentDialog"
        property var queue: []
        property TerminalSession session: null
        property var choices: []
        property bool answered: false
        function enqueue(from, list) {
            queue = queue.concat([{ session: from, list: list }])
            if (!visible)
                next()
        }
        function next() {
            if (queue.length === 0)
                return
            session = queue[0].session
            choices = queue[0].list
            queue = queue.slice(1)
            answered = false
            open()
        }
        function choose(id) {
            answered = true
            if (session !== null)
                session.choosePersistent(id)
            close()
        }
        onClosed: {
            // Fechar sem escolher começa uma sessão nova: nada se perde.
            if (!answered && session !== null)
                session.choosePersistent("")
            Qt.callLater(next)
            Qt.callLater(root.focusCurrent)
        }
        title: qsTr("Voltar a uma sessão que ficou rodando?")
        iconName: "terminal"
        subtitle: session !== null ? session.name : ""
        ColumnLayout {
            width: parent ? parent.width : 400
            spacing: Theme.space1
            Repeater {
                model: persistentDialog.choices
                ZListRow {
                    required property var modelData
                    iconName: "terminal"
                    title: modelData.command
                    subtitle: modelData.attached ? qsTr("Desde %1 · aberta em outra janela").arg(modelData.started)
                                                 : qsTr("Desde %1").arg(modelData.started)
                    Layout.fillWidth: true
                    onClicked: persistentDialog.choose(modelData.id)
                }
            }
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Começar uma nova"); onClicked: persistentDialog.choose("") }
        }
    }

    ZDialog {
        id: integrationDialog
        objectName: "integrationDialog"
        property TerminalSession session: null
        property string shell: ""
        property string command: ""
        function ask(from, name, text) {
            session = from
            shell = name
            command = text
            open()
        }
        title: command !== "" ? qsTr("Ativar os avisos nesta sessão?") : qsTr("Os avisos não funcionam com este shell")
        iconName: "info"
        subtitle: command !== ""
                  ? qsTr("O Zenor vai enviar este comando ao terminal. Ele informa a pasta atual e quando cada comando começa e termina. Nada é gravado no servidor.")
                  : qsTr("O shell do servidor é \"%1\". Os avisos funcionam com bash, zsh e fish.").arg(shell)
        onClosed: Qt.callLater(root.focusCurrent)
        ZCard {
            visible: integrationDialog.command !== ""
            width: parent ? parent.width : 400
            padding: Theme.space3
            color: Theme.surfaceAlt
            ZText {
                text: integrationDialog.command
                textFormat: Text.PlainText
                font.family: Theme.fontMono
                role: "caption"
                wrapMode: Text.WrapAnywhere
                Layout.fillWidth: true
            }
        }
        footer: ZDialogFooter {
            ZButton { text: integrationDialog.command !== "" ? qsTr("Cancelar") : qsTr("Fechar"); onClicked: integrationDialog.close() }
            ZButton {
                objectName: "confirmIntegration"
                visible: integrationDialog.command !== ""
                text: qsTr("Enviar e ativar")
                kind: "primary"
                onClicked: {
                    integrationDialog.close()
                    if (integrationDialog.session !== null)
                        integrationDialog.session.enableShellIntegration(integrationDialog.shell)
                }
            }
        }
    }

    ZDialog {
        id: renameDialog
        property TerminalSession session: null
        function ask(which) {
            session = which
            renameField.text = which.name
            open()
            renameField.field.selectAll()
            renameField.field.forceActiveFocus()
        }
        title: qsTr("Renomear a aba")
        onClosed: Qt.callLater(root.focusCurrent)
        ZTextField {
            id: renameField
            width: parent ? parent.width : 400
            label: qsTr("Nome")
            helpText: qsTr("Vazio volta ao nome da conexão.")
            onAccepted: renameDialog.accept()
        }
        footer: ZDialogFooter {
            ZButton { text: qsTr("Cancelar"); onClicked: renameDialog.reject() }
            ZButton { text: qsTr("Renomear"); kind: "primary"; onClicked: renameDialog.accept() }
        }
        onAccepted: if (session !== null) session.name = renameField.text.trim()
    }

    FileDialog {
        id: saveTextDialog
        title: qsTr("Salvar o texto do terminal")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "txt"
        nameFilters: [qsTr("Texto (*.txt)")]
        onAccepted: {
            var problem = root.current !== null ? root.current.saveText(selectedFile) : ""
            toast.show(problem !== "" ? problem : qsTr("Texto salvo."))
        }
    }
}
