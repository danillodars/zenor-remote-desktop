import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zenor

// Editor > Tela (aba Exibição do MSTSC): tamanho, monitores, cores, barra
// da tela inteira e ajuste da imagem.
ColumnLayout {
    id: root
    readonly property var opts: AppController.options
    readonly property var presets: AppController.resolutionPresets

    spacing: Theme.space4

    // 0 = tela inteira; 1..n = predefinições, da maior para a menor.
    function sizeIndex() {
        if (opts.fullscreen || opts.desktopWidth === 0)
            return 0
        var best = presets.length - 1
        for (var i = presets.length - 1; i >= 0; --i)
            if (presets[i].width <= opts.desktopWidth && presets[i].height <= opts.desktopHeight) {
                best = i
                break
            }
        return presets.length - best
    }

    ZCard {
        title: qsTr("Tamanho")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "opt_fullscreen"
            label: qsTr("Tamanho da área de trabalho remota")
            mstscName: qsTr("Exibição > Configuração da tela")
            model: {
                var m = [qsTr("Tela inteira")]
                for (var i = root.presets.length - 1; i >= 0; --i)
                    m.push(qsTr("%1 × %2 (em janela)").arg(root.presets[i].width).arg(root.presets[i].height))
                return m
            }
            currentIndex: root.sizeIndex()
            onActivated: function(index) {
                if (index === 0) {
                    root.opts.fullscreen = true
                    root.opts.desktopWidth = 0
                    root.opts.desktopHeight = 0
                } else {
                    var p = root.presets[root.presets.length - index]
                    root.opts.fullscreen = false
                    root.opts.desktopWidth = p.width
                    root.opts.desktopHeight = p.height
                }
            }
            Layout.fillWidth: true
        }
        ZCheckBox {
            objectName: "opt_useMultimon"
            text: qsTr("Usar todos os meus monitores")
            description: AppController.monitors.length > 1
                         ? qsTr("A área de trabalho remota ocupa os monitores escolhidos abaixo.")
                         : qsTr("Indisponível: este computador tem um monitor só.")
            mstscName: qsTr("Exibição > Usar todos os meus monitores para a sessão remota")
            checked: root.opts.useMultimon
            enabled: AppController.monitors.length > 1
            onToggled: root.opts.useMultimon = checked
            Layout.fillWidth: true
        }
        // Escolha dos monitores ("selectedmonitors"; mstsc /l).
        Flow {
            objectName: "opt_selectedMonitors"
            visible: root.opts.useMultimon && AppController.monitors.length > 1
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space6
            spacing: Theme.space2
            Repeater {
                model: AppController.monitors
                ZCheckBox {
                    required property var modelData
                    text: qsTr("Monitor %1 (%2×%3)%4").arg(modelData.id + 1).arg(modelData.width)
                          .arg(modelData.height).arg(modelData.primary ? qsTr(", principal") : "")
                    checked: root.opts.selectedMonitors.length === 0
                             || root.opts.selectedMonitors.indexOf(modelData.id) >= 0
                    onToggled: {
                        var all = []
                        for (var i = 0; i < AppController.monitors.length; ++i)
                            all.push(AppController.monitors[i].id)
                        var sel = root.opts.selectedMonitors.length === 0 ? all : root.opts.selectedMonitors.slice()
                        var pos = sel.indexOf(modelData.id)
                        if (checked && pos < 0)
                            sel.push(modelData.id)
                        if (!checked && pos >= 0)
                            sel.splice(pos, 1)
                        root.opts.selectedMonitors = sel.length === all.length ? [] : sel
                    }
                }
            }
        }
    }

    ZCard {
        title: qsTr("Imagem")
        Layout.fillWidth: true
        ZComboBox {
            objectName: "opt_colorDepth"
            label: qsTr("Qualidade das cores")
            mstscName: qsTr("Exibição > Cores")
            readonly property var depths: [32, 24, 16, 15]
            model: [qsTr("Máxima (32 bits)"), qsTr("Alta (24 bits)"), qsTr("Média (16 bits)"), qsTr("Baixa (15 bits)")]
            currentIndex: Math.max(0, depths.indexOf(root.opts.colorDepth))
            onActivated: function(index) { root.opts.colorDepth = depths[index] }
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_dynamicResolution"
            text: qsTr("Ajustar a resolução ao redimensionar a janela")
            description: qsTr("O Windows muda de resolução para caber na janela, sem barras de rolagem.")
            checked: root.opts.dynamicResolution
            onToggled: root.opts.dynamicResolution = checked
            Layout.fillWidth: true
        }
        ZSwitch {
            objectName: "opt_smartSizing"
            text: qsTr("Encolher a imagem para caber na janela")
            description: qsTr("Mantém a resolução e reduz a imagem quando a janela é menor.")
            mstscName: qsTr("smart sizing")
            checked: root.opts.smartSizing
            onToggled: root.opts.smartSizing = checked
            Layout.fillWidth: true
        }
    }

    ZCard {
        title: qsTr("Tela inteira")
        Layout.fillWidth: true
        ZSwitch {
            objectName: "opt_displayConnectionBar"
            text: qsTr("Mostrar a barra da sessão no topo")
            description: qsTr("Com ela você manda Ctrl+Alt+Del, vê os arquivos e sai da tela inteira.")
            mstscName: qsTr("Exibição > Exibir a barra de conexão quando eu usar a tela inteira")
            checked: root.opts.displayConnectionBar
            onToggled: root.opts.displayConnectionBar = checked
            Layout.fillWidth: true
        }
    }
}
