#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zenor::clipboard {

// Conteúdo multi-formato da área de transferência (texto, HTML, RTF,
// imagens e arquivos). Camada neutra: a conversão para QMimeData/QImage fica
// na GUI; a serialização para os formatos Windows fica em HtmlFormat/DibFormat.
struct ClipboardContent {
    std::string textUtf8;          // vazio = sem texto
    std::string htmlUtf8;          // fragmento HTML puro (sem header CF_HTML)
    std::string rtf;               // "Rich Text Format" (bytes RTF)
    std::vector<std::uint8_t> dib; // imagem como DIB (CF_DIB/CF_DIBV5, sem BITMAPFILEHEADER)
    std::string uriList;           // arquivos como "text/uri-list" (file://..., um por linha)

    [[nodiscard]] bool hasText() const { return !textUtf8.empty(); }
    [[nodiscard]] bool hasHtml() const { return !htmlUtf8.empty(); }
    [[nodiscard]] bool hasRtf() const { return !rtf.empty(); }
    [[nodiscard]] bool hasImage() const { return !dib.empty(); }
    [[nodiscard]] bool hasFiles() const { return !uriList.empty(); }
    [[nodiscard]] bool empty() const {
        return !hasText() && !hasHtml() && !hasRtf() && !hasImage() && !hasFiles();
    }
};

// Formatos que o computador remoto anunciou. Os dados só trafegam quando um
// aplicativo local cola (PRD CLP-02).
enum class ClipboardKind : std::uint8_t { Text, Html, Rtf, Image, Files };

struct RemoteClipboardFormats {
    bool text = false;
    bool html = false;
    bool rtf = false;
    bool image = false;
    bool files = false;
    std::uint64_t serial = 0; // muda a cada nova cópia no remoto

    [[nodiscard]] bool empty() const { return !text && !html && !rtf && !image && !files; }
};

} // namespace zenor::clipboard
