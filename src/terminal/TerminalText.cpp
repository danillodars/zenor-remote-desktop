#include "terminal/TerminalText.h"

#include <algorithm>
#include <array>
#include <cerrno>

#include <iconv.h>

namespace zenor::terminal {

std::u32string toUtf32(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        const std::size_t length = b < 0x80         ? 1
                                   : (b >> 5) == 6  ? 2
                                   : (b >> 4) == 14 ? 3
                                   : (b >> 3) == 30 ? 4
                                                    : 0;
        char32_t c = length == 1 ? b : length == 2 ? b & 0x1FU : length == 3 ? b & 0x0FU : b & 0x07U;
        bool valid = length != 0 && i + length <= s.size();
        for (std::size_t k = 1; valid && k < length; ++k) {
            const auto next = static_cast<unsigned char>(s[i + k]);
            valid = (next & 0xC0) == 0x80;
            c = (c << 6) | (next & 0x3FU);
        }
        if (valid && length > 1)
            valid = c >= (length == 2   ? 0x80U
                          : length == 3 ? 0x800U
                                        : 0x10000U) &&
                    c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF);
        out += valid ? c : U'�';
        i += valid ? length : 1;
    }
    return out;
}

std::string toUtf8(std::u32string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char32_t c : text) {
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
            c = 0xFFFD;
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 63));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 63));
            out += static_cast<char>(0x80 | (c & 63));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 63));
            out += static_cast<char>(0x80 | ((c >> 6) & 63));
            out += static_cast<char>(0x80 | (c & 63));
        }
    }
    return out;
}

std::string displayText(std::string_view utf8, std::size_t maxChars) {
    std::u32string out;
    for (const char32_t c : toUtf32(utf8)) {
        const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0);
        const bool direction = c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) ||
                               (c >= 0x2066 && c <= 0x2069) || c == 0x2028 || c == 0x2029;
        if (control || direction)
            continue;
        if (out.size() >= maxChars)
            break;
        out += c;
    }
    return toUtf8(out);
}

namespace {

bool spaceLike(char32_t c) {
    return c <= 0x20 || c == 0x7F || c == 0xA0 || c == U'"' || c == U'\'' || c == U'`' || c == U'<' ||
           c == U'>' || c == U'|' || c == 0x3000 || (c >= 0x2500 && c <= 0x257F); // molduras do mc e do tmux
}

} // namespace

std::optional<TextLink> linkAt(std::u32string_view line, std::size_t index) {
    if (index >= line.size() || spaceLike(line[index]))
        return std::nullopt;
    std::size_t start = index;
    std::size_t end = index + 1;
    while (start > 0 && !spaceLike(line[start - 1]))
        --start;
    while (end < line.size() && !spaceLike(line[end]))
        ++end;
    std::u32string_view word = line.substr(start, end - start);
    // "(https://exemplo.com)" e "url=https://...": começa no protocolo.
    for (const std::u32string_view scheme : {U"https://", U"http://"}) {
        for (auto at = word.rfind(scheme); at != std::u32string_view::npos;) {
            if (start + at > index)
                break;
            start += at;
            word = word.substr(at);
            // Pontuação final da frase não faz parte; parênteses só se abertos.
            while (word.size() > scheme.size()) {
                const char32_t last = word.back();
                const auto count = [&](char32_t c) { return std::count(word.begin(), word.end(), c); };
                const bool loose = (last == U')' && count(U'(') < count(U')')) ||
                                   (last == U']' && count(U'[') < count(U']')) || last == U'}' ||
                                   last == U'.' || last == U',' || last == U';' || last == U':' ||
                                   last == U'!' || last == U'?' || last == U'*';
                if (!loose)
                    break;
                word.remove_suffix(1);
            }
            if (word.size() == scheme.size() || index >= start + word.size())
                return std::nullopt;
            return TextLink{TextLink::Kind::Web, start, word.size(), toUtf8(word)};
        }
    }
    while (!word.empty() && (word.front() == U'(' || word.front() == U'[')) {
        word.remove_prefix(1);
        ++start;
    }
    while (!word.empty() && std::u32string_view(U".,;:)]!?").find(word.back()) != std::u32string_view::npos)
        word.remove_suffix(1);
    // "arquivo:12" aponta para a linha 12: o caminho vai até os dois-pontos.
    if (const auto colon = word.find(U':'); colon != std::u32string_view::npos)
        word = word.substr(0, colon);
    const bool absolute = word.size() > 1 && word[0] == U'/' && word[1] != U'/';
    const bool home = word.size() > 2 && word[0] == U'~' && word[1] == U'/';
    if ((absolute || home) && index >= start && index < start + word.size())
        return TextLink{TextLink::Kind::Path, start, word.size(), toUtf8(word)};
    return std::nullopt;
}

