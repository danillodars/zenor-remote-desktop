#include "input/KeyboardLayouts.h"

#include <array>
#include <vector>

namespace zenor::input {

namespace {

struct LayoutId {
    const char* layout;
    const char* variant; // nullptr = qualquer variante
    std::uint32_t klid;
};

// Correspondência XKB -> KLID do Windows. Entradas com variante vêm antes.
constexpr std::array kLayouts = {
    LayoutId{"us", "intl", 0x00020409},   LayoutId{"us", "alt-intl", 0x00020409},
    LayoutId{"us", "dvorak", 0x00010409}, LayoutId{"us", nullptr, 0x00000409},
    LayoutId{"br", nullptr, 0x00000416},  LayoutId{"pt", nullptr, 0x00000816},
    LayoutId{"es", nullptr, 0x0000040A},  LayoutId{"latam", nullptr, 0x0000080A},
    LayoutId{"de", nullptr, 0x00000407},  LayoutId{"ch", "fr", 0x0000100C},
    LayoutId{"ch", nullptr, 0x00000807},  LayoutId{"at", nullptr, 0x00000407},
    LayoutId{"fr", nullptr, 0x0000040C},  LayoutId{"be", nullptr, 0x0000080C},
    LayoutId{"ca", nullptr, 0x00001009},  LayoutId{"gb", nullptr, 0x00000809},
    LayoutId{"ie", nullptr, 0x00001809},  LayoutId{"it", nullptr, 0x00000410},
    LayoutId{"nl", nullptr, 0x00000413},  LayoutId{"se", nullptr, 0x0000041D},
    LayoutId{"no", nullptr, 0x00000414},  LayoutId{"dk", nullptr, 0x00000406},
    LayoutId{"fi", nullptr, 0x0000040B},  LayoutId{"pl", nullptr, 0x00000415},
    LayoutId{"cz", nullptr, 0x00000405},  LayoutId{"sk", nullptr, 0x0000041B},
    LayoutId{"hu", nullptr, 0x0000040E},  LayoutId{"ru", nullptr, 0x00000419},
    LayoutId{"ua", nullptr, 0x00000422},  LayoutId{"tr", nullptr, 0x0000041F},
    LayoutId{"gr", nullptr, 0x00000408},  LayoutId{"il", nullptr, 0x0000040D},
    LayoutId{"jp", nullptr, 0x00000411},  LayoutId{"kr", nullptr, 0x00000412},
    LayoutId{"ara", nullptr, 0x00000401}, LayoutId{"ro", nullptr, 0x00000418},
    LayoutId{"hr", nullptr, 0x0000041A},  LayoutId{"si", nullptr, 0x00000424},
    LayoutId{"lt", nullptr, 0x00010427},  LayoutId{"lv", nullptr, 0x00000426},
    LayoutId{"ee", nullptr, 0x00000425},  LayoutId{"is", nullptr, 0x0000040F},
};

std::vector<std::string> splitComma(std::string_view text) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (true) {
        const auto end = text.find(',', pos);
        out.emplace_back(
            text.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos));
        if (end == std::string_view::npos)
            break;
        pos = end + 1;
    }
    return out;
}

std::string unquote(std::string_view v) {
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' '))
        v.remove_suffix(1);
    while (!v.empty() && v.front() == ' ')
        v.remove_prefix(1);
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        v = v.substr(1, v.size() - 2);
    return std::string(v);
}

// Valor de "CHAVE=valor" (primeira ocorrência no início de linha).
std::optional<std::string> keyValue(std::string_view text, std::string_view key) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        auto end = text.find('\n', pos);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && line.front() == ' ')
            line.remove_prefix(1);
        if (line.size() > key.size() && line.substr(0, key.size()) == key && line[key.size()] == '=')
            return unquote(line.substr(key.size() + 1));
    }
    return std::nullopt;
}

std::optional<XkbLayout> pick(const std::string& layouts, const std::string& variants, unsigned index) {
    const auto l = splitComma(layouts);
    const auto v = splitComma(variants);
    if (l.empty())
        return std::nullopt;
    const std::size_t i = index < l.size() ? index : 0;
    if (l[i].empty())
        return std::nullopt;
    return XkbLayout{l[i], i < v.size() ? v[i] : std::string()};
}

} // namespace

std::uint32_t windowsLayoutFor(const XkbLayout& layout) {
    for (const auto& entry : kLayouts) {
        if (layout.layout != entry.layout)
            continue;
        if (entry.variant == nullptr || layout.variant == entry.variant)
            return entry.klid;
    }
    return 0;
}

std::uint32_t windowsLayoutForLocale(std::string_view locale) {
    const auto starts = [&](std::string_view prefix) { return locale.substr(0, prefix.size()) == prefix; };
    if (starts("pt_BR"))
        return 0x00000416;
    if (starts("pt"))
        return 0x00000816;
    if (starts("es"))
        return 0x0000040A;
    if (starts("de"))
        return 0x00000407;
    if (starts("fr"))
        return 0x0000040C;
    if (starts("it"))
        return 0x00000410;
    if (starts("en_GB"))
        return 0x00000809;
    if (starts("en"))
        return 0x00000409;
    return 0;
}

std::optional<XkbLayout> parseXkbRulesNames(std::string_view raw, unsigned group) {
    std::vector<std::string> fields;
    std::size_t pos = 0;
    while (pos <= raw.size() && fields.size() < 5) {
        auto end = raw.find('\0', pos);
        if (end == std::string_view::npos)
            end = raw.size();
        fields.emplace_back(raw.substr(pos, end - pos));
        pos = end + 1;
    }
    if (fields.size() < 3)
        return std::nullopt;
    return pick(fields[2], fields.size() > 3 ? fields[3] : std::string(), group);
}

std::optional<XkbLayout> parseGnomeInputSources(std::string_view text) {
    // Procura o primeiro par ('xkb', 'layout+variante').
    const auto key = text.find("'xkb'");
    if (key == std::string_view::npos)
        return std::nullopt;
    const auto open = text.find('\'', key + 5);
    if (open == std::string_view::npos)
        return std::nullopt;
    const auto close = text.find('\'', open + 1);
    if (close == std::string_view::npos)
        return std::nullopt;
    const std::string_view id = text.substr(open + 1, close - open - 1);
    const auto plus = id.find('+');
    XkbLayout out{std::string(id.substr(0, plus)),
                  plus == std::string_view::npos ? std::string() : std::string(id.substr(plus + 1))};
    if (out.layout.empty())
        return std::nullopt;
    return out;
}

std::optional<XkbLayout> parseEtcDefaultKeyboard(std::string_view text) {
    const auto layouts = keyValue(text, "XKBLAYOUT");
    if (!layouts)
        return std::nullopt;
    return pick(*layouts, keyValue(text, "XKBVARIANT").value_or(""), 0);
}

std::optional<XkbLayout> parseKxkbrc(std::string_view text) {
    const auto layouts = keyValue(text, "LayoutList");
    if (!layouts)
        return std::nullopt;
    return pick(*layouts, keyValue(text, "VariantList").value_or(""), 0);
}

} // namespace zenor::input
