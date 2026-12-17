pragma Singleton
import QtQuick
import Zenor

// Tokens visuais do Zenor (PRD do redesenho, VIS-01): a única fonte de
// cores, espaçamentos, raios e tamanhos de fonte da interface. Nenhum
// outro QML usa cor "#rrggbb" ou tamanho de fonte fixo (o teste
// theme_tokens confere). Contraste: texto 4,5:1 e bordas de controles 3:1
// nos dois temas (ACE-03; conferido no test_ui_smoke).
QtObject {
    id: theme

    readonly property bool dark: AppController.darkTheme

    // --- Cores -----------------------------------------------------------
    readonly property color brand: "#1e88e5"
    readonly property color brandDeep: "#0d47a1"
    readonly property color accent: dark ? "#64b5f6" : "#1565c0"
    readonly property color accentHover: dark ? "#90caf9" : "#0d47a1"
    readonly property color accentPressed: dark ? "#42a5f5" : "#0b3c87"
    readonly property color textOnAccent: dark ? "#0b1a2b" : "#ffffff"
    readonly property color background: dark ? "#16181c" : "#f4f6f9"
    readonly property color surface: dark ? "#1f2227" : "#ffffff"
    readonly property color surfaceAlt: dark ? "#272b31" : "#eef1f5"
    readonly property color surfaceHover: dark ? "#2e333a" : "#e4e9f0"
    readonly property color surfacePressed: dark ? "#363c44" : "#d8dfe8"
    readonly property color selection: dark ? "#1d3a5c" : "#dceafc"
    readonly property color text: dark ? "#e8eaed" : "#1b1f24"
    readonly property color textMuted: dark ? "#aab1bb" : "#565f6b"
    readonly property color textDisabled: dark ? "#6b7480" : "#9aa3ae"
    readonly property color border: dark ? "#353a42" : "#dde2e8"     // divisórias
    readonly property color borderStrong: dark ? "#7a8390" : "#7d8794" // contorno de controles
    readonly property color focus: accent
    readonly property color success: dark ? "#81c784" : "#2e7d32"
    readonly property color warning: dark ? "#ffb74d" : "#9a4a00"
    readonly property color danger: dark ? "#f28b82" : "#c62828"
    readonly property color info: accent
    readonly property color successSurface: dark ? "#1d3324" : "#e8f5e9"
    readonly property color warningSurface: dark ? "#3a2c17" : "#fff4e5"
    readonly property color dangerSurface: dark ? "#3d1f1f" : "#fdecea"
    readonly property color infoSurface: dark ? "#1b2d42" : "#e8f1fd"
    readonly property color scrim: dark ? "#cc000000" : "#99101418"
    readonly property color shadow: dark ? "#66000000" : "#26000000"
    // Fundo da janela de sessão antes da imagem e atrás dela.
    readonly property color sessionBackground: dark ? "#101215" : "#2a2f36"
    readonly property color sessionText: "#eef1f4"
    readonly property color sessionTextMuted: "#c3cad3"
    // Barra e cartões sobre a sessão: escuros nos dois temas.
    readonly property color sessionBar: "#ee1c2733"
    readonly property color sessionBarBorder: "#4a5866"
    readonly property color sessionCard: "#f2222b35"
    readonly property color sessionScrim: "#b0000000"
    readonly property color sessionDanger: "#ff8a80"
    readonly property color sessionWarning: "#ffcc80"
    readonly property color sessionAccent: "#90caf9"
    readonly property color sessionHover: "#33ffffff"
    readonly property color sessionPressed: "#55ffffff"

    // Cores para marcar conexões SSH (TER-09), legíveis nos dois temas.
    readonly property var connectionColors: ["", "#e53935", "#fb8c00", "#c0a000", "#43a047", "#00897b",
                                             "#1e88e5", "#8e24aa", "#d81b60"]

    // Cor de cada tipo de aviso (banner, estado, ícone).
    function toneColor(tone) {
        return tone === "success" ? success : tone === "warning" ? warning
             : tone === "danger" ? danger : tone === "info" ? info : textMuted
    }
    function toneSurface(tone) {
        return tone === "success" ? successSurface : tone === "warning" ? warningSurface
             : tone === "danger" ? dangerSurface : tone === "info" ? infoSurface : surfaceAlt
    }

    // --- Espaçamento (escala de 4 px), raios e tamanhos mínimos ------------
    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 24
    readonly property int space6: 32
    readonly property int radius: 6
    readonly property int radiusLarge: 10
    readonly property int controlHeight: 36
    readonly property int targetSize: 32 // alvo clicável mínimo
    readonly property int iconSize: 20
    readonly property int iconSmall: 16
    readonly property int animationFast: 120
    readonly property int animationNormal: 200

    // --- Tipografia: relativa à fonte do sistema (respeita a escala) -------
    readonly property real fontBase: Qt.application.font.pointSize > 0 ? Qt.application.font.pointSize : 10
    readonly property real fontCaption: fontBase * 0.86
    readonly property real fontBody: fontBase
    readonly property real fontEmphasis: fontBase * 1.14
    readonly property real fontTitle: fontBase * 1.43
    readonly property real fontDisplay: fontBase * 2
    readonly property string fontMono: "monospace"

    // Paleta do Qt Quick Controls (estilo Basic): menus, dicas, barras de
    // rolagem e campos seguem o tema sem código próprio.
    function applyPalette(p) {
        p.window = background
        p.windowText = text
        p.base = surface
        p.alternateBase = surfaceAlt
        p.text = text
        p.button = surfaceAlt
        p.buttonText = text
        p.brightText = textOnAccent
        p.highlight = accent
        p.highlightedText = textOnAccent
        p.toolTipBase = dark ? "#e8eaed" : "#262a30"
        p.toolTipText = dark ? "#1b1f24" : "#f4f6f9"
        p.placeholderText = textMuted
        p.light = surfaceHover
        p.midlight = surfaceHover
        p.mid = borderStrong
        p.dark = borderStrong
        p.shadow = shadow
        p.link = accent
        p.linkVisited = accent
    }
}
