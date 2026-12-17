#include "devices/DriveRedirection.h"

#include <array>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>
#include <utility>

#include <pwd.h>
#include <unistd.h>

namespace zenor::devices {

namespace fs = std::filesystem;

namespace {

// /proc/mounts escapa espaço, tab, \n e \ como \040, \011, \012 e \134.
std::string unescapeMountField(std::string_view field) {
    const auto isOct = [](char c) { return c >= '0' && c <= '7'; };
    std::string out;
    out.reserve(field.size());
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 3 < field.size() && isOct(field[i + 1]) && isOct(field[i + 2]) &&
            isOct(field[i + 3])) {
            const int value = (field[i + 1] - '0') * 64 + (field[i + 2] - '0') * 8 + (field[i + 3] - '0');
            out.push_back(static_cast<char>(value));
            i += 3;
            continue;
        }
        out.push_back(field[i]);
    }
    return out;
}

// O ponto de montagem está diretamente abaixo de 'base' (um nível)?
bool directlyUnder(const std::string& mountPoint, const std::string& base) {
    if (mountPoint.size() <= base.size() + 1 || mountPoint.compare(0, base.size(), base) != 0 ||
        mountPoint[base.size()] != '/')
        return false;
    return mountPoint.find('/', base.size() + 1) == std::string::npos;
}

std::string currentUserName() {
    if (const passwd* pw = ::getpwuid(::getuid()); pw != nullptr && pw->pw_name != nullptr)
        return pw->pw_name;
    if (const char* user = std::getenv("USER"))
        return user;
    return {};
}

bool isWindowsLetter(std::string_view entry) {
    return entry.size() >= 2 && entry[1] == ':' &&
           ((entry[0] >= 'A' && entry[0] <= 'Z') || (entry[0] >= 'a' && entry[0] <= 'z'));
}

fs::path canonicalOrEmpty(const fs::path& path) {
    std::error_code ec;
    auto resolved = fs::canonical(path, ec);
    return ec ? fs::path() : resolved;
}

} // namespace

std::vector<MountedVolume> parseMountedVolumes(std::string_view procMounts, std::string_view user) {
    const std::string u(user);
    std::vector<std::string> bases;
    if (!u.empty()) {
        bases.push_back("/media/" + u);
        bases.push_back("/run/media/" + u);
    }
    bases.emplace_back("/media");
    bases.emplace_back("/mnt");
    std::vector<MountedVolume> out;
    std::set<std::string> seen;
    std::size_t pos = 0;
    while (pos < procMounts.size()) {
        std::size_t end = procMounts.find('\n', pos);
        if (end == std::string_view::npos)
            end = procMounts.size();
        const std::string_view line = procMounts.substr(pos, end - pos);
        pos = end + 1;
        const auto first = line.find(' ');
        if (first == std::string_view::npos)
            continue;
        const auto second = line.find(' ', first + 1);
        const std::string mountPoint = unescapeMountField(line.substr(
            first + 1, second == std::string_view::npos ? std::string_view::npos : second - first - 1));
        for (const auto& base : bases) {
            if (directlyUnder(mountPoint, base) && seen.insert(mountPoint).second) {
                out.push_back({mountPoint, fs::path(mountPoint).filename().string()});
                break;
            }
        }
    }
    return out;
}

std::vector<MountedVolume> currentMountedVolumes() {
    std::ifstream in("/proc/mounts", std::ios::binary);
    if (!in)
        return {};
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parseMountedVolumes(content, currentUserName());
}

DriveEntryInfo classifyDrive(const std::string& entry, const fs::path& home) {
    DriveEntryInfo info;
    info.entry = entry;
    if (entry == "*") {
        info.kind = DriveKind::AllDrives;
        info.sensitive = true;
        return info;
    }
    if (entry == "DynamicDrives") {
        info.kind = DriveKind::LaterDrives;
        info.sensitive = true;
        return info;
    }
    if (isWindowsLetter(entry)) {
        info.kind = DriveKind::WindowsLetter;
        return info;
    }

    const fs::path homeReal = canonicalOrEmpty(home);
    fs::path candidate = entry == "%" ? home : fs::path(entry);
    if (entry.empty() || !candidate.is_absolute()) {
        info.kind = DriveKind::Missing;
        return info;
    }
    const fs::path resolved = canonicalOrEmpty(candidate);
    if (resolved.empty()) {
        // Mesmo inexistente, uma grafia da raiz ("//", "/./") é recusada.
        info.kind = candidate.lexically_normal() == fs::path("/") ? DriveKind::Root : DriveKind::Missing;
        return info;
    }
    info.resolvedPath = resolved;
    if (resolved == fs::path("/")) {
        info.kind = DriveKind::Root;
        return info;
    }
    std::error_code ec;
    if (!fs::is_directory(resolved, ec)) {
        info.kind = DriveKind::Missing;
        return info;
    }
    if (entry == "%" || (!homeReal.empty() && resolved == homeReal)) {
        info.kind = DriveKind::Home;
        info.sensitive = true;
        return info;
    }
    info.kind = DriveKind::Folder;
    return info;
}