bool looksLikePasswordPrompt(std::string_view line) {
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t'))
        line.remove_suffix(1);
    if (line.empty() || line.back() != ':')
        return false;
    std::string low(line);
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    for (const char* word :
         {"password", "senha", "passphrase", "passcode", "contraseña", "mot de passe", "passwort",
          "verification code", "código de verificação", "token", "frase secreta", " pin"})
        if (low.find(word) != std::string::npos)
            return true;
    return low == "pin:";
}

std::string PlainTextFilter::feed(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (const char ch : bytes) {
        const auto c = static_cast<unsigned char>(ch);
        switch (state_) {
        case State::Text:
            if (c == 0x1B)
                state_ = State::Escape;
            else if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7F))
                out += ch;
            break;
        case State::Escape:
            if (c == '[')
                state_ = State::Csi;
            else if (c == ']' || c == 'P' || c == 'X' || c == '^' || c == '_')
                state_ = State::String;
            else if (c == '(' || c == ')' || c == '*' || c == '+' || c == '#' || c == '%' || c == ' ')
                state_ = State::Charset;
            else if (c != 0x1B)
                state_ = State::Text;
            break;
        case State::Charset:
            state_ = State::Text;
            break;
        case State::Csi:
            if (c == 0x1B)
                state_ = State::Escape;
            else if (c >= 0x40 && c <= 0x7E)
                state_ = State::Text;
            break;
        case State::String:
            if (c == 0x07 || c == 0x18 || c == 0x1A)
                state_ = State::Text;
            else if (c == 0x1B)
                state_ = State::StringEscape;
            break;
        case State::StringEscape:
            state_ = c == '\\' ? State::Text : State::String;
            break;
        }
    }
    return out;
}

// --- Conjunto de caracteres ------------------------------------------------------

std::unique_ptr<CharsetConverter> CharsetConverter::create(const std::string& charset) {
    const iconv_t none = reinterpret_cast<iconv_t>(-1); // NOLINT
    const iconv_t in = ::iconv_open("UTF-8", charset.c_str());
    if (in == none)
        return nullptr;
    const iconv_t out = ::iconv_open(charset.c_str(), "UTF-8");
    if (out == none) {
        ::iconv_close(in);
        return nullptr;
    }
    std::unique_ptr<CharsetConverter> c(new CharsetConverter);
    c->in_.handle = in;
    c->out_.handle = out;
    return c;
}

CharsetConverter::~CharsetConverter() {
    if (in_.handle != nullptr)
        ::iconv_close(in_.handle);
    if (out_.handle != nullptr)
        ::iconv_close(out_.handle);
}

std::string CharsetConverter::Direction::convert(std::string_view bytes, std::string_view replacement) {
    std::string source = pending + std::string(bytes);
    pending.clear();
    std::string out;
    char* from = source.data();
    std::size_t left = source.size();
    std::array<char, 4096> buffer{};
    while (left > 0) {
        char* to = buffer.data();
        std::size_t room = buffer.size();
        const std::size_t rc = ::iconv(handle, &from, &left, &to, &room);
        const int error = errno;
        out.append(buffer.data(), buffer.size() - room);
        if (rc != static_cast<std::size_t>(-1))
            break;
        if (error == EINVAL) {
            pending.assign(from, left);
            break;
        }
        if (error == EILSEQ) {
            out += replacement;
            // No UTF-8, pula o caractere inteiro que não existe no destino.
            do {
                ++from;
                --left;
            } while (left > 0 && replacement == "?" && (static_cast<unsigned char>(*from) & 0xC0) == 0x80);
        }
    }
    return out;
}

std::string CharsetConverter::toUtf8(std::string_view bytes) {
    return in_.convert(bytes, "\xEF\xBF\xBD");
}

std::string CharsetConverter::fromUtf8(std::string_view text) {
    return out_.convert(text, "?");
}

} // namespace zenor::terminal
