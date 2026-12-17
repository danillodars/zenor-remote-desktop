#include "terminal/SequenceFilter.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace zenor::terminal {

namespace {

constexpr std::size_t kMaxArgs = 15; // a libvterm tem lugar para 16
constexpr std::size_t kMaxCsi = 512;
constexpr std::size_t kMaxString = 4096;
constexpr std::size_t kMaxClipboard = 1400 * 1024; // 1 MiB em base64
constexpr int kMaxNumber = 9999;

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> out;
    for (;;) {
        const auto at = text.find(separator);
        out.push_back(text.substr(0, at));
        if (at == std::string_view::npos)
            return out;
        text.remove_prefix(at + 1);
    }
}

int number(std::string_view digits, int fallback) {
    if (digits.empty())
        return fallback;
    int n = 0;
    for (const char c : digits)
        n = std::min(kMaxNumber, n * 10 + (c - '0'));
    return n;
}

// Os números com limite; vazio continua vazio (valor padrão).
std::string clamped(std::string_view param) {
    std::string out;
    for (const auto part : split(param, ':')) {
        if (!out.empty() || part.data() != param.data())
            out += ':';
        if (!part.empty())
            out += std::to_string(number(part, 0));
    }
    return out;
}

std::size_t argCount(std::string_view param) {
    return 1 + static_cast<std::size_t>(std::count(param.begin(), param.end(), ':'));
}

constexpr std::string_view kReplacement = "\xEF\xBF\xBD";
constexpr int kMaxCombining = 8;

// As marcas que se somam ao caractere anterior; basta o conjunto usual, para
// uma pilha sem fim delas não prender o emulador.
bool isCombining(char32_t c) {
    return (c >= 0x300 && c <= 0x36F) || (c >= 0x483 && c <= 0x489) || (c >= 0x591 && c <= 0x5BD) ||
           (c >= 0x610 && c <= 0x61A) || (c >= 0x64B && c <= 0x65F) ||
           (c >= 0xE31 && c <= 0xE4E && c != 0xE32) || (c >= 0x1AB0 && c <= 0x1AFF) ||
           (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x200B && c <= 0x200F) || (c >= 0x20D0 && c <= 0x20FF) ||
           (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xE0100 && c <= 0xE01EF);
}

std::size_t utf8Length(unsigned char first) {
    return first < 0x80                    ? 1
           : first >= 0xC2 && first < 0xE0 ? 2
           : (first >> 4) == 14            ? 3
           : first >= 0xF0 && first < 0xF5 ? 4
                                           : 0;
}

} // namespace

// Só caracteres inteiros e válidos chegam à libvterm.
void SequenceFilter::text(std::string_view run, std::string& out) {
    std::size_t i = 0;
    while (!partial_.empty() && i < run.size()) {
        if ((static_cast<unsigned char>(run[i]) & 0xC0) != 0x80) {
            partial_.clear();
            out += kReplacement;
            break;
        }
        partial_ += run[i++];
        if (partial_.size() == utf8Length(static_cast<unsigned char>(partial_[0])))
            character(std::exchange(partial_, {}), out);
    }
    while (i < run.size()) {
        std::size_t end = i;
        while (end < run.size() && static_cast<unsigned char>(run[end]) < 0x80)
            ++end;
        if (end > i) { // ASCII vai em bloco
            out += run.substr(i, end - i);
            combining_ = 0;
            if (run[end - 1] >= 0x20 && run[end - 1] != 0x7F)
                last_ = run[end - 1];
            i = end;
            continue;
        }
        const std::size_t length = utf8Length(static_cast<unsigned char>(run[i]));
        std::size_t have = 1;
        while (have < length && i + have < run.size() &&
               (static_cast<unsigned char>(run[i + have]) & 0xC0) == 0x80)
            ++have;
        if (length != 0 && have < length && i + have == run.size()) {
            partial_ = run.substr(i);
            return;
        }
        if (length == 0 || have < length)
            out += kReplacement;
        else
            character(run.substr(i, length), out);
        i += have;
    }
}

