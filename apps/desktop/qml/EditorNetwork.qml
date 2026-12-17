import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor > Segurança e rede: gateway (antes num diálogo), verificação do
// servidor, NLA, segurança antiga e sessão de administração.
ColumnLayout {
    id: root
    readonly property var opts: AppController.options
    readonly property bool useGateway: opts.gatewayUsageMethod === 1 || opts.gatewayUsageMethod === 2

    spacing: Theme.space4

    ZCard {
        objectName: "opt_gatewayUsageMethod"
        title: qsTr("Gateway")
        subtitle: qsTr("Algumas empresas exigem passar por um servidor de gateway para chegar ao computador. Se o suporte não falou nisso, deixe em \"Conectar diretamente\".")
        Layout.fillWidth: true
        ZRadio {
            objectName: "opt_gatewayProfileUsageMethod"
            text: qsTr("Conectar diretamente")
            description: qsTr("Sem gateway.")
            mstscName: qsTr("Gateway > Detectar automaticamente / Não usar um servidor de Gateway")
            checked: !root.useGateway
            onToggled: {
                if (checked) {
                    root.opts.gatewayProfileUsageMethod = false
                    root.opts.gatewayUsageMethod = 4
                }
            }
        }
        ZRadio {
            id: useThese
            text: qsTr("Usar um gateway")
            mstscName: qsTr("Gateway > Usar estas configurações do servidor de Gateway")
            helpTip: qsTr("O gateway (Gateway de Área de Trabalho Remota) é um servidor da empresa que dá acesso aos computadores de dentro da rede, sem VPN. O endereço dele vem do suporte.")
            checked: root.useGateway
            onToggled: {
                if (checked) {
                    root.opts.gatewayProfileUsageMethod = true
                    root.opts.gatewayUsageMethod = bypass.checked ? 2 : 1
                }
            }
        }
        ColumnLayout {
            visible: useThese.checked
            spacing: Theme.space3
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space6
            ZTextField {
                objectName: "opt_gatewayHost"
                label: qsTr("Servidor de gateway")
                placeholderText: qsTr("ex.: gateway.empresa.com")
                mstscName: qsTr("Gateway > Nome do servidor")
                errorText: root.useGateway && text.trim() === "" ? qsTr("Informe o servidor de gateway.") : ""
                text: root.opts.gatewayHost
                onTextEdited: if (text !== root.opts.gatewayHost) root.opts.gatewayHost = text
                Layout.fillWidth: true
            }
            ZComboBox {
                objectName: "opt_gatewayCredentialsSource"
                label: qsTr("Como entrar no gateway")
                mstscName: qsTr("Gateway > Método de logon")
                // gatewaycredentialssource: 4 escolher depois, 0 senha, 1 cartão inteligente
                readonly property var sources: [4, 0, 1]
                model: [qsTr("Perguntar ao conectar"), qsTr("Senha"), qsTr("Cartão inteligente")]
                currentIndex: Math.max(0, sources.indexOf(root.opts.gatewayCredentialsSource))
                onActivated: function(index) { root.opts.gatewayCredentialsSource = sources[index] }
                Layout.fillWidth: true
            }
            ZCheckBox {
                id: bypass
                text: qsTr("Não usar o gateway para endereços da rede local")
                mstscName: qsTr("Ignorar servidor de Gateway para endereços locais")
                checked: root.opts.gatewayUsageMethod === 2
                onToggled: root.opts.gatewayUsageMethod = checked ? 2 : 1
                Layout.fillWidth: true
            }
            ZCheckBox {
                objectName: "opt_promptCredentialOnce"
                text: qsTr("Usar a mesma senha no gateway e no computador")
                mstscName: qsTr("Usar minhas credenciais do Gateway para o computador remoto")
                checked: root.opts.promptCredentialOnce
                onToggled: root.opts.promptCredentialOnce = checked
                Layout.fillWidth: true
            }
        }
    }

    ZCard {
        objectName: "opt_sshServer"
        visible: AppController.ssh.connections.length > 0 || root.opts.sshServer !== ""
        title: qsTr("Servidor SSH")
        subtitle: qsTr("Quando o computador só é alcançado por dentro de um servidor SSH. A senha e a identidade conferidas continuam sendo as do computador final.")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "sshServerChoice"
            label: qsTr("Conectar através de um servidor SSH")
            readonly property var names: {
                var out = [""].concat(AppController.ssh.connections.map(function(c) { return c.name }))
                if (root.opts.sshServer !== "" && out.indexOf(root.opts.sshServer) < 0)
                    out.push(root.opts.sshServer)
                return out
            }
            model: names.map(function(n) { return n === "" ? qsTr("Não") : n })
            currentIndex: Math.max(0, names.indexOf(root.opts.sshServer))
            onActivated: function(index) { root.opts.sshServer = names[index] }
            Layout.fillWidth: true
        }
        ZText {
            visible: root.opts.sshServer !== "" && root.useGateway
            text: qsTr("O gateway e o servidor SSH serão usados juntos: o Zenor chega ao gateway por dentro do servidor SSH.")
            role: "caption"
            muted: true
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Verificação do computador")
        subtitle: qsTr("Confere se você está mesmo conectando ao computador certo, pelo certificado dele.")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "opt_authenticationLevel"
            label: qsTr("Se não for possível confirmar a identidade do computador")
            mstscName: qsTr("Avançado > Se a autenticação de servidor falhar")
            helpTip: qsTr("Todo computador com Área de Trabalho Remota tem um certificado que prova quem ele é. Se ele não puder ser confirmado, alguém pode estar se passando pelo computador. \"Avisar e perguntar\" deixa você decidir caso a caso.")
            // Índice -> nível do MSTSC: 0 conectar, 2 avisar, 1 não conectar.
            readonly property var levels: [2, 1, 0]
            model: [qsTr("Avisar e perguntar (recomendado)"), qsTr("Não conectar"),
                    qsTr("Conectar sem avisar (não recomendado)")]
            currentIndex: Math.max(0, levels.indexOf(root.opts.authenticationLevel))
            onActivated: function(index) { root.opts.authenticationLevel = levels[index] }
            helpText: qsTr("Um certificado diferente do que você já confiou sempre gera aviso, qualquer que seja esta opção.")
            Layout.fillWidth: true
        }
        ZCheckBox {
            objectName: "opt_enableNla"
            text: qsTr("Pedir a senha antes de abrir a sessão (NLA)")
            description: qsTr("Mais seguro e o padrão do Windows. Desmarque só se o servidor pedir.")
            mstscName: qsTr("Autenticação no Nível da Rede")
            checked: root.opts.enableNla
            onToggled: root.opts.enableNla = checked
            Layout.fillWidth: true
        }
        ZCheckBox {
            objectName: "opt_allowLegacyRdpSecurity"
            text: qsTr("Permitir a segurança antiga, sem TLS (não recomendado)")
            mstscName: qsTr("Segurança RDP")
            checked: root.opts.allowLegacyRdpSecurity
            onToggled: root.opts.allowLegacyRdpSecurity = checked
            Layout.fillWidth: true
        }
        ZBanner {
            visible: root.opts.allowLegacyRdpSecurity
            tone: "danger"
            text: qsTr("Sem TLS, a identidade do computador não é verificada e a conexão fica exposta na rede. Use só com servidores antigos, em rede confiável.")
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Administração")
        Layout.fillWidth: true
        ZCheckBox {
            objectName: "opt_administrativeSession"
            text: qsTr("Entrar na sessão de administração do servidor")
            description: qsTr("Para administradores de servidores com Serviços de Área de Trabalho Remota.")
            mstscName: qsTr("mstsc /admin")
            checked: root.opts.administrativeSession
            onToggled: root.opts.administrativeSession = checked
            Layout.fillWidth: true
        }
    }
}
