import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor > Desempenho (PRD do redesenho, EDI-03): quatro escolhas simples
// no lugar das sete velocidades do MSTSC; "Personalizado" mostra a lista
// completa (velocidade e efeitos visuais) em "Manual".
ColumnLayout {
    id: root
    readonly property var opts: AppController.options
    readonly property bool auto: opts.connectionType === 7
    // 0 automático, 1 melhor qualidade (LAN), 2 mais leve (banda baixa),
    // 3 manual. A lista lê as opções comparadas, para a escolha
    // acompanhar qualquer mudança nelas.
    readonly property int choice: {
        void [opts.connectionType, opts.disableWallpaper, opts.allowFontSmoothing, opts.allowDesktopComposition,
              opts.disableFullWindowDrag, opts.disableMenuAnims, opts.disableThemes]
        return auto ? 0 : opts.matchesConnectionTypePreset(6) ? 1 : opts.matchesConnectionTypePreset(2) ? 2 : 3
    }
    property bool showCustom: false

    spacing: Theme.space4

    ZCard {
        objectName: "opt_connectionType"
        title: qsTr("Qualidade da imagem")
        subtitle: qsTr("Quanto mais efeitos, mais bonita a tela e mais rede ela usa.")
        Layout.fillWidth: true
        ZRadio {
            text: qsTr("Automático (recomendado)")
            description: qsTr("O Zenor e o Windows ajustam a qualidade conforme a rede.")
            mstscName: qsTr("Experiência > Detectar automaticamente a qualidade da conexão")
            checked: root.choice === 0
            onToggled: if (checked) { root.opts.applyConnectionTypePreset(7); root.showCustom = false }
        }
        ZRadio {
            text: qsTr("Melhor qualidade")
            description: qsTr("Todos os efeitos visuais. Para rede local ou internet rápida.")
            mstscName: qsTr("Experiência > LAN (10 Mbps ou mais)")
            checked: root.choice === 1
            onToggled: if (checked) { root.opts.applyConnectionTypePreset(6); root.showCustom = false }
        }
        ZRadio {
            text: qsTr("Mais leve")
            description: qsTr("Sem papel de parede nem animações. Para internet lenta ou móvel.")
            mstscName: qsTr("Experiência > Banda larga de baixa velocidade")
            checked: root.choice === 2
            onToggled: if (checked) { root.opts.applyConnectionTypePreset(2); root.showCustom = false }
        }
        ZRadio {
            objectName: "performanceManual"
            text: qsTr("Manual")
            description: qsTr("Escolha a velocidade e cada efeito visual.")
            checked: (root.choice === 3 || root.showCustom)
            onToggled: if (checked) root.showCustom = true
        }
    }

    ZCard {
        visible: root.choice === 3 || root.showCustom
        title: qsTr("Manual")
        Layout.fillWidth: true
        ZComboBox {
            label: qsTr("Velocidade da conexão")
            mstscName: qsTr("Experiência > Escolha a velocidade da conexão")
            model: [qsTr("Modem (56 Kbps)"),
                    qsTr("Banda larga de baixa velocidade (256 Kbps - 2 Mbps)"),
                    qsTr("Satélite (2 Mbps - 16 Mbps com alta latência)"),
                    qsTr("Banda larga de alta velocidade (2 Mbps - 10 Mbps)"),
                    qsTr("WAN (10 Mbps ou mais com alta latência)"),
                    qsTr("LAN (10 Mbps ou mais)"),
                    qsTr("Detectar automaticamente")]
            currentIndex: Math.max(0, root.opts.connectionType - 1)
            onActivated: function(index) { root.opts.applyConnectionTypePreset(index + 1) }
            Layout.fillWidth: true
        }
        ZText {
            text: root.auto ? qsTr("Com a detecção automática, os efeitos abaixo ficam a cargo do Windows.")
                            : qsTr("Mostrar:")
            muted: root.auto
            Layout.fillWidth: true
        }
        ZCheckBox {
            objectName: "opt_disableWallpaper"
            text: qsTr("Papel de parede")
            mstscName: qsTr("Tela de fundo da área de trabalho")
            enabled: !root.auto
            checked: root.auto || !root.opts.disableWallpaper
            onToggled: root.opts.disableWallpaper = !checked
        }
        ZCheckBox {
            objectName: "opt_allowFontSmoothing"
            text: qsTr("Letras suavizadas")
            mstscName: qsTr("Suavização de fontes")
            enabled: !root.auto
            checked: root.auto || root.opts.allowFontSmoothing
            onToggled: root.opts.allowFontSmoothing = checked
        }
        ZCheckBox {
            objectName: "opt_allowDesktopComposition"
            text: qsTr("Transparências e sombras")
            mstscName: qsTr("Composição da área de trabalho")
            enabled: !root.auto
            checked: root.auto || root.opts.allowDesktopComposition
            onToggled: root.opts.allowDesktopComposition = checked
        }
        ZCheckBox {
            objectName: "opt_disableFullWindowDrag"
            text: qsTr("Conteúdo da janela ao arrastar")
            mstscName: qsTr("Mostrar conteúdo da janela ao arrastar")
            enabled: !root.auto
            checked: root.auto || !root.opts.disableFullWindowDrag
            onToggled: root.opts.disableFullWindowDrag = !checked
        }
        ZCheckBox {
            objectName: "opt_disableMenuAnims"
            text: qsTr("Animações de menus e janelas")
            mstscName: qsTr("Animação de menus e janelas")
            enabled: !root.auto
            checked: root.auto || !root.opts.disableMenuAnims
            onToggled: root.opts.disableMenuAnims = !checked
        }
        ZCheckBox {
            objectName: "opt_disableThemes"
            text: qsTr("Aparência do Windows (estilos visuais)")
            mstscName: qsTr("Estilos visuais")
            enabled: !root.auto
            checked: root.auto || !root.opts.disableThemes
            onToggled: root.opts.disableThemes = !checked
        }
    }

    ZCard {
        title: qsTr("Memória da tela")
        Layout.fillWidth: true
        ZCheckBox {
            objectName: "opt_bitmapCache"
            text: qsTr("Guardar imagens da tela")
            description: qsTr("Reaproveita partes da tela entre conexões para abrir mais rápido. Desmarque se a sessão cair logo depois do logon.")
            mstscName: qsTr("Cache de bitmaps persistente")
            helpTip: qsTr("O Zenor guarda neste computador pedaços da tela já recebidos e os reaproveita na próxima conexão. Alguns servidores derrubam a sessão logo depois do logon com essa opção: nesse caso, desmarque.")
            checked: root.opts.bitmapCache
            onToggled: root.opts.bitmapCache = checked
            Layout.fillWidth: true
        }
    }
}
