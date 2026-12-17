#include "ztest.h"

#include "clipboard/DibFormat.h"
#include "clipboard/HtmlFormat.h"

#include <charconv>
#include <string>

using namespace zenor::clipboard;

namespace {
long headerNumber(const std::string& payload, const std::string& key) {
    const auto pos = payload.find(key + ":");
    if (pos == std::string::npos)
        return -1;
    long v = -1;
    const char* begin = payload.data() + pos + key.size() + 1;
    std::from_chars(begin, payload.data() + payload.size(), v);
    return v;
}
} // namespace

ZTEST(cfhtml_roundtrip) {
    const std::string fragment = "<b>Olá, çãé</b> <i>mundo</i>";
    const std::string wrapped = wrapCfHtml(fragment);
    ZCHECK_EQ(unwrapCfHtml(wrapped), fragment);
}

ZTEST(cfhtml_offsets_corretos) {
    const std::string fragment = "<p>x</p>";
    const std::string wrapped = wrapCfHtml(fragment);
    const long start = headerNumber(wrapped, "StartFragment");
    const long end = headerNumber(wrapped, "EndFragment");
    ZCHECK(start > 0);
    ZCHECK_EQ(end - start, static_cast<long>(fragment.size()));
    ZCHECK_EQ(wrapped.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)),
              fragment);
    const long startHtml = headerNumber(wrapped, "StartHTML");
    const long endHtml = headerNumber(wrapped, "EndHTML");
    ZCHECK_EQ(endHtml, static_cast<long>(wrapped.size()));
    ZCHECK(startHtml < start);
}

ZTEST(cfhtml_unwrap_de_payload_mstsc) {
    // Payload com offsets propositalmente ausentes: usa os marcadores.
    const std::string payload =
        "Version:1.0\r\nSourceURL:about:blank\r\n"
        "<html><body><!--StartFragment--><span>abc</span><!--EndFragment--></body></html>";
    ZCHECK_EQ(unwrapCfHtml(payload), "<span>abc</span>");
    // Terminador nulo não atrapalha.
    std::string withNull = wrapCfHtml("<u>ok</u>");
    withNull.push_back('\0');
    ZCHECK_EQ(unwrapCfHtml(withNull), "<u>ok</u>");
    // Payload que não é CF_HTML.
    ZCHECK_EQ(unwrapCfHtml("texto qualquer"), "");
}

namespace {
// DIB sintético: BITMAPINFOHEADER (40 bytes) + 1 pixel BGRX de 32 bpp.
std::vector<std::uint8_t> syntheticDib() {
    std::vector<std::uint8_t> dib(40 + 4, 0);
    dib[0] = 40;    // biSize
    dib[4] = 1;     // largura 1
    dib[8] = 1;     // altura 1
    dib[12] = 1;    // planes
    dib[14] = 32;   // bpp
    dib[40] = 0x10; // pixel
    dib[41] = 0x20;
    dib[42] = 0x30;
    return dib;
}
} // namespace

ZTEST(dib_para_bmp_e_volta) {
    const auto dib = syntheticDib();
    const auto bmp = dibToBmp(dib);
    ZCHECK_EQ(bmp.size(), dib.size() + 14);
    ZCHECK_EQ(bmp[0], 'B');
    ZCHECK_EQ(bmp[1], 'M');
    // bfOffBits: 14 + 40 (sem paleta, 32 bpp, BI_RGB).
    const std::uint32_t offBits = bmp[10] | (bmp[11] << 8) | (bmp[12] << 16) | (bmp[13] << 24);
    ZCHECK_EQ(offBits, 54u);
    ZCHECK(bmpToDib(bmp) == dib);
}

ZTEST(dib_com_paleta_e_bitfields) {
    // 8 bpp sem biClrUsed: paleta implícita de 256 entradas.
    auto dib = syntheticDib();
    dib[14] = 8;
    auto bmp = dibToBmp(dib);
    std::uint32_t offBits = bmp[10] | (bmp[11] << 8) | (bmp[12] << 16) | (bmp[13] << 24);
    ZCHECK_EQ(offBits, 14u + 40u + 256u * 4u);

    // BI_BITFIELDS em BITMAPINFOHEADER soma as 3 máscaras.
    dib = syntheticDib();
    dib[16] = 3; // biCompression = BI_BITFIELDS
    bmp = dibToBmp(dib);
    offBits = bmp[10] | (bmp[11] << 8) | (bmp[12] << 16) | (bmp[13] << 24);
    ZCHECK_EQ(offBits, 14u + 40u + 12u);
}

ZTEST(dib_invalido) {
    ZCHECK(dibToBmp({}).empty());
    ZCHECK(dibToBmp({1, 2, 3}).empty());
    ZCHECK(bmpToDib({'X', 'Y', 0}).empty());
}

ZTEST_MAIN()
