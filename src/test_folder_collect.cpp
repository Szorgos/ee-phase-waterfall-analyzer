/**
 * A linuxos ablak mappás importjának fájlgyűjtője (aq_folder_collect.hpp) – egységteszt valódi fájlrendszeren.
 * Ellenőrzi: kiterjesztés-szűrés (kis/nagybetű), rekurzió almappákba, rejtett bejegyzések és szimbolikus linkek
 * kihagyása (fájl és mappa is), mélységkorlát, darabszám-korlát jelzéssel, nem létező / fájl gyökér.
 */
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>
#include <unistd.h>

#include "aq_folder_collect.hpp"

namespace fs = std::filesystem;

static void touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "Preamp: -3 dB\n";
}

static bool has(const std::vector<std::string>& v, const fs::path& p) {
    for (const auto& s : v)
        if (s == p.string()) return true;
    return false;
}

int main() {
    using namespace aq_import;
    int fail = 0;
    auto check = [&](bool cond, const char* what) {
        std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
        if (!cond) ++fail;
    };

    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / ("aq_folder_collect_" + std::to_string(::getpid()));
    fs::remove_all(root, ec);

    // Felépítés: 3 EQ + 1 WAV + 1 IRS érvényes, a többi kimarad
    touch(root / "a.txt");
    touch(root / "B.CSV");
    touch(root / "jegyzet.pdf");
    touch(root / "nincs_kiterjesztes");
    touch(root / "al" / "c.yaml");
    touch(root / "al" / "mely" / "ir.wav");
    touch(root / "al" / "mely" / "x.IRS");
    touch(root / ".rejtett.txt");
    touch(root / ".git" / "config.txt");
    fs::create_directories(root / "ures_mappa");
    touch(root / "kint" / "kulso.txt");                                   // ide mutat majd egy mappalink
    fs::create_symlink(root / "a.txt", root / "link.txt", ec);
    const bool fileLinkOk = !ec;
    ec.clear();
    fs::create_directory_symlink(root / "kint", root / "al" / "mappalink", ec);
    const bool dirLinkOk = !ec;
    ec.clear();

    std::printf("[1] Szűrés és rekurzió\n");
    auto r = collectImportFiles(root.string());
    check(has(r.files, root / "a.txt"), "a.txt benne van");
    check(has(r.files, root / "B.CSV"), "nagybetűs kiterjesztés (B.CSV) benne van");
    check(has(r.files, root / "al" / "c.yaml"), "almappa: c.yaml");
    check(has(r.files, root / "al" / "mely" / "ir.wav"), "két szint mélyen: ir.wav");
    check(has(r.files, root / "al" / "mely" / "x.IRS"), "IRS benne van");
    check(has(r.files, root / "kint" / "kulso.txt"), "a valódi mappában lévő fájl benne van (egyszer)");
    check(!has(r.files, root / "jegyzet.pdf") && !has(r.files, root / "nincs_kiterjesztes"), "ismeretlen kiterjesztés kimarad");
    check(!has(r.files, root / ".rejtett.txt") && !has(r.files, root / ".git" / "config.txt"), "rejtett fájl és mappa kimarad");
    check(r.files.size() == 6, "pontosan 6 találat");
    check(!r.truncated, "nincs levágás");
    check(std::is_sorted(r.files.begin(), r.files.end()), "rendezett lista");

    std::printf("[2] Szimbolikus linkek\n");
    check(fileLinkOk && !has(r.files, root / "link.txt"), "fájlra mutató link kimarad");
    check(dirLinkOk && !has(r.files, root / "al" / "mappalink" / "kulso.txt"), "mappára mutató linket nem követ");

    std::printf("[3] Mélységkorlát\n");
    FolderCollectLimits lim;
    lim.maxDepth = 1;
    r = collectImportFiles(root.string(), lim);
    check(has(r.files, root / "al" / "c.yaml"), "1. szint még benne van");
    check(!has(r.files, root / "al" / "mely" / "ir.wav"), "a 2. szint már nincs");
    check(r.truncated, "a mélységkorlát jelzi a levágást");

    std::printf("[4] Darabszám-korlát\n");
    lim = {};
    lim.maxFiles = 3;
    r = collectImportFiles(root.string(), lim);
    check(r.files.size() == 3, "legfeljebb 3 fájl");
    check(r.truncated, "a darabkorlát jelzi a levágást");
    lim = {};
    lim.maxFiles = 6;
    r = collectImportFiles(root.string(), lim);
    check(r.files.size() == 6 && !r.truncated, "pontosan a korlátnyi találat: nincs levágás");

    std::printf("[5] Hibás gyökér\n");
    r = collectImportFiles((root / "nincs_ilyen").string());
    check(r.files.empty() && !r.truncated, "nem létező mappa: üres");
    r = collectImportFiles((root / "a.txt").string());
    check(r.files.empty(), "fájl a gyökér helyén: üres");
    r = collectImportFiles((root / "ures_mappa").string());
    check(r.files.empty() && !r.truncated, "üres mappa: üres, nincs levágás");

    std::printf("[6] Kiterjesztés-felismerés\n");
    check(isImportFileName("x.Yml") && isImportFileName("a.b.wav"), "yml / többpontos név");
    check(!isImportFileName(".txt") && !isImportFileName("txt") && !isImportFileName("a.txt.bak"), "csak pont, nincs pont, más végződés");

    fs::remove_all(root, ec);
    std::printf(fail ? "HIBA: %d ellenőrzés nem teljesült\n" : "Minden ellenőrzés rendben\n", fail);
    return fail ? 1 : 0;
}
