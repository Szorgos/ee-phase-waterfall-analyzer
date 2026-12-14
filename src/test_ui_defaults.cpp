/**
 * A felület rendszerszintű alapértékei (aq_ui_defaults.hpp) – egységteszt.
 * Ellenőrzi: a fájlformátum értelmezését (megjegyzés, szóköz, CRLF, ismeretlen kulcs és érték, ismétlés), a valódi
 * fájl olvasását (hiányzó, üres, túl nagy), az előtöltő szkript szövegét, és hogy a Pi-telepítő segédszkriptje
 * (tools/pi/ui-defaults.sh) által írt fájlból „low” lesz, más gépen pedig nincs fájl és nincs szkript.
 */
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "aq_ui_defaults.hpp"

#ifndef AQ_SOURCE_DIR
#error "AQ_SOURCE_DIR kell (a CMake adja meg)"
#endif

namespace fs = std::filesystem;

static void writeFile(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

int main() {
    using namespace aq_ui_defaults;
    int fail = 0;
    auto check = [&](bool cond, const char* what) {
        std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
        if (!cond) ++fail;
    };
    auto g = [](const UiDefaults& d) { return d.graphics ? *d.graphics : std::string("(nincs)"); };

    std::printf("=== [1] Értelmezés ===\n");
    check(g(parse("graphics=low\n")) == "low", "graphics=low");
    check(g(parse("graphics=full")) == "full", "graphics=full, sorvég nélkül");
    check(g(parse("# megjegyzés\n\n  graphics = low  \r\n")) == "low", "megjegyzés, üres sor, szóköz, CRLF");
    check(parse("#graphics=low\n").empty(), "megjegyzésbe tett érték nem számít");
    check(parse("graphics=LOW\n").empty(), "nagybetűs érték érvénytelen");
    check(parse("graphics=alacsony\n").empty(), "ismeretlen érték érvénytelen");
    check(parse("graphics\n").empty(), "egyenlőségjel nélküli sor érvénytelen");
    check(parse("grafika=low\n").empty(), "ismeretlen kulcs nem számít");
    check(parse("").empty(), "üres szöveg");
    check(g(parse("graphics=low\ngraphics=full\n")) == "full", "ismétlésnél az utolsó érvényes érték");
    check(g(parse("graphics=low\ngraphics=rossz\n")) == "low", "az érvénytelen ismétlés nem írja felül");

    std::printf("=== [2] Előtöltő szkript ===\n");
    check(initScript(parse("graphics=low")) == "window.__aqDefaults = Object.freeze({graphics:\"low\"});",
          "low → window.__aqDefaults = {graphics:\"low\"}");
    check(initScript(parse("graphics=full")) == "window.__aqDefaults = Object.freeze({graphics:\"full\"});",
          "full → {graphics:\"full\"}");
    check(initScript(parse("graphics=\"});alert(1);//")).empty(), "beinjektált érték: nincs szkript");
    check(initScript(UiDefaults{}).empty(), "üres alapérték: nincs szkript");

    std::printf("=== [3] Fájl olvasása ===\n");
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / ("aq_ui_defaults_" + std::to_string(::getpid()));
    fs::remove_all(root, ec);
    check(readFile((root / "nincs.conf").string()).empty(), "hiányzó fájl: üres");
    writeFile(root / "ures.conf", "");
    check(readFile((root / "ures.conf").string()).empty(), "üres fájl: üres");
    writeFile(root / "jo.conf", "# x\ngraphics=low\n");
    check(g(readFile((root / "jo.conf").string())) == "low", "jó fájl: low");
    writeFile(root / "nagy.conf", "graphics=low\n" + std::string(5000, '#') + "\n");
    check(readFile((root / "nagy.conf").string()).empty(), "4 KiB-nál nagyobb fájl: üres");
    fs::create_directories(root / "mappa.conf");
    check(readFile((root / "mappa.conf").string()).empty(), "mappa a fájl helyén: üres");

    std::printf("=== [4] A Pi-telepítő segédszkriptje (tools/pi/ui-defaults.sh) ===\n");
    const std::string script = std::string(AQ_SOURCE_DIR) + "/tools/pi/ui-defaults.sh";
    writeFile(root / "model-pi", std::string("Raspberry Pi 5 Model B Rev 1.0\0", 31));
    writeFile(root / "model-mas", std::string("Radxa ROCK 5B\0", 14));
    auto runApply = [&](const fs::path& sysroot, const fs::path& model) {
        const std::string cmd = "AQ_SYSROOT='" + sysroot.string() + "' AQ_DT_MODEL='" + model.string() + "' sh '" +
                                script + "' apply >/dev/null";
        return std::system(cmd.c_str()) == 0;
    };
    check(runApply(root / "pi", root / "model-pi"), "Pi-modell: a szkript sikeres");
    const UiDefaults onPi = readFile((root / "pi" / "etc/aqulify/ui-defaults.conf").string());
    check(g(onPi) == "low", "Pi-n a telepítő fájljából graphics=low lesz");
    check(initScript(onPi) == "window.__aqDefaults = Object.freeze({graphics:\"low\"});", "Pi-n a szkript low-t ad át");
    check(runApply(root / "mas", root / "model-mas"), "más modell: a szkript sikeres");
    check(!fs::exists(root / "mas" / "etc"), "más gépen nincs fájl");
    check(initScript(readFile((root / "mas" / "etc/aqulify/ui-defaults.conf").string())).empty(),
          "más gépen nincs előtöltő szkript");

    fs::remove_all(root, ec);
    if (fail) {
        std::printf("TESZT SIKERTELEN (%d hiba)\n", fail);
        return 1;
    }
    std::printf("MINDEN TESZT SIKERES\n");
    return 0;
}
