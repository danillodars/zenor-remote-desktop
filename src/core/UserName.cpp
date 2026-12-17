#include "core/UserName.h"

namespace zenor::core {

namespace {
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.remove_suffix(1);
    return s;
}
} // namespace

UserIdentity splitUserName(std::string_view input, std::string_view fallbackDomain) {
    UserIdentity id;
    input = trim(input);
    const auto slash = input.find('\\');
    if (slash != std::string_view::npos) {
        id.domain = std::string(trim(input.substr(0, slash)));
        id.user = std::string(trim(input.substr(slash + 1)));
        return id;
    }
    id.user = std::string(input);
    if (input.find('@') == std::string_view::npos)
        id.domain = std::string(trim(fallbackDomain));
    return id;
}

std::string displayUserName(std::string_view user, std::string_view domain) {
    if (domain.empty() || user.find('\\') != std::string_view::npos ||
        user.find('@') != std::string_view::npos)
        return std::string(user);
    return std::string(domain) + "\\" + std::string(user);
}

} // namespace zenor::core
