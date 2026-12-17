import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Lista de conexões da tela inicial (PRD do redesenho, INI-02, INI-04,
// INI-05): favoritas (por grupo) e recentes, com indicadores de gateway,
// senha salva e última falha. Clique edita, duplo clique conecta; menu de
// contexto com as demais ações. Mais de 8 conexões: grupos recolhíveis.
ListView {
    id: root
    objectName: "connectionList"
    signal editRequested(int row)
    signal connectRequested(int row, bool otherUser)
    signal exportRequested(int row)
    signal renameRequested(int row, string name)
    signal removeRequested(int row)
    signal openGroupRequested(string group)      // ABA-08
    signal runInGroupRequested(string group)     // ABA-10

    readonly property bool collapsible: AppController.connections.totalCount > 8
    property var collapsed: ({})

    model: AppController.connections
    clip: true
    spacing: 2
    boundsBehavior: Flickable.StopAtBounds
    keyNavigationEnabled: true
    activeFocusOnTab: true
    currentIndex: -1
    ScrollBar.vertical: ScrollBar {}
    Accessible.role: Accessible.List
    Accessible.name: qsTr("Conexões")

    function toggleSection(name) {
        var c = Object.assign({}, collapsed)
        c[name] = !c[name]
        collapsed = c
    }

    section.property: "section"
    section.criteria: ViewSection.FullString
    section.delegate: ItemDelegate {
        id: header
        // Propriedade de contexto de propósito: uma "required property" não é
        // atualizada quando a ListView reaproveita o cabeçalho (Qt 6.4), e o
        // grupo de cima ficava com o nome do de baixo.
        readonly property string heading: section
        width: ListView.view.width
        implicitHeight: 32
        leftPadding: Theme.space2
        // "Clientes › Norte" é o grupo Clientes/Norte das conexões SSH.
        readonly property string group: heading.replace(/ › /g, "/")
        readonly property bool sshGroup: AppController.ssh.groups.indexOf(group) >= 0
        enabled: root.collapsible || sshGroup
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        Accessible.role: Accessible.Heading
        Accessible.name: heading
        onClicked: if (root.collapsible) root.toggleSection(heading)
        contentItem: RowLayout {
            spacing: Theme.space1
            ZIcon {
                visible: root.collapsible
                name: root.collapsed[header.heading] ? "chevron-right" : "chevron-down"
                size: Theme.iconSmall
                color: Theme.textMuted
            }
            Label {
                text: header.heading
                color: Theme.textMuted
                font.pointSize: Theme.fontCaption
                font.weight: Font.DemiBold
                font.capitalization: Font.AllUppercase
                Layout.fillWidth: true
            }
            ZText {
                visible: header.sshGroup && AppController.ssh.groupProduction(header.group)
                text: qsTr("Produção")
                role: "caption"
                color: Theme.danger
                wrapMode: Text.NoWrap
            }
            ZIconButton {
                id: groupMore
                visible: header.sshGroup
                implicitHeight: 28
                iconName: "more"
                iconSize: Theme.iconSmall
                label: qsTr("Ações do grupo %1").arg(header.heading)
                onClicked: groupMenu.popup(groupMore, 0, groupMore.height)
                Menu {
                    id: groupMenu
                    MenuItem { text: qsTr("Abrir todas as conexões SSH"); onTriggered: root.openGroupRequested(header.group) }
                    MenuItem { text: qsTr("Executar um comando..."); onTriggered: root.runInGroupRequested(header.group) }
                    MenuItem {
                        text: qsTr("Grupo de produção")
                        checkable: true
                        checked: AppController.ssh.groupProduction(header.group)
                        onTriggered: AppController.ssh.setGroupProduction(header.group, checked)
                    }
                }
            }
        }
        background: Rectangle {
            radius: Theme.radius
            color: header.hovered && root.collapsible ? Theme.surfaceHover : "transparent"
        }
    }

    delegate: ZListRow {
        id: row
        required property int index
        required property string kind
        required property string name
        required property string group
        required property string address
        required property string username
        required property string section
        required property bool gateway
        required property bool savedPassword
        required property string lastUsedText
        required property string lastError
        required property string protocol
        required property bool production
        required property string color
        readonly property bool ssh: protocol === "ssh"
        readonly property bool favorite: kind === "favorite"
        readonly property bool hidden: root.collapsible && root.collapsed[section] === true

        width: ListView.view.width
        visible: !hidden
        height: hidden ? 0 : implicitHeight
        highlighted: ListView.isCurrentItem
        title: name
        subtitle: (name !== address ? address : "") + (username !== "" ? (name !== address ? " · " : "") + username : "")
        meta: lastUsedText
        Accessible.name: name + ", " + (ssh ? "SSH, " : "RDP, ") + (production ? qsTr("produção") + ", " : "") + address + (username !== "" ? ", " + username : "")
                         + (gateway ? ", " + qsTr("usa gateway") : "")
                         + (savedPassword ? ", " + qsTr("senha salva") : "")
                         + (lastError !== "" ? ", " + qsTr("a última tentativa falhou") : "")
        Accessible.description: favorite ? qsTr("Favorita") : qsTr("Recente")

        onClicked: {
            root.currentIndex = index
            root.editRequested(index)
        }
        onDoubleClicked: root.connectRequested(index, false)
        Keys.onReturnPressed: root.connectRequested(index, false)
        Keys.onEnterPressed: root.connectRequested(index, false)
        Keys.onDeletePressed: root.removeRequested(index)
        onContextMenuRequested: function(x, y) { menu.popup(row, x, y) }

        leading: ZIconButton {
            iconName: row.favorite ? "star-filled" : "star"
            iconColor: row.favorite ? Theme.accent : Theme.textMuted
            iconSize: Theme.iconSmall + 2
            label: row.favorite ? qsTr("Remover das favoritas") : qsTr("Adicionar às favoritas")
            onClicked: row.favorite ? root.removeRequested(row.index) : AppController.setFavorite(row.index, true)
        }
        trailing: [
            Rectangle {
                visible: row.color !== ""
                implicitWidth: 10
                implicitHeight: 10
                radius: 5
                color: row.color !== "" ? row.color : "transparent"
                Layout.rightMargin: Theme.space1
            },
            ZText {
                visible: row.production
                text: qsTr("Produção")
                role: "caption"
                color: Theme.danger
                wrapMode: Text.NoWrap
                Layout.rightMargin: Theme.space1
            },
            // O tipo, com ícone e texto, quando a lista mistura os dois (LST-01).
            ZIcon {
                visible: row.ssh || AppController.connections.hasBothProtocols
                name: row.ssh ? "terminal" : "monitor"
                size: Theme.iconSmall
                color: Theme.textMuted
                Layout.rightMargin: Theme.space1
            },
            ZText {
                visible: row.ssh || AppController.connections.hasBothProtocols
                text: row.ssh ? "SSH" : "RDP"
                role: "caption"
                muted: true
                wrapMode: Text.NoWrap
                Layout.rightMargin: Theme.space1
            },
            ZIcon {
                visible: row.gateway
                name: "server"
                size: Theme.iconSmall
                color: Theme.textMuted
                HoverHandler { id: gatewayHover }
                ToolTip.text: row.ssh ? qsTr("Conecta por um servidor de salto") : qsTr("Conecta por um gateway")
                ToolTip.visible: gatewayHover.hovered
                Layout.rightMargin: Theme.space1
            },
            ZIcon {
                visible: row.savedPassword
                name: "key"
                size: Theme.iconSmall
                color: Theme.textMuted
                HoverHandler { id: keyHover }
                ToolTip.text: qsTr("Senha salva neste computador")
                ToolTip.visible: keyHover.hovered
                Layout.rightMargin: Theme.space1
            },
            ZIcon {
                visible: row.lastError !== ""
                name: "alert"
                size: Theme.iconSmall
                color: Theme.warning
                HoverHandler { id: errorHover }
                ToolTip.text: qsTr("A última tentativa falhou: %1").arg(row.lastError)
                ToolTip.visible: errorHover.hovered
                Layout.rightMargin: Theme.space1
            },
            ZIconButton {
                iconName: "play"
                iconColor: Theme.accent
                label: qsTr("Conectar a %1").arg(row.name)
                onClicked: root.connectRequested(row.index, false)
            },
            ZIconButton {
                id: moreButton
                iconName: "more"
                label: qsTr("Mais ações para %1").arg(row.name)
                onClicked: menu.popup(moreButton, 0, moreButton.height)
            }
        ]

        Menu {
            id: menu
            MenuItem { text: qsTr("Conectar"); onTriggered: root.connectRequested(row.index, false) }
            MenuItem {
                visible: !row.ssh
                height: visible ? implicitHeight : 0
                text: qsTr("Conectar como outro usuário...")
                onTriggered: root.connectRequested(row.index, true)
            }
            MenuItem { text: qsTr("Editar"); onTriggered: root.editRequested(row.index) }
            MenuItem {
                text: row.favorite ? qsTr("Remover das favoritas") : qsTr("Adicionar às favoritas")
                onTriggered: row.favorite ? root.removeRequested(row.index) : AppController.setFavorite(row.index, true)
            }
            MenuItem {
                visible: row.favorite
                height: visible ? implicitHeight : 0
                text: qsTr("Duplicar")
                onTriggered: AppController.duplicateConnection(row.index)
            }
            MenuItem {
                visible: row.favorite
                height: visible ? implicitHeight : 0
                text: qsTr("Renomear...")
                onTriggered: root.renameRequested(row.index, row.name)
            }
            MenuItem { visible: !row.ssh; height: visible ? implicitHeight : 0; text: qsTr("Exportar como .rdp..."); onTriggered: root.exportRequested(row.index) }
            MenuSeparator {}
            MenuItem {
                text: row.favorite ? qsTr("Remover") : qsTr("Remover das recentes")
                onTriggered: root.removeRequested(row.index)
            }
        }
    }
}