void SequenceFilter::character(std::string_view bytes, std::string& out) {
    const auto byte = [&](std::size_t k) {
        return static_cast<char32_t>(static_cast<unsigned char>(bytes[k]));
    };
    char32_t c = byte(0) & (bytes.size() == 2 ? 0x1FU : bytes.size() == 3 ? 0x0FU : 0x07U);
    for (std::size_t k = 1; k < bytes.size(); ++k)
        c = (c << 6) | (byte(k) & 0x3FU);
    const bool valid = c >= (bytes.size() == 2   ? 0x80U
                             : bytes.size() == 3 ? 0x800U
                                                 : 0x10000U) &&
                       c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF);
    if (!valid) {
        out += kReplacement;
        return;
    }
    if (c < 0xA0) // C1: largura -1 na libvterm, que escreveria antes da linha
        return;
    if (isCombining(c)) {
        if (++combining_ <= kMaxCombining)
            out += bytes;
        return;
    }
    combining_ = 0;
    last_ = bytes;
    out += bytes;
}

std::string SequenceFilter::feed(std::string_view in) {
    std::string out;
    out.reserve(in.size() + 16);
    for (std::size_t i = 0; i < in.size(); ++i) {
        const char ch = in[i];
        const auto c = static_cast<unsigned char>(ch);
        if (state_ == State::Text) {
            const auto next = in.find('\x1b', i);
            const auto run = in.substr(i, next == std::string_view::npos ? next : next - i);
            text(run, out);
            if (next == std::string_view::npos)
                break;
            if (!partial_.empty()) {
                partial_.clear();
                out += kReplacement;
            }
            i = next;
            state_ = State::Escape;
            continue;
        }
        const bool inString = state_ == State::String || state_ == State::StringEscape;
        if (c == 0x18 || c == 0x1A) { // CAN e SUB cancelam
            state_ = State::Text;
            continue;
        }
        if (!inString && c < 0x20 && c != 0x1B) {
            if (c != 0)
                out += ch; // um controle no meio de uma sequência vale na hora
            continue;
        }
        switch (state_) {
        case State::Text:
            break;
        case State::Escape:
            if (c != 0x1B)
                escape(ch, out);
            break;
        case State::Intermediate:
            if (c == 0x1B) {
                state_ = State::Escape;
            } else if (c < 0x30) {
                sequence_ += sequence_.size() < 4 ? std::string(1, ch) : std::string();
            } else {
                state_ = State::Text;
                // Conjuntos de caracteres (linhas do VT100) e o teste de
                // alinhamento. Largura dupla e respostas de 8 bits, não.
                const bool charset = sequence_.size() == 1 &&
                                     std::string_view("()*+").find(sequence_[0]) != std::string_view::npos;
                if (c < 0x7F && (charset || (sequence_ == "#" && ch == '8')))
                    out += "\x1b" + sequence_ + ch;
            }
            break;
        case State::Csi:
            if (c == 0x1B) {
                state_ = State::Escape;
            } else if (c >= 0x40 && c < 0x7F) {
                state_ = State::Text;
                csi(ch, out);
            } else if (c < 0x40 && sequence_.size() <= kMaxCsi) {
                sequence_ += ch;
            }
            break;
        case State::String:
            if (c == 0x07) {
                string(out);
            } else if (c == 0x1B) {
                state_ = State::StringEscape;
            } else if (c >= 0x20 && c != 0x7F && kind_ != 0) {
                const std::size_t limit =
                    kind_ == ']' && sequence_.compare(0, 3, "52;") == 0 ? kMaxClipboard : kMaxString;
                if (sequence_.size() < limit)
                    sequence_ += ch;
                else
                    overflow_ = true;
            }
            break;
        case State::StringEscape:
            if (ch == '\\') {
                string(out);
            } else if (c != 0x1B) {
                state_ = State::Escape; // outra sequência interrompeu a cadeia
                escape(ch, out);
            }
            break;
        }
    }
    return out;
}

