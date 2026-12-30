#include "film_folder.hpp"

#include <algorithm>
#include <filesystem>

#include "natural_order.hpp"
#include "video_types.hpp"

namespace ee_analyzer::player {

namespace fs = std::filesystem;

FilmFolder filmFolder(const std::string& path, size_t max, const std::atomic<bool>& cancel) {
    constexpr size_t kMaxEntries = 20000;   // óriási mappánál a szomszédok elmaradnak, a film ettől megy
#ifdef _WIN32
    const size_t cut = path.find_last_of("/\\");
#else
    const size_t cut = path.find_last_of('/');
#endif
    if (cut == std::string::npos || cut + 1 >= path.size()) return {};
    const std::string dir = path.substr(0, cut + 1), name = path.substr(cut + 1);
    std::vector<std::string> names;
    std::error_code ec;
    size_t seen = 0;
    for (fs::directory_iterator it(fs::path(std::u8string(dir.begin(), dir.end())), ec), end; !ec && it != end; it.increment(ec)) {
        if (cancel.load() || ++seen > kMaxEntries) return {};
        const auto u = it->path().filename().u8string();
        std::string n(u.begin(), u.end());
        std::error_code fe;
        if (n.empty() || n[0] == '.' || !isVideoFile(n) || !validUtf8(n) || !it->is_regular_file(fe)) continue;
        names.push_back(std::move(n));
    }
    if (ec) return {};
    std::sort(names.begin(), names.end(), naturalLess);
    const auto me = std::find(names.begin(), names.end(), name);
    if (me == names.end()) return {};
    const size_t at = static_cast<size_t>(me - names.begin());
    const auto [first, last] = windowAround(names.size(), at, max);
    FilmFolder f;
    f.at = at - first;
    for (size_t i = first; i < last; ++i) f.paths.push_back(dir + names[i]);
    return f;
}

} // namespace ee_analyzer::player
