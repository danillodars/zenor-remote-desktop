#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace zenor::input {

// Layout de teclado no vocabulário do XKB ("br" + "abnt2", "us" + "intl").
struct XkbLayout {
    std::string layout;
    std::string variant;
};

// Identificador de layout do Windows (KLID) informado ao servidor na
// conexão, para o layout ativo no Linux (PRD TEC-07). 0 = desconhecido.
[[nodiscard]] std::uint32_t windowsLayoutFor(const XkbLayout& layout);

// Fallback pelo idioma (LANG/LC_ALL), quando não há layout detectável.
[[nodiscard]] std::uint32_t windowsLayoutForLocale(std::string_view locale);

// Fontes do layout ativo:
// Propriedade _XKB_RULES_NAMES da janela raiz do X11 (campos separados por
// NUL: regras, modelo, layouts, variantes, opções) + grupo ativo do XKB.
[[nodiscard]] std::optional<XkbLayout> parseXkbRulesNames(std::string_view raw, unsigned group);
// Saída de "gsettings get org.gnome.desktop.input-sources mru-sources" (ou
// "sources"): [('xkb', 'br'), ('xkb', 'us+intl')]; a primeira é a ativa.
[[nodiscard]] std::optional<XkbLayout> parseGnomeInputSources(std::string_view text);
// /etc/default/keyboard (XKBLAYOUT="br,us", XKBVARIANT="abnt2,").
[[nodiscard]] std::optional<XkbLayout> parseEtcDefaultKeyboard(std::string_view text);
// ~/.config/kxkbrc do KDE (LayoutList=br,us / VariantList=abnt2,).
[[nodiscard]] std::optional<XkbLayout> parseKxkbrc(std::string_view text);

} // namespace zenor::input
