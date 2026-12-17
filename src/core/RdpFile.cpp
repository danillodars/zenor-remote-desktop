#include "core/RdpFile.h"

#include <array>
#include <charconv>

namespace zenor::core {

namespace text {

bool equalsIgnoreAsciiCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z')
            ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return true;
}

namespace {
void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}
} // namespace

std::string utf16LeToUtf8(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size() / 2);
    const auto unit = [&](std::size_t i) -> std::uint32_t {
        return static_cast<std::uint8_t>(bytes[i]) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[i + 1])) << 8);
    };
    for (std::size_t i = 0; i + 1 < bytes.size(); i += 2) {
        std::uint32_t cp = unit(i);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < bytes.size()) {
            const std::uint32_t low = unit(i + 2);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            } else {
                cp = 0xFFFD; // surrogate órfão
            }
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        appendUtf8(out, cp);
    }
    return out;
}

std::string utf8ToUtf16Le(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size() * 2);
    const auto pushUnit = [&](std::uint32_t u) {
        out.push_back(static_cast<char>(u & 0xFF));
        out.push_back(static_cast<char>((u >> 8) & 0xFF));
    };
    for (std::size_t i = 0; i < utf8.size();) {
        const auto b0 = static_cast<std::uint8_t>(utf8[i]);
        std::uint32_t cp = 0xFFFD;
        std::size_t len = 1;
        if (b0 < 0x80) {
            cp = b0;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = (b0 & 0x1Fu) << 6 | (static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu);
            len = 2;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = (b0 & 0x0Fu) << 12 | (static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu) << 6 |
                 (static_cast<std::uint8_t>(utf8[i + 2]) & 0x3Fu);
            len = 3;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            cp = (b0 & 0x07u) << 18 | (static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu) << 12 |
                 (static_cast<std::uint8_t>(utf8[i + 2]) & 0x3Fu) << 6 |
                 (static_cast<std::uint8_t>(utf8[i + 3]) & 0x3Fu);
            len = 4;
        }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            pushUnit(0xD800 + (cp >> 10));
            pushUnit(0xDC00 + (cp & 0x3FF));
        } else {
            pushUnit(cp);
        }
    }
    return out;
}

} // namespace text

namespace {

std::string decodeToUtf8(std::string_view bytes, std::vector<std::string>& warnings,
                         RdpFileEncoding& encoding) {
    encoding = RdpFileEncoding::Utf8;
    if (bytes.size() >= 2) {
        const auto b0 = static_cast<std::uint8_t>(bytes[0]);
        const auto b1 = static_cast<std::uint8_t>(bytes[1]);
        if (b0 == 0xFF && b1 == 0xFE) {
            encoding = RdpFileEncoding::Utf16Le;
            return text::utf16LeToUtf8(bytes.substr(2));
        }
        if (b0 == 0xFE && b1 == 0xFF) {
            encoding = RdpFileEncoding::Utf16Le; // regravado no formato do MSTSC
            // UTF-16BE: converte invertendo os pares de bytes.
            std::string swapped;
            swapped.reserve(bytes.size() - 2);
            for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
                swapped.push_back(bytes[i + 1]);
                swapped.push_back(bytes[i]);
            }
            return text::utf16LeToUtf8(swapped);
        }
    }
    if (bytes.size() >= 3 && static_cast<std::uint8_t>(bytes[0]) == 0xEF &&
        static_cast<std::uint8_t>(bytes[1]) == 0xBB && static_cast<std::uint8_t>(bytes[2]) == 0xBF)
        return std::string(bytes.substr(3));
    // Heurística: UTF-16LE sem BOM (comum em exports de ferramentas Windows):
    // muitos bytes nulos em posições ímpares.
    if (bytes.size() >= 4 && bytes[1] == '\0' && bytes[3] == '\0') {
        warnings.emplace_back("arquivo sem BOM interpretado como UTF-16LE");
        encoding = RdpFileEncoding::Utf16Le;
        return text::utf16LeToUtf8(bytes);
    }
    return std::string(bytes);
}

} // namespace

bool RdpFileDocument::hasSignature() const {
    return contains("signature") || contains("signscope");
}

