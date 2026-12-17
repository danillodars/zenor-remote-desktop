import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Ajuda (PRD do redesenho, AJU-01): primeiros passos, atalhos com busca,
// soluções para os problemas mais comuns e "Sobre" (versões; PRD de
// robustez CMP-06). O log de diagnóstico fica nas Preferências.
ZDialog {
    id: root
    title: qsTr("Ajuda")
    iconName: "help"
    width: Math.min(760, parent ? parent.width - 2 * Theme.space4 : 760)
    height: Math.min(600, parent ? parent.height - 2 * Theme.space4 : 600)
    property alias currentSection: sidebar.currentIndex
    signal preferencesRequested()

    readonly property var shortcuts: [
        [qsTr("Ctrl+Alt+End"), qsTr("Ctrl+Alt+Del no computador remoto (tela de segurança)")],
        [qsTr("Ctrl+Alt+Break"), qsTr("Alterna entre tela inteira e janela (também Ctrl+Alt+Pause)")],
        [qsTr("Ctrl+Alt+Home"), qsTr("Mostra a barra da sessão e devolve o teclado a este computador")],
        [qsTr("Alt+Page Up"), qsTr("Alt+Tab no computador remoto (próximo programa)")],
        [qsTr("Alt+Page Down"), qsTr("Alt+Shift+Tab no computador remoto (programa anterior)")],
        [qsTr("Alt+Insert"), qsTr("Alt+Esc: percorre os programas na ordem de abertura")],
        [qsTr("Alt+Home"), qsTr("Abre o menu Iniciar do computador remoto")],
        [qsTr("Alt+Delete"), qsTr("Menu de sistema da janela ativa (Alt+Espaço)")],
        [qsTr("Ctrl+Alt+− (teclado numérico)"), qsTr("Captura a janela ativa (Alt+Print Screen)")],
        [qsTr("Ctrl+Alt++ (teclado numérico)"), qsTr("Captura a área de trabalho remota (Print Screen)")]
    ]
    readonly property var sshShortcuts: [
        ["Ctrl+Shift+C", qsTr("Copia o texto selecionado (Ctrl+C interrompe o programa)")],
        ["Ctrl+Shift+V", qsTr("Cola no terminal")],
        ["Ctrl+Shift+F", qsTr("Busca no texto do terminal")],
        ["Ctrl+Shift+P", qsTr("Abre os comandos salvos")],
        ["Ctrl+Shift+E", qsTr("Mostra ou esconde os arquivos do servidor")],
        ["Ctrl+Shift+T", qsTr("Abre outra aba no mesmo servidor")],
        ["Ctrl+Shift+W", qsTr("Fecha a aba")],
        ["Ctrl+Tab", qsTr("Próxima aba (com Shift, a anterior)")],
        ["Ctrl+Shift+↑ / ↓", qsTr("Pula para o comando anterior ou seguinte")],
        ["Ctrl++ / Ctrl+-", qsTr("Aumenta ou diminui a letra (Ctrl+0 volta ao normal)")],
        ["F11", qsTr("Tela inteira")]
    ]
    readonly property var problems: [
        [qsTr("\"Não foi possível encontrar o computador\""),
         qsTr("Confira o nome digitado. Se o computador é da empresa, conecte-se primeiro à VPN. Tente também o endereço IP.")],
        [qsTr("\"O computador não respondeu\" ou \"porta fechada\""),
         qsTr("O computador pode estar desligado, sem a Área de Trabalho Remota ativada ou atrás de um firewall. No Windows: Configurações > Sistema > Área de Trabalho Remota.")],
        [qsTr("\"Usuário ou senha incorretos\""),
         qsTr("Use o usuário do Windows desse computador. Conta da empresa: DOMÍNIO\\usuário. Conta local: .\\usuário. Confira o Caps Lock.")],
        [qsTr("\"Sua conta não tem permissão de acesso remoto\""),
         qsTr("A senha está certa, mas a conta não pode entrar por acesso remoto nesse computador. "
              + "Peça ao suporte para incluí-la no grupo Usuários da Área de Trabalho Remota do Windows.")],
        [qsTr("A conexão cai logo depois do logon"),
         qsTr("Edite a conexão e, em Desempenho, desmarque \"Guardar imagens da tela\". Se continuar, grave o log de diagnóstico (Preferências) e envie o relatório ao suporte.")],
        [qsTr("A tela fica lenta ou travando"),
         qsTr("Edite a conexão e, em Desempenho, escolha \"Mais leve\".")],
        [qsTr("Alt+Tab ou a tecla Windows não vão para o computador remoto"),
         qsTr("Em Recursos > Teclado, escolha \"Vão para o computador remoto\". No Wayland o sistema fica com esses atalhos: use Alt+Page Up e Alt+Home.")],
        [qsTr("Não acho os arquivos que arrastei"),
         qsTr("No Windows, abra Este Computador: eles estão na unidade Zenor (\\\\tsclient\\Zenor).")],
        [qsTr("Aviso de certificado a cada conexão"),
         qsTr("Marque \"Lembrar\" no aviso. Se o aviso disser que o certificado mudou, confirme com o suporte antes de continuar.")],
        [qsTr("SSH: \"A identidade deste servidor mudou\""),
         qsTr("O servidor pode ter sido reinstalado, ou alguém pode estar se passando por ele. Compare a impressão digital com quem administra o servidor antes de aceitar.")],
        [qsTr("SSH: o servidor não aceitou a senha nem a chave"),
         qsTr("Confira o usuário e a chave na conexão. Alguns servidores só aceitam chave: enquanto a senha ainda funciona, use Ferramentas SSH > Chaves e servidores conhecidos > \"Instalar...\", ou peça a quem administra para incluir a sua chave pública.")],
        [qsTr("SSH: o equipamento antigo não conecta"),
         qsTr("Se o erro falar em algoritmo, edite a conexão e, em Segurança e rede, permita algoritmos antigos. Use só em equipamentos que não podem ser atualizados.")]
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space3
        RowLayout {
            spacing: Theme.space4
            Layout.fillWidth: true
            Layout.fillHeight: true
            ZSidebar {
                id: sidebar
                objectName: "helpSections"
                model: [
                    { title: qsTr("Primeiros passos"), icon: "play" },
                    { title: qsTr("Atalhos de teclado"), icon: "keyboard" },
                    { title: qsTr("Resolver problemas"), icon: "alert" },
                    { title: qsTr("Sobre"), icon: "info" }
                ]
                currentIndex: 0
                implicitWidth: 190
                Layout.fillHeight: true
                Accessible.name: qsTr("Seções da ajuda")
            }
            ScrollView {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true

                ColumnLayout {
                    width: scroll.availableWidth
                    spacing: Theme.space3

                    // Primeiros passos.
                    ColumnLayout {
                        visible: sidebar.currentIndex === 0
                        spacing: Theme.space3
                        Layout.fillWidth: true
                        Repeater {
                            model: [
                                qsTr("Na tela inicial, digite o nome ou o endereço do computador (o suporte informa) e clique em Conectar."),
                                qsTr("Digite o usuário e a senha do Windows desse computador. Marque \"Lembrar neste computador\" para não digitar de novo."),
                                qsTr("Na primeira vez, o Zenor pergunta se você confia no computador. Se foi o suporte que passou o endereço, confie e conecte."),
                                qsTr("Pronto: o Windows aparece na janela. A barra no topo envia Ctrl+Alt+Del, mostra os arquivos transferidos e encerra a sessão."),
                                qsTr("A conexão entra na lista da tela inicial. Clique nela para editar (tela, som, pastas) ou na estrela para guardá-la nas favoritas.")
                            ]
                            RowLayout {
                                required property int index
                                required property string modelData
                                spacing: Theme.space3
                                Layout.fillWidth: true
                                Rectangle {
                                    implicitWidth: 28
                                    implicitHeight: 28
                                    radius: 14
                                    color: Theme.infoSurface
                                    Layout.alignment: Qt.AlignTop
                                    ZText { anchors.centerIn: parent; text: String(index + 1); color: Theme.accent; font.weight: Font.DemiBold }
                                }
                                ZText { text: modelData; Layout.fillWidth: true }
                            }
                        }
                        ZText {
                            text: qsTr("Linha de comando")
                            role: "emphasis"
                            Layout.topMargin: Theme.space2
                        }
                        ZText {
                            text: "zenor-remote-desktop [arquivo.rdp] [/v:computador[:porta]] [/f] [/w:largura /h:altura]\n"
                                  + "    [/admin] [/g:gateway] [/multimon] [/span] [/public] [/prompt] [/log] [/edit arquivo.rdp] [/l] [/?]\n"
                                  + "    [/ssh:usuario@servidor[:porta]] [ssh://usuario@servidor[:porta]]"
                            font.family: Theme.fontMono
                            role: "caption"
                            Layout.fillWidth: true
                        }
                    }

                    // Atalhos, com busca.
                    ColumnLayout {
                        visible: sidebar.currentIndex === 1
                        spacing: Theme.space3
                        Layout.fillWidth: true
                        ZTextField {
                            id: shortcutSearch
                            objectName: "shortcutSearch"
                            placeholderText: qsTr("Buscar atalho (ex.: Ctrl+Alt+Del, menu Iniciar)")
                            Layout.fillWidth: true
                        }
                        Repeater {
                            model: root.shortcuts.concat(root.sshShortcuts).filter(function(s) {
                                var q = shortcutSearch.text.trim().toLowerCase()
                                return q === "" || s[0].toLowerCase().indexOf(q) >= 0 || s[1].toLowerCase().indexOf(q) >= 0
                            })
                            RowLayout {
                                required property var modelData
                                spacing: Theme.space3
                                Layout.fillWidth: true
                                Rectangle {
                                    implicitWidth: Math.max(170, keyText.implicitWidth + 2 * Theme.space2)
                                    implicitHeight: keyText.implicitHeight + Theme.space2
                                    radius: Theme.radius
                                    color: Theme.surfaceAlt
                                    border.color: Theme.border
                                    Layout.alignment: Qt.AlignTop
                                    ZText {
                                        id: keyText
                                        anchors.centerIn: parent
                                        text: modelData[0]
                                        font.family: Theme.fontMono
                                        wrapMode: Text.NoWrap
                                    }
                                }
                                ZText { text: modelData[1]; Layout.fillWidth: true }
                            }
                        }
                        ZText {
                            text: qsTr("Alt+Tab e a tecla Windows vão para o computador remoto conforme a opção \"Atalhos do Windows\" (Editar conexão > Recursos). O Ctrl+Alt+Del do teclado fica sempre com este computador: use Ctrl+Alt+End.")
                            muted: true
                            Layout.fillWidth: true
                        }
                        ZBanner {
                            visible: AppController.wayland
                            tone: "warning"
                            text: qsTr("Nesta sessão Wayland o sistema fica com Alt+Tab, a tecla Windows e outros atalhos reservados. Os atalhos alternativos acima funcionam sempre.")
                            Layout.fillWidth: true
                        }
                    }

                    // Resolver problemas.
                    ColumnLayout {
                        visible: sidebar.currentIndex === 2
                        spacing: Theme.space2
                        Layout.fillWidth: true
                        Repeater {
                            model: root.problems
                            ZCard {
                                required property var modelData
                                padding: Theme.space3
                                spacing: Theme.space1
                                Layout.fillWidth: true
                                ZText { text: modelData[0]; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                ZText { text: modelData[1]; Layout.fillWidth: true }
                            }
                        }
                        RowLayout {
                            spacing: Theme.space2
                            Layout.topMargin: Theme.space2
                            ZText { text: qsTr("Nada disso resolveu?"); muted: true }
                            ZButton {
                                text: qsTr("Gravar log de diagnóstico...")
                                kind: "subtle"
                                onClicked: root.preferencesRequested()
                            }
                        }
                    }

                    // Sobre.
                    ColumnLayout {
                        visible: sidebar.currentIndex === 3
                        spacing: Theme.space3
                        Layout.fillWidth: true
                        RowLayout {
                            spacing: Theme.space3
                            ZLogo { size: 56 }
                            ColumnLayout {
                                spacing: 0
                                ZText { text: qsTr("Zenor Remote Desktop %1").arg(AppController.version); role: "title" }
                                ZText {
                                    objectName: "versionsLabel"
                                    text: qsTr("FreeRDP %1 · Qt %2 · sessão %3").arg(AppController.freerdpVersion)
                                          .arg(AppController.qtVersion).arg(AppController.sessionType)
                                    muted: true
                                    Layout.fillWidth: true
                                }
                            }
                        }
                        ZBanner {
                            visible: !AppController.freerdpTested
                            tone: "warning"
                            text: qsTr("Esta versão do Zenor foi testada com o FreeRDP %1; a instalada é a %2. Se algo falhar, grave o log de diagnóstico e informe as duas versões.")
                                  .arg(AppController.freerdpTestedRange).arg(AppController.freerdpVersion)
                            Layout.fillWidth: true
                        }
                        ZText {
                            visible: AppController.freerdpWorkarounds !== ""
                            text: qsTr("Desligado para contornar um defeito desta versão do FreeRDP: %1")
                                  .arg(AppController.freerdpWorkarounds)
                            muted: true
                            Layout.fillWidth: true
                        }
                        ZText {
                            text: qsTr("Área de Trabalho Remota do Windows e terminais SSH para Linux, compatível com os arquivos .rdp do Windows.")
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            spacing: Theme.space2
                            ZButton {
                                text: qsTr("Abrir a &documentação on-line")
                                iconName: "help"
                                onClicked: Qt.openUrlExternally(AppController.homepage)
                            }
                            ZButton {
                                objectName: "showReportButton"
                                text: qsTr("Relatório para o &suporte...")
                                iconName: "file"
                                onClicked: report.showReport()
                            }
                        }
                    }
                }
            }
        }
    }

    footer: ZDialogFooter {
        ZButton { text: qsTr("Fechar"); kind: "primary"; onClicked: root.close() }
    }

    ReportDialog { id: report }
}
