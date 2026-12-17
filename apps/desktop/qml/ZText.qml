import QtQuick
import QtQuick.Controls
import Zenor

// Texto com os estilos do tema: "body", "caption", "emphasis", "title",
// "display"; "muted" usa a cor secundária.
Label {
    property string role: "body"
    property bool muted: false

    color: muted ? Theme.textMuted : Theme.text
    wrapMode: Text.WordWrap
    font.pointSize: role === "caption" ? Theme.fontCaption
                  : role === "emphasis" ? Theme.fontEmphasis
                  : role === "title" ? Theme.fontTitle
                  : role === "display" ? Theme.fontDisplay
                  : Theme.fontBody
    font.weight: role === "title" || role === "display" || role === "emphasis" ? Font.DemiBold : Font.Normal
    linkColor: Theme.accent
}