void SequenceFilter::escape(char c, std::string& out) {
    const auto u = static_cast<unsigned char>(c);
    sequence_.clear();
    overflow_ = false;
    state_ = State::Text;
    if (c == '[') {
        state_ = State::Csi;
    } else if (c == ']' || c == 'P' || c == 'X' || c == '^' || c == '_') {
        state_ = State::String;
        kind_ = c == ']' || c == 'P' ? c : '\0';
    } else if (u >= 0x20 && u < 0x30) {
        state_ = State::Intermediate;
        sequence_ = c;
    } else if (u >= 0x30 && u < 0x7F) {
        out += '\x1b';
        out += c;
    }
}

void SequenceFilter::csi(char final, std::string& out) {
    std::string_view s = sequence_;
    if (s.size() > kMaxCsi)
        return;
    std::string leader;
    if (!s.empty() && s.front() >= '<' && s.front() <= '?') {
        leader = s.front();
        s.remove_prefix(1);
    }
    const auto end = s.find_first_not_of("0123456789;:");
    const std::string_view params = s.substr(0, end);
    const std::string_view intermediate = end == std::string_view::npos ? std::string_view{} : s.substr(end);
    if (intermediate.size() > 1 || (!intermediate.empty() && intermediate.front() >= '0'))
        return;
    if (leader.empty() && intermediate.empty()) {
        if (final == 'm') {
            sgr(params, out);
            return;
        }
        if (final == 'b') { // REP, usado pelo ncurses; aqui, sem a libvterm
            for (int n = std::max(1, number(params.substr(0, params.find_first_of(";:")), 1)); n > 0; --n)
                out += last_;
            return;
        }
    }
    const auto list = split(params, ';');
    if (final == 'h' || final == 'l') {
        for (const auto p : list) {
            const int mode = number(p.substr(0, p.find(':')), 0);
            if (mode != 69) // margens laterais
                out += "\x1b[" + leader + std::to_string(mode) + std::string(intermediate) + final;
        }
        return;
    }
    out += "\x1b[" + leader;
    std::size_t args = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        args += argCount(list[i]);
        if (args > kMaxArgs)
            break;
        if (i > 0)
            out += ';';
        out += clamped(list[i]);
    }
    out += intermediate;
    out += final;
}

void SequenceFilter::sgr(std::string_view params, std::string& out) const {
    // Mais estilos do que cabem: em várias sequências, sem partir uma cor.
    const auto list = split(params, ';');
    std::string group;
    std::size_t args = 0;
    const auto flush = [&] {
        out += "\x1b[" + group + "m";
        group.clear();
        args = 0;
    };
    bool first = true;
    for (std::size_t i = 0; i < list.size();) {
        std::size_t take = 1;
        if ((list[i] == "38" || list[i] == "48" || list[i] == "58") && i + 1 < list.size())
            take = list[i + 1] == "2" ? 5 : list[i + 1] == "5" ? 3 : 1;
        take = std::min(take, list.size() - i);
        std::size_t count = 0;
        for (std::size_t k = 0; k < take; ++k)
            count += argCount(list[i + k]);
        if (count > kMaxArgs) {
            i += take;
            continue;
        }
        if (args + count > kMaxArgs) {
            flush();
            first = true;
        }
        for (std::size_t k = 0; k < take; ++k) {
            if (!first)
                group += ';';
            first = false;
            group += clamped(list[i + k]);
        }
        args += count;
        i += take;
    }
    if (args > 0)
        flush();
}

void SequenceFilter::string(std::string& out) {
    state_ = State::Text;
    if (overflow_ || kind_ == 0)
        return;
    if (kind_ == 'P') {
        // Só a consulta de estado (DECRQSS); imagens e o resto, não.
        if (sequence_.compare(0, 2, "$q") == 0 && sequence_.size() <= 4)
            out += "\x1bP" + sequence_ + "\x1b\\";
        return;
    }
    const std::string command = sequence_.substr(0, sequence_.find(';'));
    for (const char* known : {"0", "1", "2", "7", "52", "133"}) {
        if (command == known && command.size() < sequence_.size()) {
            out += "\x1b]" + sequence_ + "\x1b\\";
            return;
        }
    }
}

} // namespace zenor::terminal