bool RdpFileDocument::removeSignature() {
    const bool had = hasSignature();
    remove("signature");
    remove("signscope");
    return had;
}

RdpFileDocument RdpFileDocument::parse(std::string_view bytes) {
    RdpFileDocument doc;
    const std::string content = decodeToUtf8(bytes, doc.warnings_, doc.sourceEncoding_);

    std::size_t pos = 0;
    std::size_t lineNo = 0;
    while (pos <= content.size()) {
        std::size_t end = content.find('\n', pos);
        if (end == std::string::npos)
            end = content.size();
        std::string_view line(content.data() + pos, end - pos);
        pos = end + 1;
        ++lineNo;
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (line.empty())
            continue;

        // Formato: chave:tipo:valor — o valor pode conter ':'.
        const std::size_t c1 = line.find(':');
        const std::size_t c2 =
            (c1 == std::string_view::npos) ? std::string_view::npos : line.find(':', c1 + 1);
        if (c1 == std::string_view::npos || c2 == std::string_view::npos || c2 != c1 + 2) {
            doc.warnings_.push_back("linha " + std::to_string(lineNo) + " malformada e ignorada");
            continue;
        }
        const char type = line[c1 + 1];
        if (type != 's' && type != 'i' && type != 'b') {
            doc.warnings_.push_back("linha " + std::to_string(lineNo) + ": tipo desconhecido '" +
                                    std::string(1, type) + "'");
            continue;
        }
        RdpFileEntry entry;
        entry.key = std::string(line.substr(0, c1));
        entry.type = type;
        entry.value = std::string(line.substr(c2 + 1));
        doc.entries_.push_back(std::move(entry));
    }
    return doc;
}

const RdpFileEntry* RdpFileDocument::find(std::string_view key) const {
    for (const auto& e : entries_)
        if (text::equalsIgnoreAsciiCase(e.key, key))
            return &e;
    return nullptr;
}

RdpFileEntry* RdpFileDocument::find(std::string_view key) {
    for (auto& e : entries_)
        if (text::equalsIgnoreAsciiCase(e.key, key))
            return &e;
    return nullptr;
}

bool RdpFileDocument::contains(std::string_view key) const {
    return find(key) != nullptr;
}

std::optional<std::string> RdpFileDocument::getString(std::string_view key) const {
    const auto* e = find(key);
    if (e == nullptr)
        return std::nullopt;
    return e->value;
}

std::optional<std::int64_t> RdpFileDocument::getInt(std::string_view key) const {
    const auto* e = find(key);
    if (e == nullptr || e->type != 'i')
        return std::nullopt;
    std::int64_t value = 0;
    const auto* begin = e->value.data();
    const auto* end = begin + e->value.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc() || ptr != end)
        return std::nullopt;
    return value;
}

void RdpFileDocument::setString(std::string_view key, std::string_view value) {
    if (auto* e = find(key)) {
        e->type = 's';
        e->value = std::string(value);
        return;
    }
    entries_.push_back({std::string(key), 's', std::string(value)});
}

void RdpFileDocument::setInt(std::string_view key, std::int64_t value) {
    if (auto* e = find(key)) {
        e->type = 'i';
        e->value = std::to_string(value);
        return;
    }
    entries_.push_back({std::string(key), 'i', std::to_string(value)});
}

void RdpFileDocument::remove(std::string_view key) {
    std::erase_if(entries_, [&](const RdpFileEntry& e) { return text::equalsIgnoreAsciiCase(e.key, key); });
}

std::string RdpFileDocument::serialize(RdpFileEncoding encoding) const {
    std::string utf8;
    for (const auto& e : entries_) {
        utf8 += e.key;
        utf8 += ':';
        utf8 += e.type;
        utf8 += ':';
        utf8 += e.value;
        utf8 += "\r\n";
    }
    if (encoding == RdpFileEncoding::Utf8)
        return utf8;
    std::string out;
    out.push_back(static_cast<char>(0xFF));
    out.push_back(static_cast<char>(0xFE));
    out += text::utf8ToUtf16Le(utf8);
    return out;
}

} // namespace zenor::core
