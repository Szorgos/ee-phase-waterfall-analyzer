/**
 * @file aq_folder_collect.hpp
 * @brief Importálható fájlok rekurzív összegyűjtése egy mappából (a linuxos ablak „Mappa hozzáadása” gombjához).
 *
 * A WebKitGTK fájlválasztója nem tud mappát választani (a `webkitdirectory` hatástalan), ezért a linuxos ablak
 * maga nyit mappaválasztót, és az itt összegyűjtött fájlokat adja át a felületnek, mintha kézzel jelölték volna ki.
 * GTK-tól független, hogy külön tesztelhető legyen.
 *
 * Szabályok: csak normál fájl (szimbolikus link sem fájlként, sem mappaként nem számít), a rejtett (pont-kezdetű)
 * bejegyzések kimaradnak, a kiterjesztés kis- és nagybetűtől független, a mélység és a darabszám korlátos.
 * Az eredmény rendezett (determinisztikus sorrend).
 */
#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace aq_import {

/** Az import által ismert kiterjesztések (a felület IMPORT_EQ_RE / IMPORT_IR_RE mintájával egyezően). */
inline bool isImportFileName(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return false;
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "txt" || ext == "csv" || ext == "yml" || ext == "yaml" || ext == "wav" || ext == "irs";
}

struct FolderCollectLimits {
    size_t maxFiles = 2000;      ///< ennyi találat után megáll (truncated)
    int maxDepth = 8;            ///< a választott mappa = 0. szint; ennél mélyebbre nem megy
    size_t maxEntries = 200000;  ///< bejárt bejegyzések felső korlátja (pl. ha valaki a saját mappáját választja)
};

struct FolderCollectResult {
    std::vector<std::string> files;  ///< abszolút (a megadott gyökérhez képest teljes) útvonalak, rendezve
    bool truncated = false;          ///< valamelyik korlát levágta a listát
};

/** A `root` mappa alatti importálható normál fájlok. Nem létező / nem mappa gyökérnél üres eredmény. */
inline FolderCollectResult collectImportFiles(const std::string& root, const FolderCollectLimits& lim = {}) {
    namespace fs = std::filesystem;
    FolderCollectResult res;
    std::error_code ec;
    const fs::path base(root);
    if (!fs::is_directory(fs::symlink_status(base, ec)) || ec) {
        // A gyökér maga lehet link egy mappára (a felhasználó választotta): azt követjük, a belső linkeket nem
        if (!fs::is_directory(fs::status(base, ec)) || ec) return res;
    }
    fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec);
    if (ec) return res;
    size_t visited = 0;
    for (const fs::recursive_directory_iterator end; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (++visited > lim.maxEntries) {
            res.truncated = true;
            break;
        }
        const fs::path& p = it->path();
        const std::string name = p.filename().string();
        const fs::file_status st = it->symlink_status(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        if (!name.empty() && name[0] == '.') {
            if (fs::is_directory(st)) it.disable_recursion_pending();
            continue;
        }
        if (fs::is_directory(st)) {
            if (it.depth() >= lim.maxDepth) {
                it.disable_recursion_pending();
                res.truncated = true;   // van még mélyebb szint, amit nem nézünk meg
            }
            continue;
        }
        if (!fs::is_regular_file(st) || !isImportFileName(name)) continue;   // link, eszköz, cső stb. kimarad
        if (res.files.size() >= lim.maxFiles) {
            res.truncated = true;
            break;
        }
        res.files.push_back(p.string());
    }
    std::sort(res.files.begin(), res.files.end());
    return res;
}

} // namespace aq_import
