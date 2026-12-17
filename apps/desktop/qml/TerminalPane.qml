import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Um terminal dentro da janela (PRD SSH, 7.2, 7.3): a borda com a cor da
// conexão, a marca de produção, a busca, os avisos e o que fazer quando a
// sessão cai ou termina.
Item {
    id: root
    required property TerminalSession session
    property bool current: false
    property bool split: false        // mostra o nome: há outros terminais à vista
    property bool multiExec: false
    readonly property bool receiving: multiExec && session.participating
    property alias terminal: view
    property alias searching: searchBar.visible
    signal contextMenuRequested(real x, real y)
    signal pathActivated(string path)
    signal focusGained()
    signal participationRequested(bool on)
    signal saveConnectionRequested()

    function focusTerminal() {
        if (session.filesOnly)
            files.item.forceActiveFocus()
        else
            view.forceActiveFocus()
    }
    function openSearch() {
        searchBar.visible = true
        searchField.field.selectAll()
        searchField.field.forceActiveFocus()
    }
    function closeSearch() {
        searchBar.visible = false
        view.endSearch()
        focusTerminal()
    }

    readonly property bool marked: session.production || session.color !== "" || receiving
    readonly property color markColor: receiving ? Theme.warning : session.production ? Theme.danger : session.color

    Rectangle {
        anchors.fill: parent
        color: root.session.filesOnly ? Theme.background : view.backgroundColor
        border.width: root.marked ? (root.receiving ? 3 : 2) : root.split ? 1 : 0
        border.color: root.marked ? root.markColor : root.current ? Theme.accent : Theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: root.marked ? (root.receiving ? 3 : 2) : root.split ? 1 : 0
        spacing: 0

        // Nome e marcas: sempre que houver mais de um terminal à vista, ou
        // algo que a pessoa precisa saber antes de digitar.
        Rectangle {
            visible: root.split || root.session.production || root.session.legacyAlgorithms || root.multiExec
            color: root.receiving ? Theme.warningSurface : root.session.production ? Theme.dangerSurface : Theme.surfaceAlt
            implicitHeight: titleRow.implicitHeight + Theme.space1
            Layout.fillWidth: true
            RowLayout {
                id: titleRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Theme.space2
                anchors.rightMargin: Theme.space1
                spacing: Theme.space2
                ZText {
                    visible: root.session.production
                    text: qsTr("Produção")
                    color: Theme.danger
                    font.weight: Font.DemiBold
                    wrapMode: Text.NoWrap
                }
                ZText {
                    text: root.session.name
                    elide: Text.ElideRight
                    wrapMode: Text.NoWrap
                    font.weight: root.current ? Font.DemiBold : Font.Normal
                    Layout.fillWidth: true
                }
                ZIcon { visible: root.session.legacyAlgorithms; name: "alert"; size: Theme.iconSmall; color: Theme.warning }
                ZText {
                    visible: root.session.legacyAlgorithms
                    text: qsTr("Algoritmos antigos, menos seguros")
                    role: "caption"
                    color: Theme.warning
                    wrapMode: Text.NoWrap
                }
                ZCheckBox {
                    visible: root.multiExec && !root.session.filesOnly
                    text: qsTr("Recebe o que eu digitar")
                    focusPolicy: Qt.NoFocus
                    checked: root.session.participating
                    onToggled: {
                        var wanted = checked
                        checked = Qt.binding(function() { return root.session.participating })
                        root.participationRequested(wanted)
                    }
                }
            }
        }

        // Busca no histórico (TER-07).
        Rectangle {
            id: searchBar
            objectName: "terminalSearch"
            visible: false
            color: Theme.surface
            implicitHeight: searchRow.implicitHeight + 2 * Theme.space2
            Layout.fillWidth: true
            function find(backwards, fresh) {
                view.search(searchField.text, matchCase.checked, regex.checked, backwards, fresh)
            }
            RowLayout {
                id: searchRow
                anchors.fill: parent
                anchors.margins: Theme.space2
                spacing: Theme.space2
                ZTextField {
                    id: searchField
                    objectName: "terminalSearchField"
                    placeholderText: qsTr("Buscar no terminal")
                    Layout.fillWidth: true
                    Layout.maximumWidth: 360
                    onTextEdited: searchBar.find(true, true)
                    onAccepted: searchBar.find(true, false)
                    onKeyPressed: function(event) {
                        if (event.key === Qt.Key_Escape) {
                            root.closeSearch()
                            event.accepted = true
                        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && event.modifiers & Qt.ShiftModifier) {
                            searchBar.find(false, false)
                            event.accepted = true
                        }
                    }
                }
                ZIconButton {
                    iconName: "chevron-down"
                    rotation: 180
                    label: qsTr("Anterior (Enter)")
                    onClicked: searchBar.find(true, false)
                }
                ZIconButton {
                    iconName: "chevron-down"
                    label: qsTr("Próxima (Shift+Enter)")
                    onClicked: searchBar.find(false, false)
                }
                ZCheckBox {
                    id: matchCase
                    text: qsTr("Maiúsculas")
                    onToggled: searchBar.find(true, true)
                }
                ZCheckBox {
                    id: regex
                    text: qsTr("Expressão regular")
                    onToggled: searchBar.find(true, true)
                }
                ZText {
                    text: view.searchState === "missing" ? qsTr("Não encontrado")
                        : view.searchState === "invalid" ? qsTr("Expressão inválida")
                        : view.searchState === "searching" ? qsTr("Buscando...") : ""
                    color: view.searchState === "searching" ? Theme.textMuted : Theme.danger
                    wrapMode: Text.NoWrap
                    Layout.fillWidth: true
                }
                ZIconButton {
                    iconName: "close"
                    label: qsTr("Fechar a busca")
                    onClicked: root.closeSearch()
                }
            }
        }

        ZBanner {
            id: x11Banner
            property string dismissed: ""
            visible: root.session.x11Notice !== "" && dismissed !== root.session.x11Notice
            tone: "warning"
            text: root.session.x11Notice
            actionText: qsTr("Entendi")
            onActionTriggered: dismissed = root.session.x11Notice
            Layout.fillWidth: true
            Layout.margins: Theme.space1
        }
        ZBanner {
            property bool dismissed: false
            visible: root.session.persistentNotice !== "" && !dismissed
            tone: "info"
            text: root.session.persistentNotice
            actionText: qsTr("Entendi")
            onActionTriggered: dismissed = true
            Layout.fillWidth: true
            Layout.margins: Theme.space1
        }

        Item {
            visible: !root.session.filesOnly
            Layout.fillWidth: true
            Layout.fillHeight: true
            TerminalItem {
                id: view
                objectName: "terminalItem"
                anchors.fill: parent
                anchors.rightMargin: bar.visible ? bar.width : 0
                session: root.session
                darkTheme: Theme.dark
                Accessible.role: Accessible.Terminal
                Accessible.name: qsTr("Terminal de %1").arg(root.session.name)
                Accessible.description: accessibleText
                Accessible.focusable: true
                onActiveFocusChanged: if (activeFocus) root.focusGained()
                onContextMenuRequested: function(x, y) {
                    var p = view.mapToItem(root, x, y)
                    root.contextMenuRequested(p.x, p.y)
                }
                onPathActivated: function(path) { root.pathActivated(path) }
                // Destino do endereço sob o mouse, antes de abrir (TER-12).
                Rectangle {
                    visible: view.hoveredLink !== ""
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    color: Theme.surface
                    border.color: Theme.borderStrong
                    radius: Theme.radius
                    width: Math.min(implicitWidth, parent.width)
                    implicitWidth: linkText.implicitWidth + 2 * Theme.space2
                    implicitHeight: linkText.implicitHeight + Theme.space2
                    Label {
                        id: linkText
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, parent.parent.width - 2 * Theme.space2)
                        text: view.hoveredLink
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font.pointSize: Theme.fontCaption
                    }
                }
                ZButton {
                    visible: !view.atBottom
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: Theme.space2
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Ir para o fim")
                    iconName: "chevron-down"
                    onClicked: view.scrollToBottom()
                }
            }
            ScrollBar {
                id: bar
                orientation: Qt.Vertical
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                visible: size < 1
                policy: ScrollBar.AlwaysOn
                // Só quem arrasta a barra move o terminal; a saída move a barra.
                property bool following: false
                Component.onCompleted: follow()
                function follow() {
                    if (following)
                        return
                    following = true
                    // Juntos e nesta ordem: ligados à parte, um reajustava o
                    // outro enquanto a saída corria.
                    size = view.scrollSize
                    position = view.scrollPosition
                    following = false
                }
                onPositionChanged: if (pressed && !following) view.scrollPosition = position
                Connections {
                    target: view
                    function onScrollChanged() { if (!bar.pressed) bar.follow() }
                }
            }
        }
        Loader {
            id: files
            active: root.session.filesOnly
            visible: active
            sourceComponent: FilesPanel { session: root.session }
            Layout.fillWidth: true
            Layout.fillHeight: true
        }

        // Conectando, caiu ou terminou (SSH-11, SSH-12).
        Rectangle {
            objectName: "sessionStatus"
            visible: root.session.status !== "active"
            color: Theme.surface
            implicitHeight: statusColumn.implicitHeight + 2 * Theme.space3
            Layout.fillWidth: true
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            ColumnLayout {
                id: statusColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: Theme.space3
                spacing: Theme.space2
                RowLayout {
                    spacing: Theme.space2
                    Layout.fillWidth: true
                    BusyIndicator {
                        visible: root.session.status === "connecting"
                        running: visible
                        implicitWidth: 24
                        implicitHeight: 24
                    }
                    ZIcon {
                        visible: root.session.status !== "connecting"
                        name: root.session.status === "lost" ? "alert" : "info"
                        color: root.session.status === "lost" ? Theme.danger : Theme.textMuted
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        ZText { text: root.session.statusText; font.weight: Font.Medium; Layout.fillWidth: true }
                        ZText {
                            readonly property string countdown: root.session.reconnectIn >= 0
                                ? qsTr("Nova tentativa em %1 s.").arg(root.session.reconnectIn) : ""
                            readonly property string advice: root.session.status === "lost" ? root.session.link.errorAdvice : ""
                            visible: text !== ""
                            text: [advice, countdown].filter(function(t) { return t !== "" }).join(" ")
                            role: "caption"
                            muted: true
                            Layout.fillWidth: true
                        }
                    }
                    ZButton {
                        visible: root.session.status === "lost"
                        focusPolicy: Qt.TabFocus
                        text: qsTr("Copiar detalhes")
                        kind: "subtle"
                        onClicked: AppController.copyToClipboard(root.session.link.errorReport())
                    }
                    ZButton {
                        visible: root.session.reconnectIn >= 0
                        focusPolicy: Qt.TabFocus
                        text: qsTr("Parar de tentar")
                        onClicked: root.session.cancelReconnect()
                    }
                    ZButton {
                        objectName: "reconnectButton"
                        visible: root.session.status === "lost" || root.session.status === "ended"
                        focusPolicy: Qt.TabFocus
                        text: root.session.local ? qsTr("Abrir de novo") : qsTr("Reconectar")
                        kind: "primary"
                        iconName: "refresh"
                        onClicked: root.session.reconnect()
                    }
                }
                ZText {
                    visible: root.session.status === "lost" && root.session.link.errorDetail !== ""
                    text: qsTr("Detalhes técnicos: %1").arg(root.session.link.errorDetail)
                    textFormat: Text.PlainText
                    role: "caption"
                    muted: true
                    Layout.fillWidth: true
                }
            }
        }
    }
}
