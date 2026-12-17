#include "clipboard/HtmlFormat.h"

#include <array>
#include <charconv>
#include <system_error>

namespace zenor::clipboard {

namespace {

constexpr std::string_view kStartMarker = "<!--StartFragment-->";
constexpr std::string_view kEndMarker = "<!--EndFragment-->";

// Lê o valor numérico de "Chave:999999" no cabeçalho; -1 se ausente.
long headerValue(std::string_view payload, std::string_view key) {
    const auto pos = payload.find(key);
    if (pos == std::string_view::npos)
        return -1;
    std::size_t i = pos + key.size();
    if (i >= payload.size() || payload[i] != ':')
        return -1;
    ++i;
    long value = -1;
    const auto end = payload.find_first_of("\r\n", i);
    const auto view = payload.substr(i, end == std::string_view::npos ? payload.size() - i : end - i);
    const auto [ptr, ec] = std::from_chars(view.data(), view.data() + view.size(), value);
    if (ec != std::errc())
        return -1;
    (void)ptr;
    return value;
}

} // namespace

std::string wrapCfHtml(std::string_view fragmentUtf8) {
    // Monta primeiro com offsets zerados para medir, depois preenche.
    // Offsets com 10 dígitos fixos mantêm o tamanho do cabeçalho estável.
    const std::string prefix = "Version:0.9\r\n"
                               "StartHTML:0000000000\r\n"
                               "EndHTML:0000000000\r\n"
                               "StartFragment:0000000000\r\n"
                               "EndFragment:0000000000\r\n";
    const std::string htmlOpen = "<html><body>\r\n";
    const std::string htmlClose = "\r\n</body></html>";

    const std::size_t startHtml = prefix.size();
    const std::size_t startFragment = startHtml + htmlOpen.size() + kStartMarker.size();
    const std::size_t endFragment = startFragment + fragmentUtf8.size();
    const std::size_t endHtml = endFragment + kEndMarker.size() + htmlClose.size();

    std::string out;
    out.reserve(endHtml);
    // Offsets com exatamente 10 dígitos (zeros à esquerda): o tamanho do
    // cabeçalho não pode variar depois de medido.
    const auto appendNumbered = [&](const char* label, std::size_t value) {
        std::array<char, 24> digits{};
        const auto [end, ec] = std::to_chars(digits.data(), digits.data() + digits.size(), value);
        const auto length = ec == std::errc() ? static_cast<std::size_t>(end - digits.data()) : 0;
        out += label;
        if (length < 10)
            out.append(10 - length, '0');
        out.append(digits.data(), length);
        out += "\r\n";
    };
    out += "Version:0.9\r\n";
    appendNumbered("StartHTML:", startHtml);
    appendNumbered("EndHTML:", endHtml);
    appendNumbered("StartFragment:", startFragment);
    appendNumbered("EndFragment:", endFragment);
    out += htmlOpen;
    out += kStartMarker;
    out += fragmentUtf8;
    out += kEndMarker;
    out += htmlClose;
    return out;
}

std::string unwrapCfHtml(std::string_view payload) {
    // Remove terminador nulo eventual.
    while (!payload.empty() && payload.back() == '\0')
        payload.remove_suffix(1);
    if (payload.find("StartHTML:") == std::string_view::npos &&
        payload.find(kStartMarker) == std::string_view::npos)
        return {};

    const long start = headerValue(payload, "StartFragment");
    const long end = headerValue(payload, "EndFragment");
    if (start >= 0 && end >= start && static_cast<std::size_t>(end) <= payload.size())
        return std::string(
            payload.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)));

    // Fallback: marcadores.
    const auto ms = payload.find(kStartMarker);
    const auto me = payload.rfind(kEndMarker);
    if (ms != std::string_view::npos && me != std::string_view::npos && me >= ms + kStartMarker.size())
        return std::string(payload.substr(ms + kStartMarker.size(), me - ms - kStartMarker.size()));

    // Fallback final: corpo após o cabeçalho (primeira linha em branco ou '<').
    const auto bodyStart = payload.find('<');
    if (bodyStart != std::string_view::npos)
        return std::string(payload.substr(bodyStart));
    return {};
}

} // namespace zenor::clipboard
