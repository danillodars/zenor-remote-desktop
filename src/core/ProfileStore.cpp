#include "core/ProfileStore.h"

#include "core/Paths.h"
#include "core/RdpFileMapper.h"

#include <system_error>

namespace zenor::core {

ProfileStore::ProfileStore(std::filesystem::path baseDir)
    : dir_(baseDir.empty() ? configDirectory() / "connections" : std::move(baseDir)) {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    std::filesystem::permissions(dir_, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, ec);
}

std::string ProfileStore::fileNameFor(const std::string& profileName) {
    std::string out;
    out.reserve(profileName.size());
    for (const char c : profileName) {
        const auto uc = static_cast<unsigned char>(c);
        const bool forbidden = uc < 0x20 || uc == 0x7F || c == '/' || c == '\\' || c == ':' || c == '*' ||
                               c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
        out.push_back(forbidden ? '_' : c); // bytes >= 0x80 (UTF-8) são mantidos
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
        out.pop_back();
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
        out.erase(out.begin());
    if (out.empty())
        out = "conexao";
    // Limite prático de nome de arquivo (255 bytes) com folga para sufixos.
    if (out.size() > 200) {
        out.resize(200);
        // Não corta no meio de um caractere UTF-8.
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80)
            out.pop_back();
        if (!out.empty() && (static_cast<unsigned char>(out.back()) & 0x80) != 0)
            out.pop_back();
    }
    return out + ".rdp";
}

std::optional<RdpFileDocument> ProfileStore::readDocument(const std::filesystem::path& file) {
    const auto bytes = readWholeFile(file);
    if (!bytes)
        return std::nullopt;
    return RdpFileDocument::parse(*bytes);
}

bool ProfileStore::writeDocument(const std::filesystem::path& file, const RdpFileDocument& document,
                                 RdpFileEncoding encoding) {
    return writeFileAtomically(file, document.serialize(encoding));
}

std::vector<ProfileStore::Saved> ProfileStore::listAll() const {
    std::vector<Saved> result;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".rdp")
            continue;
        auto doc = readDocument(entry.path());
        if (!doc)
            continue;
        auto imported = RdpFileMapper::toProfile(*doc);
        if (imported.profile.name.empty())
            imported.profile.name = entry.path().stem().string();
        result.push_back({std::move(imported.profile), std::move(*doc), entry.path()});
    }
    return result;
}

std::optional<ProfileStore::Saved> ProfileStore::findByName(const std::string& name) const {
    for (auto& saved : listAll())
        if (saved.profile.name == name)
            return saved;
    return std::nullopt;
}

std::filesystem::path ProfileStore::save(const ConnectionProfile& profile, const RdpFileDocument* base) {
    ConnectionProfile toSave = profile;
    if (toSave.name.empty())
        toSave.name = toSave.host;

    const auto existing = findByName(toSave.name);
    RdpFileDocument doc;
    if (base != nullptr && !base->empty())
        doc = *base;
    else if (existing)
        doc = existing->document;
    const RdpFileEncoding encoding = doc.empty() ? RdpFileEncoding::Utf8 : doc.sourceEncoding();
    doc = RdpFileMapper::fromProfile(toSave, std::move(doc));

    std::filesystem::path path;
    if (existing) {
        path = existing->file; // atualiza no lugar, mesmo se o nome do arquivo divergir
    } else {
        // Nomes diferentes podem gerar o mesmo arquivo ("a/b" e "a_b"):
        // nunca sobrescrever o favorito de outro nome.
        const std::string fileName = fileNameFor(toSave.name);
        const std::string stem = fileName.substr(0, fileName.size() - 4);
        path = dir_ / fileName;
        std::error_code ec;
        for (int i = 2; std::filesystem::exists(path, ec) && i < 10000; ++i)
            path = dir_ / (stem + " (" + std::to_string(i) + ").rdp");
    }

    if (!writeDocument(path, doc, encoding))
        return {};
    return path;
}

bool ProfileStore::removeByName(const std::string& name) {
    if (const auto existing = findByName(name)) {
        std::error_code ec;
        return std::filesystem::remove(existing->file, ec);
    }
    return false;
}

} // namespace zenor::core
