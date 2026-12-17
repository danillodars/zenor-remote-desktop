#include "core/BitmapCacheFile.h"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zenor::core {

namespace fs = std::filesystem;

namespace {

constexpr std::array<unsigned char, 8> kSignature{'R', 'D', 'P', '8', 'b', 'm', 'p', '\0'};
constexpr std::uint32_t kHeaderFlags = 0x00000006; // o valor que o FreeRDP grava
constexpr std::uintmax_t kHeaderSize = 12;
constexpr std::uintmax_t kEntrySize = 12;

bool writeAll(int fd, const unsigned char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = ::write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

// Grava um cache v3 sem entradas, de forma atômica (arquivo temporário +
// rename: um link simbólico no lugar é substituído, nunca seguido).
bool writeEmptyCache(const fs::path& file) {
    const fs::path tmp = file.parent_path() / (file.filename().string() + ".tmp");
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return false;
    std::array<unsigned char, kHeaderSize> header{};
    std::memcpy(header.data(), kSignature.data(), kSignature.size());
    header[8] = static_cast<unsigned char>(kHeaderFlags & 0xFF);
    header[9] = static_cast<unsigned char>((kHeaderFlags >> 8) & 0xFF);
    header[10] = static_cast<unsigned char>((kHeaderFlags >> 16) & 0xFF);
    header[11] = static_cast<unsigned char>((kHeaderFlags >> 24) & 0xFF);
    const bool written = writeAll(fd, header.data(), header.size());
    const bool closed = ::close(fd) == 0;
    if (!written || !closed || std::rename(tmp.c_str(), file.c_str()) != 0) {
        std::error_code ec;
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

} // namespace

bool isValidBitmapCacheV3(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(file, ec)))
        return false;
    const std::uintmax_t size = fs::file_size(file, ec);
    if (ec || size < kHeaderSize)
        return false;

    std::ifstream in(file, std::ios::binary);
    std::array<unsigned char, kHeaderSize> header{};
    if (!in.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size())))
        return false;
    if (std::memcmp(header.data(), kSignature.data(), kSignature.size()) != 0)
        return false; // versão 2 (cache legado) ou lixo

    // Cada entrada precisa caber inteira no arquivo: o FreeRDP lê os pixels
    // das entradas que oferece ao servidor e falha numa entrada cortada.
    std::uintmax_t offset = kHeaderSize;
    while (offset < size) {
        if (size - offset < kEntrySize)
            return false;
        std::array<unsigned char, kEntrySize> entry{};
        in.seekg(static_cast<std::streamoff>(offset));
        if (!in.read(reinterpret_cast<char*>(entry.data()), static_cast<std::streamsize>(entry.size())))
            return false;
        const std::uint32_t width = entry[8] | (entry[9] << 8);
        const std::uint32_t height = entry[10] | (entry[11] << 8);
        if (width == 0 || height == 0)
            return false;
        const std::uintmax_t pixels = 4ULL * width * height;
        offset += kEntrySize;
        if (size - offset < pixels)
            return false;
        offset += pixels;
    }
    return true;
}

bool preparePersistentBitmapCache(const fs::path& file) {
    if (file.empty() || !file.has_parent_path())
        return false;
    std::error_code ec;
    const fs::path dir = file.parent_path();
    fs::create_directories(dir, ec);
    if (ec || !fs::is_directory(dir, ec))
        return false;
    // Pedaços da tela remota: só o usuário lê (versões anteriores criavam 0755).
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace, ec);

    if (!isValidBitmapCacheV3(file)) {
        fs::remove(file, ec); // um link simbólico some sem tocar no alvo
        return writeEmptyCache(file);
    }
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
    return !ec;
}


} // namespace zenor::core
