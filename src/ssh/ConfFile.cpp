#include "ssh/ConfFile.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace zenor::ssh {

namespace {

std::string escaped(std::string_view value) {
    std::string out;
    for (const char c : value) {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else if (c == '\r')
            out += "\\r";
        else
            out += c;
    }
    return out;
}

std::string unescaped(std::string_view value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            ++i;
            out += value[i] == 'n' ? '\n' : value[i] == 'r' ? '\r' : value[i];
        } else {
            out += value[i];
        }
    }
    return out;
}

void parseLine(ConfRecord& record, const std::string& line) {
    const auto eq = line.find('=');
    const std::string key = eq == std::string::npos ? std::string() : trimmed(line.substr(0, eq));
    if (key.empty() || key.front() == '#' || key.front() == ';')
        record.addRaw(line);
    else
        record.add(key, unescaped(std::string_view(line).substr(eq + 1)));
}

} // namespace

std::string trimmed(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && space(text.back()))
        text.remove_suffix(1);
    return std::string(text);
}

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string line(text.substr(0, end));
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        out.push_back(std::move(line));
        if (end == std::string_view::npos)
            break;
        text.remove_prefix(end + 1);
    }
    return out;
}

std::string ConfRecord::get(std::string_view key, std::string fallback) const {
    for (const auto& [k, v] : lines_)
        if (!k.empty() && k == key)
            return v;
    return fallback;
}

bool ConfRecord::has(std::string_view key) const {
    return std::any_of(lines_.begin(), lines_.end(),
                       [&](const auto& l) { return !key.empty() && l.first == key; });
}

int ConfRecord::getInt(std::string_view key, int fallback) const {
    const std::string v = get(key);
    int out = fallback;
    const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), out);
    return ec == std::errc{} && end == v.data() + v.size() && !v.empty() ? out : fallback;
}

bool ConfRecord::getBool(std::string_view key, bool fallback) const {
    const std::string v = get(key);
    return v.empty() ? fallback : v == "1";
}

std::vector<std::string> ConfRecord::getAll(std::string_view key) const {
    std::vector<std::string> out;
    for (const auto& [k, v] : lines_)
        if (!k.empty() && k == key)
            out.push_back(v);
    return out;
}

void ConfRecord::set(std::string_view key, std::string_view value) {
    for (auto& [k, v] : lines_) {
        if (!k.empty() && k == key) {
            v = value;
            return;
        }
    }
    lines_.emplace_back(key, value);
}

void ConfRecord::setAll(std::string_view key, const std::vector<std::string>& values) {
    remove(key);
    for (const auto& v : values)
        lines_.emplace_back(key, v);
}

void ConfRecord::remove(std::string_view key) {
    std::erase_if(lines_, [&](const auto& l) { return !l.first.empty() && l.first == key; });
}

std::string ConfRecord::toText() const {
    std::string out;
    for (const auto& [k, v] : lines_) {
        if (!k.empty())
            out += k + "=" + escaped(v);
        else
            out += v;
        out += '\n';
    }
    return out;
}

ConfRecord parseConfRecord(std::string_view text) {
    ConfRecord record;
    for (const auto& line : splitLines(text))
        parseLine(record, line);
    return record;
}

std::vector<ConfSection> parseConfSections(std::string_view text) {
    std::vector<ConfSection> out;
    for (const auto& line : splitLines(text)) {
        const std::string t = trimmed(line);
        if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
            out.push_back({t.substr(1, t.size() - 2), {}});
            continue;
        }
        if (t.empty() || out.empty())
            continue;
        parseLine(out.back().record, line);
    }
    return out;
}

std::string confSectionsToText(const std::vector<ConfSection>& sections) {
    std::string out;
    for (const auto& s : sections)
        out += "[" + s.title + "]\n" + s.record.toText() + "\n";
    return out;
}

} // namespace zenor::ssh
