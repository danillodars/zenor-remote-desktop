#include "clipboard/DibFormat.h"

namespace zenor::clipboard {

namespace {
std::uint32_t readU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) | (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::uint16_t readU16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[offset]) |
                                      (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

void appendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}
} // namespace

std::vector<std::uint8_t> dibToBmp(const std::vector<std::uint8_t>& dib) {
    if (dib.size() < 40) // menor cabeçalho aceito: BITMAPINFOHEADER
        return {};
    const std::uint32_t headerSize = readU32(dib, 0);
    if (headerSize < 40 || headerSize > dib.size())
        return {};

    const std::uint16_t bpp = readU16(dib, 14);
    const std::uint32_t compression = readU32(dib, 16);
    std::uint32_t paletteEntries = readU32(dib, 32); // biClrUsed
    if (paletteEntries == 0 && bpp <= 8)
        paletteEntries = 1u << bpp;

    // BITMAPINFOHEADER com BI_BITFIELDS traz 3 máscaras após o cabeçalho;
    // V4/V5 (>= 108 bytes) já incluem as máscaras no próprio cabeçalho.
    std::uint32_t masksSize = 0;
    if (headerSize == 40 && compression == 3 /*BI_BITFIELDS*/)
        masksSize = 12;

    const std::uint32_t offBits = 14 + headerSize + masksSize + paletteEntries * 4;
    const std::uint32_t fileSize = static_cast<std::uint32_t>(14 + dib.size());

    std::vector<std::uint8_t> bmp;
    bmp.reserve(14 + dib.size());
    bmp.push_back('B');
    bmp.push_back('M');
    appendU32(bmp, fileSize);
    appendU32(bmp, 0); // reservado
    appendU32(bmp, offBits);
    bmp.insert(bmp.end(), dib.begin(), dib.end());
    return bmp;
}

std::vector<std::uint8_t> bmpToDib(const std::vector<std::uint8_t>& bmp) {
    if (bmp.size() <= 14 || bmp[0] != 'B' || bmp[1] != 'M')
        return {};
    return {bmp.begin() + 14, bmp.end()};
}

} // namespace zenor::clipboard