std::string deviceNameFor(std::string_view label) {
    // Transliteração dos acentos mais comuns (UTF-8 de 2 bytes, Latin-1).
    static const std::array<std::pair<const char*, char>, 52> kAccents = {{
        {"á", 'a'}, {"à", 'a'}, {"â", 'a'}, {"ã", 'a'}, {"ä", 'a'}, {"å", 'a'}, {"Á", 'A'}, {"À", 'A'},
        {"Â", 'A'}, {"Ã", 'A'}, {"Ä", 'A'}, {"é", 'e'}, {"è", 'e'}, {"ê", 'e'}, {"ë", 'e'}, {"É", 'E'},
        {"È", 'E'}, {"Ê", 'E'}, {"í", 'i'}, {"ì", 'i'}, {"î", 'i'}, {"ï", 'i'}, {"Í", 'I'}, {"Î", 'I'},
        {"ó", 'o'}, {"ò", 'o'}, {"ô", 'o'}, {"õ", 'o'}, {"ö", 'o'}, {"Ó", 'O'}, {"Ô", 'O'}, {"Õ", 'O'},
        {"Ö", 'O'}, {"ú", 'u'}, {"ù", 'u'}, {"û", 'u'}, {"ü", 'u'}, {"Ú", 'U'}, {"Ü", 'U'}, {"ç", 'c'},
        {"Ç", 'C'}, {"ñ", 'n'}, {"Ñ", 'N'}, {"ý", 'y'}, {"Ý", 'Y'}, {"ø", 'o'}, {"Ø", 'O'}, {"æ", 'a'},
        {"Æ", 'A'}, {"ß", 's'}, {"Ò", 'O'}, {"Ù", 'U'},
    }};
    std::string out;
    for (std::size_t i = 0; i < label.size();) {
        const auto c = static_cast<unsigned char>(label[i]);
        if (c < 0x80) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                            c == '-' || c == '_' || c == '.';
            out.push_back(ok ? static_cast<char>(c) : '_');
            ++i;
            continue;
        }
        bool mapped = false;
        for (const auto& [utf8, ascii] : kAccents) {
            const std::string_view seq(utf8);
            if (label.substr(i, seq.size()) == seq) {
                out.push_back(ascii);
                i += seq.size();
                mapped = true;
                break;
            }
        }
        if (mapped)
            continue;
        // Outro caractere multibyte: vira um único "_".
        std::size_t len = 1;
        if ((c & 0xE0) == 0xC0)
            len = 2;
        else if ((c & 0xF0) == 0xE0)
            len = 3;
        else if ((c & 0xF8) == 0xF0)
            len = 4;
        out.push_back('_');
        i += len;
    }
    while (!out.empty() && (out.front() == '_' || out.front() == '.'))
        out.erase(out.begin());
    while (!out.empty() && (out.back() == '_' || out.back() == '.'))
        out.pop_back();
    if (out.size() > 31)
        out.resize(31);
    return out.empty() ? std::string("Pasta") : out;
}

DrivePlan planDrives(const std::vector<std::string>& entries, const fs::path& home,
                     const std::vector<MountedVolume>& volumes, bool confirmed) {
    DrivePlan plan;
    std::set<std::string> usedNames;
    std::set<std::string> usedPaths;
    const auto add = [&](const std::string& label, const fs::path& path) {
        const std::string p = path.string();
        if (!usedPaths.insert(p).second)
            return;
        std::string name = deviceNameFor(label);
        for (int i = 2; !usedNames.insert(name).second; ++i)
            name = deviceNameFor(label) + "_" + std::to_string(i);
        plan.drives.push_back({name, p});
    };

    for (const auto& entry : entries) {
        const auto info = classifyDrive(entry, home);
        switch (info.kind) {
        case DriveKind::Root:
            plan.refused.push_back(entry + ": a raiz do sistema nunca é compartilhada");
            break;
        case DriveKind::WindowsLetter:
            plan.ignored.push_back(entry + ": letra de unidade do Windows (não existe no Linux)");
            break;
        case DriveKind::Missing:
            plan.ignored.push_back(entry + ": pasta inexistente");
            break;
        case DriveKind::Home:
            if (!confirmed)
                plan.refused.push_back(entry + ": a pasta pessoal exige confirmação");
            else
                add("Pessoal", info.resolvedPath);
            break;
        case DriveKind::AllDrives:
            if (!confirmed) {
                plan.refused.push_back("*: todas as unidades exigem confirmação");
                break;
            }
            for (const auto& v : volumes) {
                const auto real = canonicalOrEmpty(v.path);
                if (!real.empty() && real != fs::path("/"))
                    add(v.label, real);
            }
            plan.hotplug = true;
            break;
        case DriveKind::LaterDrives:
            if (!confirmed)
                plan.refused.push_back("DynamicDrives: unidades conectadas depois exigem confirmação");
            else
                plan.hotplug = true;
            break;
        case DriveKind::Folder:
            add(info.resolvedPath.filename().string(), info.resolvedPath);
            break;
        }
    }
    return plan;
}

} // namespace zenor::devices
