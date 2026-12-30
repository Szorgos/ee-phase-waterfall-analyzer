/**
 * @file pipewire_plugin.cpp
 * @brief Aqulify motor Linuxra (PipeWire).
 *
 * Létrehoz egy "Aqulify" virtuális kimeneti eszközt; ami ide szól, az a DSP láncon át a valódi
 * hangkártyára megy. A felület a WebSocket hídon (127.0.0.1:47810–47814, végső tartalék: 8080) csatlakozik.
 * A beállítások és a konvolver IR a ~/.config/aqulify mappába mentődnek.
 */
#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio_options.hpp"
#include "file_player.hpp"
#include "quiet_mode.hpp"
#include "health_monitor.hpp"
#include "report_sender.hpp"
#include "library_bridge.hpp"
#include "lyrics.hpp"
#include "radio_bridge.hpp"
#include "upnp_bridge.hpp"
#include "streamer_bridge.hpp"
#include "linux_headless.hpp"
#include "linux_default_sink.hpp"
#include "linux_store.hpp"
#include "linux_instance_lock.hpp"
#include "live_upsample.hpp"
#include "load_advisor.hpp"
#include "load_watcher.hpp"
#include "load_advisor_actions.hpp"
#include "media_mpris.hpp"
#include "pair_cli.hpp"
#include "profile_cli.hpp"
#if defined(AQ_HAVE_ALSA)
#include "chain_player_dsp.hpp"
#include "player_output_alsa.hpp"
#include "preload_copy.hpp"
#include "player_output_select.hpp"
#endif
#include "pipewire_sink_node.hpp"
#include "player_output_pw.hpp"
#include "self_path.hpp"
#include "crossover_guard.hpp"
#include "startup_restore.hpp"
#if defined(AQ_HAVE_SYSTEMD)
#include "linux_tray.hpp"
#include "linux_gui_close.hpp"
#endif
#include <unistd.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <dirent.h>
#include <fstream>

extern char** environ;
#include "update_logic.hpp"
#include "ws_bridge.hpp"
#include "visual_source.hpp"

using namespace ee_analyzer;

namespace {

// A GUI (gui5/src/ws/client.ts: DEFAULT_WS_PORTS) ugyanezt a listát próbálja végig
const int kEnginePorts[] = { 47810, 47811, 47812, 47813, 47814, 8080 };

AetherSinkNode* g_node = nullptr;

void onSignal(int) {
    if (g_node) g_node->quit(); // pw_main_loop_quit szignálbiztos (eventfd)
}

bool hasArg(int argc, char** argv, const char* a) {
    for (int i = 1; i < argc; ++i) if (std::strcmp(argv[i], a) == 0) return true;
    return false;
}

std::string jsonEscape(const std::string& in) {
    std::string out;
    for (char c : in) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += buf;
        }
        else out += c;
    }
    return out;
}

// ---------------------------------------------------------------- fizikai kimenet (pactl)
// A pactl kimenete nyelvfüggő ("Sink Input #12" / "12. nyelő-bemenet"), ezért mindig LC_ALL=C-vel hívjuk.

std::string runCapture(const std::string& cmd) {
    std::string out;
    FILE* fp = popen(("LC_ALL=C " + cmd + " 2>/dev/null").c_str(), "re");   // "e": a cső motor felőli vége CLOEXEC
    if (!fp) return out;
    char buf[1024];
    while (fgets(buf, sizeof(buf), fp)) out += buf;
    pclose(fp);
    return out;
}

/** Csak PipeWire/PulseAudio nyelőnevekben előforduló karakterek (shell-injekció ellen). */
bool isSafeSinkName(const std::string& n) {
    if (n.empty() || n.size() > 200) return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-' || c == ':' || c == '+' || c == '@'))
            return false;
    return true;
}

struct SinkInfo { std::string id, name; };

std::vector<SinkInfo> listPhysicalSinks() {
    std::vector<SinkInfo> v;
    const std::string txt = runCapture("pactl list short sinks");
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t eol = txt.find('\n', pos);
        if (eol == std::string::npos) eol = txt.size();
        const std::string line = txt.substr(pos, eol - pos);
        pos = eol + 1;
        const size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) t2 = line.size();
        SinkInfo s{ line.substr(0, t1), line.substr(t1 + 1, t2 - t1 - 1) };
        if (pw_reconnect::isOwnAqulifyNode(s.name) || pw_reconnect::isDummyOrNullSink(s.name) || !isSafeSinkName(s.name))
            continue; // a saját virtuális nyelőnk és a dummy/auto_null nem valódi fizikai cél
        v.push_back(std::move(s));
    }
    // Ha a pactl / pipewire-pulse nem elérhető (pl. minimál headless Raspberry Pi), a natív PipeWire regiszterből soroljuk fel
    if (v.empty() && g_node) {
        for (const auto& sc : g_node->knownPhysicalSinks()) {
            if (!isSafeSinkName(sc.name)) continue;
            v.push_back(SinkInfo{ std::to_string(sc.nodeId), sc.name });
        }
    }
    return v;
}

/** A motor lejátszó streamjének (aqulify_sink_output) sink-input azonosítója és a nyelő, amelyre most szól. */
bool findOwnSinkInput(std::string& sinkInputId, std::string& sinkId) {
    sinkInputId.clear();
    sinkId.clear();
    const std::string txt = runCapture("pactl list sink-inputs");
    std::string curId, curSink;
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t eol = txt.find('\n', pos);
        if (eol == std::string::npos) eol = txt.size();
        std::string line = txt.substr(pos, eol - pos);
        pos = eol + 1;
        const size_t f = line.find_first_not_of(" \t");
        if (f == std::string::npos) continue;
        line = line.substr(f);
        if (line.rfind("Sink Input #", 0) == 0) { curId = line.substr(12); curSink.clear(); }
        else if (line.rfind("Sink: ", 0) == 0) curSink = line.substr(6);
        else if (line.find("node.name = \"aqulify_sink_output\"") != std::string::npos && !curId.empty()) {
            sinkInputId = curId;
            sinkId = curSink;
            return std::all_of(sinkInputId.begin(), sinkInputId.end(), [](char c) { return c >= '0' && c <= '9'; });
        }
    }
    return false;
}

/**
 * A nyelők felhasználónak szóló neve (PipeWire node.description, pl. „Built-in Audio Analog Stereo”) név szerint.
 * Csak megjelenítésre: parancsba soha nem kerül (oda a listPhysicalSinks ellenőrzött neve megy).
 */
std::vector<std::pair<std::string, std::string>> sinkDescriptions() {
    std::vector<std::pair<std::string, std::string>> v;
    const std::string txt = runCapture("pactl list sinks");
    std::string curName;
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t eol = txt.find('\n', pos);
        if (eol == std::string::npos) eol = txt.size();
        std::string line = txt.substr(pos, eol - pos);
        pos = eol + 1;
        const size_t f = line.find_first_not_of(" \t");
        if (f == std::string::npos) continue;
        line = line.substr(f);
        if (line.rfind("Sink #", 0) == 0) curName.clear();
        else if (line.rfind("Name: ", 0) == 0) curName = line.substr(6);
        else if (line.rfind("Description: ", 0) == 0 && !curName.empty()) {
            std::string d = line.substr(13);
            while (!d.empty() && (d.back() == ' ' || d.back() == '\t' || d.back() == '\r')) d.pop_back();
            if (!d.empty() && d.size() <= 200) v.emplace_back(curName, d);
            curName.clear();
        }
    }
    return v;
}

/**
 * A hangkártya fajtája nyelvfüggetlen kulcsként ("speaker", "usb", "hdmi", "bluetooth", "analog" vagy üres);
 * a feliratot a felület állítja össze a választott nyelven (gui_i18n.js: sink.kind.*).
 */
std::string sinkKind(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.find("speaker") != std::string::npos) return "speaker";
    if (lower.find("usb") != std::string::npos) return "usb";
    if (lower.find("hdmi") != std::string::npos) return "hdmi";
    if (lower.find("bluez") != std::string::npos) return "bluetooth";
    if (lower.find("analog") != std::string::npos) return "analog";
    return "";
}

std::string getOutputSinksJson(std::string* outCurrentSink = nullptr) {
    std::string siId, curSinkId;
    const bool hasPactlInput = findOwnSinkInput(siId, curSinkId);
    std::string fallbackActiveName;
    if (!hasPactlInput && g_node) {
        fallbackActiveName = g_node->outputTarget();
        if (fallbackActiveName.empty()) fallbackActiveName = g_node->bestPhysicalSink(linux_store::loadOutputSink());
    }
    std::string currentSinkName;
    std::string json = "[";
    bool first = true;
    const auto descs = sinkDescriptions();
    const auto nativeSinks = g_node ? g_node->knownPhysicalSinks() : std::vector<pw_reconnect::SinkCandidate>{};
    for (const auto& s : listPhysicalSinks()) {
        const bool active = hasPactlInput ? (!curSinkId.empty() && curSinkId == s.id)
                                          : (!fallbackActiveName.empty() && fallbackActiveName == s.name);
        if (active) currentSinkName = s.name;
        std::string desc;
        for (const auto& d : descs)
            if (d.first == s.name) { desc = d.second; break; }
        if (desc.empty()) {
            for (const auto& ns : nativeSinks)
                if (ns.name == s.name && !ns.description.empty()) { desc = ns.description; break; }
        }
        if (!first) json += ",";
        first = false;
        // kind + desc: a felület ezekből építi a feliratot a választott nyelven; a label nyelvfüggetlen tartalék
        json += "{\"id\":\"" + jsonEscape(s.id) + "\",\"name\":\"" + jsonEscape(s.name) + "\",\"kind\":\"" +
                sinkKind(s.name) + "\",\"desc\":\"" + jsonEscape(desc) + "\",\"label\":\"" +
                jsonEscape(desc.empty() ? s.name : desc) + "\",\"active\":" + (active ? "true" : "false") + "}";
    }
    json += "]";
    if (outCurrentSink) *outCurrentSink = currentSinkName;
    return json;
}

/**
 * A DSP kimenetét a megadott fizikai nyelőre irányítja. Csak létező nyelőnévre (vagy régi
 * "speaker"/"usb"/"hdmi" kulcsszóra) visz át; ismeretlen szövegből soha nem lesz parancs.
 * pin: akkor is átviszi, ha már ott szól – így a stream célja rögzül (target.object), és nem követi az
 * alapértelmezett kimenetet (amikor az Aqulify lesz az alapértelmezett, a WirePlumber máshová kötné).
 */
bool applyOutputSink(const std::string& targetSink, bool remember, bool pin = false) {
    if (targetSink.empty()) return false;

    std::string lowerTarget = targetSink;
    std::transform(lowerTarget.begin(), lowerTarget.end(), lowerTarget.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string resolved, resolvedId;
    for (const auto& s : listPhysicalSinks()) {
        if (s.name == targetSink || s.id == targetSink) { resolved = s.name; resolvedId = s.id; break; }
        std::string ln = s.name;
        std::transform(ln.begin(), ln.end(), ln.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool kw = (lowerTarget == "speaker" || lowerTarget == "usb" || lowerTarget == "hdmi") && ln.find(lowerTarget) != std::string::npos;
        if (kw && resolved.empty()) { resolved = s.name; resolvedId = s.id; }
    }
    if (resolved.empty() || !isSafeSinkName(resolved)) return false;
    // A választást a váltás ELŐTT mentjük: a stream újraépítése alatt a kimenetfigyelő szál (defaultThread) rögzítetlennek
    // láthatja a kimenetet, és a mentett célra köti vissza. Utólagos mentésnél ez még a régi eszköz volt, és ott is maradt.
    if (remember) linux_store::saveOutputSink(resolved);

    // Szétválasztott rendszerhang-felmintavételezésnél a playback stream node.dont-reconnect=true tulajdonsággal fut
    // (visszacsatolás-védelem). Kimenetváltáskor ezért nem pactl move-sink-input-tal mozgatjuk, hanem a fő hurokban
    // közvetlenül újraépíttetjük a playback streamet az új fizikai céllal.
    if (g_node && g_node->liveUpsampleDecoupled()) {
        g_node->setPreferredOutput(resolved);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
        while (std::chrono::steady_clock::now() < deadline && g_node->outputTarget() != resolved) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        std::cout << "[PipeWire] Kimeneti eszköz (szétválasztott mód): " << resolved << "\n";
        return true;
    }

    std::string sinkInputId, curSinkId;
    if ((g_node && g_node->mainOutputLocked()) || !findOwnSinkInput(sinkInputId, curSinkId)) {
        // Nincs pactl / pipewire-pulse, a lejátszó stream épp újracsatlakozik, vagy élő keresztváltónál az eszközéhez
        // kötött (a pactl nem mozgathatja): natív PipeWire úton rögzítjük
        if (g_node) {
            if (g_node->outputTarget() != resolved) {
                g_node->switchPlaybackTarget(resolved);
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
                while (std::chrono::steady_clock::now() < deadline && g_node->outputTarget() != resolved) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                std::cout << "[PipeWire] Kimeneti eszköz: " << resolved << "\n";
            } else {
                g_node->setPreferredOutput(resolved);
            }
        }
        return true;
    }

    if (resolvedId == curSinkId) {                    // már ott szól
        // pin: a move-sink-input ugyanarra a nyelőre nem rögzít célt, ezért a metaadatba írjuk (a sink-input
        // száma a PipeWire-csomópont azonosítója; a név ellenőrzött)
        if (pin) {
            const int rc = std::system(("pw-metadata " + sinkInputId + " target.object '" + resolved + "' >/dev/null 2>&1").c_str());
            (void)rc;
        }
        if (g_node) {
            g_node->noteCurrentOutputTarget(resolved);
            g_node->setPreferredOutput(resolved);
        }
        return true;
    }
    const std::string cmd = "LC_ALL=C pactl move-sink-input " + sinkInputId + " '" + resolved + "' >/dev/null 2>&1";
    const bool movedByPactl = (std::system(cmd.c_str()) == 0);
    // Ha a playback stream PW_KEY_TARGET_OBJECT tulajdonsággal lett létrehozva (pl. szétválasztott módból visszatérés
    // vagy újracsatlakozás után), a WirePlumber a régi célon tarthatja a pactl move-sink-input ellenére is: ellenőrizzük,
    // és ha nem mozdult át, a fő hurokban közvetlenül az új PW_KEY_TARGET_OBJECT-tel nyitjuk újra.
    bool actuallyMoved = false;
    if (movedByPactl) {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        std::string siAfter, curAfter;
        actuallyMoved = findOwnSinkInput(siAfter, curAfter) && curAfter == resolvedId;
    }
    if (!actuallyMoved) {
        if (!g_node) return false;
        g_node->switchPlaybackTarget(resolved);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
        while (std::chrono::steady_clock::now() < deadline) {
            std::string siAfter, curAfter;
            if (g_node->outputTarget() == resolved && (!findOwnSinkInput(siAfter, curAfter) || curAfter == resolvedId)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        std::cout << "[PipeWire] Kimeneti eszköz (újracsatlakoztatva): " << resolved << "\n";
    } else {
        std::cout << "[PipeWire] Kimeneti eszköz: " << resolved << " (sink-input #" << sinkInputId << ")\n";
        if (g_node) {
            g_node->noteCurrentOutputTarget(resolved);
            g_node->setPreferredOutput(resolved);
        }
    }
    return true;
}

struct Saver {
    std::mutex* mutex = nullptr;
    ParamData* current = nullptr;
    bool* dirty = nullptr;
    std::chrono::steady_clock::time_point* lastChange = nullptr;
};

void saveTick(void* data, uint64_t) {
    auto* s = static_cast<Saver*>(data);
    ParamData snapshot;
    {
        std::lock_guard<std::mutex> lk(*s->mutex);
        if (!*s->dirty || std::chrono::steady_clock::now() - *s->lastChange < std::chrono::milliseconds(600)) return;
        *s->dirty = false;
        snapshot = *s->current;
    }
    if (!linux_store::saveParams(snapshot))
        std::cerr << "[Beállítások] Figyelem: a " << linux_store::configDir(false) << "/params.bin nem írható.\n";
}

// ---------------------------------------------------------------- PipeWire-beállítások (settings metadata)
// A mintavétel (clock.allowed-rates, clock.force-rate) futás közben állítható; a motor leálláskor visszaállítja az
// eredetit. Csak számot, [ ]-t és vesszőt írunk be (nincs felhasználói szöveg a parancssorban); vesszővel a PipeWire
// 1.6 adja vissza az eredeti listát.

std::string pwSetting(const std::string& key) {
    const std::string txt = runCapture("pw-metadata -n settings 0");
    const std::string tag = "key:'" + key + "' value:'";
    const size_t p = txt.find(tag);
    if (p == std::string::npos) return {};
    const size_t b = p + tag.size(), e = txt.find('\'', b);
    return e == std::string::npos ? std::string() : txt.substr(b, e - b);
}

bool isSafeSettingValue(const std::string& v) {
    return !v.empty() && std::all_of(v.begin(), v.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == ' ' || c == ',' || c == '[' || c == ']'; });
}

void pwSetSetting(const std::string& key, const std::string& value) {
    if (!isSafeSettingValue(value)) return;
    const std::string cmd = "pw-metadata -n settings 0 " + key + " '" + value + "' >/dev/null 2>&1";
    if (std::system(cmd.c_str()) != 0) std::cerr << "[PipeWire] A beállítás nem írható: " << key << "\n";
}

// ---------------------------------------------------------------- hangerő (a kimeneti hangkártyáé)
// A „most szól” sáv csúszkája annak a hangkártyának a hangerejét állítja, amelyre az Aqulify szól (ha van hardveres
// hangereje, azt; a DSP-lánc ettől érintetlen marad). Az érték a pactl százaléka (mint a rendszer hangerő-szabályzójáé).

bool sinkVolume(const std::string& sink, double& level, bool& muted) {
    if (sink.empty() || !isSafeSinkName(sink)) return false;
    const std::string v = runCapture("pactl get-sink-volume '" + sink + "'");   // "Volume: front-left: 65536 / 100% / ..."
    const size_t pct = v.find('%');
    if (pct != std::string::npos) {
        size_t b = pct;
        while (b > 0 && std::isdigit(static_cast<unsigned char>(v[b - 1]))) --b;
        if (b < pct) {
            level = std::atoi(v.substr(b, pct - b).c_str()) / 100.0;
            muted = runCapture("pactl get-sink-mute '" + sink + "'").find("yes") != std::string::npos;
            return true;
        }
    }
    // Tartalék pactl nélkül (WirePlumber wpctl): a csomópont PipeWire node ID-ja alapján
    if (g_node) {
        pw_reconnect::SinkCandidate sc;
        if (g_node->resolvePhysicalSink(sink, sc) && sc.name == sink && sc.nodeId > 0) {
            const std::string w = runCapture("wpctl get-volume " + std::to_string(sc.nodeId));
            if (liveups::parseWpctlVolume(w, level, muted)) return true;
        }
    }
    return false;
}

void setSinkVolume(const std::string& sink, double level, int mute) {
    if (sink.empty() || !isSafeSinkName(sink)) return;
    uint32_t wpNodeId = 0;
    auto resolveNodeId = [&]() -> uint32_t {
        if (wpNodeId == 0 && g_node) {
            pw_reconnect::SinkCandidate sc;
            if (g_node->resolvePhysicalSink(sink, sc) && sc.name == sink) wpNodeId = sc.nodeId;
        }
        return wpNodeId;
    };
    if (level >= 0.0) {
        const int pct = static_cast<int>(std::lround(std::clamp(level, 0.0, 1.0) * 100.0));
        const std::string cmd = "LC_ALL=C pactl set-sink-volume '" + sink + "' " + std::to_string(pct) + "% >/dev/null 2>&1";
        if (std::system(cmd.c_str()) != 0) {
            const uint32_t id = resolveNodeId();
            const std::string wcmd = id > 0 ? ("LC_ALL=C wpctl set-volume " + std::to_string(id) + " " + std::to_string(pct) + "% >/dev/null 2>&1") : std::string();
            if (wcmd.empty() || std::system(wcmd.c_str()) != 0)
                std::cerr << "[PipeWire] A hangerő nem állítható: " << sink << "\n";
        }
    }
    if (mute >= 0) {
        const std::string cmd = "LC_ALL=C pactl set-sink-mute '" + sink + "' " + (mute ? "1" : "0") + " >/dev/null 2>&1";
        if (std::system(cmd.c_str()) != 0) {
            const uint32_t id = resolveNodeId();
            const std::string wcmd = id > 0 ? ("LC_ALL=C wpctl set-mute " + std::to_string(id) + " " + (mute ? "1" : "0") + " >/dev/null 2>&1") : std::string();
            if (wcmd.empty() || std::system(wcmd.c_str()) != 0)
                std::cerr << "[PipeWire] A némítás nem állítható: " << sink << "\n";
        }
    }
}


// ---------------------------------------------------------------- beépített hibajelentés (helyi állapot)

/** A hangkártyák gyári típusneve és formátumai (/proc/asound: cards és az USB-s kártyák stream0 fájlja). */
std::string asoundSummary() {
    auto readCapped = [](const std::string& path, size_t maxBytes) {
        std::ifstream f(path, std::ios::binary);
        std::string s;
        if (!f) return s;
        s.resize(maxBytes);
        f.read(&s[0], static_cast<std::streamsize>(maxBytes));
        s.resize(static_cast<size_t>(f.gcount()));
        return s;
    };
    std::string rawCards = readCapped("/proc/asound/cards", 4096);
    // Az ALSA SOF meghajtók (sof-hda-dsp, sof-soundwire stb.) a 2. sorba (longname) a gép teljes DMI-láncát
    // (gyártó-típus-sorozatszám-alaplap) írják: ezt nem tesszük bele a diagnosztikai állapotba.
    std::string out;
    out.reserve(rawCards.size());
    bool redactNext = false;
    size_t pos = 0;
    while (pos < rawCards.size()) {
        const size_t nl = rawCards.find('\n', pos);
        const size_t end = (nl == std::string::npos) ? rawCards.size() : nl;
        const std::string line = rawCards.substr(pos, end - pos);
        if (redactNext && !line.empty() && (line[0] == ' ' || line[0] == '\t')) {
            out += "                      <dmi>";
            redactNext = false;
        } else {
            out += line;
            redactNext = (line.find("]: sof-") != std::string::npos || line.find("]: SOF") != std::string::npos);
        }
        if (nl != std::string::npos) { out += '\n'; pos = nl + 1; }
        else break;
    }
    if (DIR* d = opendir("/proc/asound")) {
        std::vector<std::string> cards;
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.rfind("card", 0) == 0 && n.size() > 4 && std::isdigit(static_cast<unsigned char>(n[4]))) cards.push_back(n);
        }
        closedir(d);
        std::sort(cards.begin(), cards.end());
        for (const auto& c : cards) {
            const std::string s = readCapped("/proc/asound/" + c + "/stream0", 3072);
            if (!s.empty()) out += "\n--- " + c + "/stream0 ---\n" + s;
        }
    }
    return out;
}

/** A rendszer: a kernel, a gép architektúrája, az asztali környezet (a gép neve NEM). */
std::string systemSectionJson() {
    struct utsname u{};
    std::string os, machine;
    if (uname(&u) == 0) { os = std::string(u.sysname) + " " + u.release; machine = u.machine; }
    std::string distro;
    {
        std::ifstream f("/etc/os-release");
        std::string line;
        while (std::getline(f, line))
            if (line.rfind("PRETTY_NAME=", 0) == 0) { distro = line.substr(12); distro.erase(std::remove(distro.begin(), distro.end(), '"'), distro.end()); }
    }
    const char* de = std::getenv("XDG_CURRENT_DESKTOP");
    const char* st = std::getenv("XDG_SESSION_TYPE");
    return "{\"os\":\"" + jsonEscape(os) + "\",\"machine\":\"" + jsonEscape(machine) + "\",\"distro\":\"" + jsonEscape(distro) +
           "\",\"desktop\":\"" + jsonEscape(de ? de : "") + "\",\"session\":\"" + jsonEscape(st ? st : "") + "\"}";
}

} // namespace

#if defined(AQ_HAVE_SYSTEMD)
/** A felület környezete: a motoré, a grafikus munkamenet változóival a systemd felhasználói példányától. A motor a
 *  Plasma előtt is elindulhat (default.target), ilyenkor a saját környezetéből hiányzik a DISPLAY / WAYLAND_DISPLAY;
 *  ezeket a munkamenet csak később tölti be a systemd-be, ezért kattintáskor kérdezzük le őket. */
std::vector<std::string> guiEnvironment() {
    static const char* const kKeys[] = { "DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_SESSION_TYPE",
                                         "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "DESKTOP_SESSION" };
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) env.emplace_back(*e);
    sd_bus* bus = nullptr;
    char** mgr = nullptr;
    if (sd_bus_open_user(&bus) >= 0) {
        sd_bus_get_property_strv(bus, "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
                                 "org.freedesktop.systemd1.Manager", "Environment", nullptr, &mgr);
        sd_bus_flush_close_unref(bus);
    }
    if (!mgr) return env;
    for (char** m = mgr; *m; ++m) {
        const std::string kv = *m;
        free(*m);
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        const std::string prefix = kv.substr(0, eq + 1);
        if (std::none_of(std::begin(kKeys), std::end(kKeys), [&](const char* k) { return prefix == std::string(k) + "="; }))
            continue;
        env.erase(std::remove_if(env.begin(), env.end(), [&](const std::string& s) { return s.rfind(prefix, 0) == 0; }), env.end());
        env.push_back(kv);
    }
    free(mgr);
    return env;
}

/** A felület megnyitása a tálcáról: az aqulify-gui a motor mappájából (vagy a PATH-ból), a háttérben indul. */
void openGuiFromTray() {
    std::string gui = "aqulify-gui";
    const std::string self = selfExePath();
    const size_t slash = self.rfind('/');
    if (slash != std::string::npos) {
        const std::string candidate = self.substr(0, slash) + "/aqulify-gui";
        if (access(candidate.c_str(), X_OK) == 0) gui = candidate;
    }
    std::thread([gui] {
        std::vector<std::string> env = guiEnvironment();
        const bool graphical = std::any_of(env.begin(), env.end(), [](const std::string& s) {
            return (s.rfind("DISPLAY=", 0) == 0 && s.size() > 8) || (s.rfind("WAYLAND_DISPLAY=", 0) == 0 && s.size() > 16);
        });
        if (!graphical) std::cout << "[Tálca] Nincs grafikus munkamenet (DISPLAY / WAYLAND_DISPLAY): a felület nem nyitható meg.\n";
        std::vector<char*> envp;
        for (auto& s : env) envp.push_back(s.data());
        envp.push_back(nullptr);
        char* const argv[] = { const_cast<char*>(gui.c_str()), nullptr };
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_adddup2(&fa, STDOUT_FILENO, STDERR_FILENO);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34)
        // A felület ne örökölje a motor socketjeit (47810-es WebSocket-port, mDNS): a motor újraindítása
        // után különben a felület tartaná foglalva a portot, és az új motor „másik példányt” jelezne.
        posix_spawn_file_actions_addclosefrom_np(&fa, STDERR_FILENO + 1);
#endif
        pid_t pid = -1;
        const int rc = posix_spawnp(&pid, gui.c_str(), &fa, nullptr, argv, envp.data());
        posix_spawn_file_actions_destroy(&fa);
        if (rc != 0) {
            std::cout << "[Tálca] A felület (" << gui << ") nem indult el: " << std::strerror(rc) << "\n";
            return;
        }
        waitpid(pid, nullptr, 0);
    }).detach();
}
#endif
int main(int argc, char* argv[]) {
    // Párosítás kijelző nélkül (pl. SSH-n): a már futó motortól kér kódot, és kilép (pair_cli.hpp)
    if (hasArg(argc, argv, "--pair")) {
        std::vector<int> pairPorts(std::begin(kEnginePorts), std::end(kEnginePorts));
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], "--port") == 0) pairPorts = { std::atoi(argv[i + 1]) };
        const bool admin = hasArg(argc, argv, "--admin");
        aq_i18n::init();
        return paircli::run(pairPorts, aq_i18n::tr(aq_i18n::Msg::cli_pairStartLinux), stdout, admin);
    }
    // Profilváltás parancsból (profile_cli.hpp): a már futó motornak üzen, és kilép; motort nem indít
    if (const profilecli::Request req = profilecli::parseArgs(std::vector<std::string>(argv, argv + argc)); req.asked) {
        std::vector<int> profilePorts(std::begin(kEnginePorts), std::end(kEnginePorts));
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], "--port") == 0) profilePorts = { std::atoi(argv[i + 1]) };
        aq_i18n::init();
        const profilecli::Result r = profilecli::run(profilePorts, req.name);
        std::fprintf(r.code == profilecli::kOk ? stdout : stderr, "%s\n", profilecli::message(r).c_str());
        return r.code;
    }
    PwDeinitGuard pwDeinit;   // utoljára szűnik meg: a PipeWire lezárása minden más objektum után
    std::cout << "========================================================\n";
    std::cout << " Aqulify • Fázis & Akusztikai Vízesés – Linux motor (PipeWire)\n";
    std::cout << "========================================================\n";

    if (hasArg(argc, argv, "--help") || hasArg(argc, argv, "-h")) {
        std::cout << "Használat: aqulify-engine [opciók]\n"
                     "  --port N         csak ezt a WebSocket portot próbálja (alapból: 47810-47814, majd 8080)\n"
                     "  --listen lan     hálózati távvezérlés bekapcsolása (47820-as port és mDNS hirdető)\n"
                     "  --headless       fej nélküli (kijelző nélküli) párosítási mód kényszerítése\n"
                     "  --pair           párosító kód a telefonhoz a már futó motortól (kijelző nélkül, pl. SSH-n)\n"
                     "  --profile \"Név\"  profil betöltése a már futó motorban; kilépési kód: 0 kész, 1 nem fut, 2 nincs ilyen\n"
                     "                   profil, 3 mérés fut, 4 hiányzik a szűrőfájlja, 5 régebbi motor, 6 nincs válasz, 7 több hasonló név\n"
                     "A motor egy \"Aqulify\" nevű kimeneti hangeszközt hoz létre, és alapértelmezett kimenetnek állítja,\n"
                     "így minden hang a DSP láncon át szól. A rendszer hangerő-paneljén választott hangkártya lesz a DSP kimenete.\n";
        return 0;
    }
    // Beépített hibajelentés: a diagnosztikai mappa és a napló tükre (a jelentés utolsó sorai ebből). A beállítás
    // (errorReports, audio.json) az indításkori visszaállítástól független: kikapcsolva csak az előző futás naplója marad.
    const std::string diagDir = linux_store::configDir(true) + "/diag";
    bool errorReportsSaved = false;
    {
        json::Value v;
        const std::string doc = linux_store::loadAudioOptions();
        if (!doc.empty() && json::parse(doc, v)) errorReportsSaved = audioopt::fromJson(v).errorReports;
    }
    aq::health::LogTee::install(diagDir + "/engine.log", !errorReportsSaved);
    aq::health::Monitor health;
    aq::report::Service reportService;
    // Nyelv (a hangbeállításokban látszó kimenet neve): a felületen választott, különben a munkameneté
    aq_i18n::init();

    // Egyetlen-példány zár (flock): még a PipeWire virtuális eszköz (aqulify_sink) létrehozása előtt!
    // Kilépéskor és összeomláskor is automatikusan felszabadul; eltérő XDG_CONFIG_HOME esetén nem ütközik.
    linux_inst::InstanceLock instLock;
    {
        linux_inst::ExistingInfo ex;
        const std::string lockPath = linux_store::configDir(true) + "/engine.lock";
        if (!instLock.acquire(lockPath, selfExePath(), AQULIFY_VERSION, &ex)) {
            std::cerr << "[Info] Az Aqulify motor már fut (PID " << ex.pid
                      << (ex.exe.empty() ? "" : ", " + ex.exe)
                      << (ex.version.empty() ? "" : ", v" + ex.version)
                      << "); ez a példány (" << selfExePath() << ") nem indul el másodszor.\n";
            if (!ex.exe.empty() && ex.exe != selfExePath()) {
                std::cerr << "[Figyelem] Két eltérő Aqulify-telepítés van a gépen. A régi scriptes telepítés eltávolításához:\n"
                          << "  rm -f ~/.config/systemd/user/aqulify.service ~/.local/bin/aqulify-engine ~/.local/bin/aqulify-gui && "
                          << "systemctl --user daemon-reload && systemctl --user restart aqulify.service\n";
            }
            return 0;
        }
    }

    std::vector<int> ports(std::begin(kEnginePorts), std::end(kEnginePorts));
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--port") == 0) ports = { std::atoi(argv[i + 1]) };

    const bool forceHeadless = hasArg(argc, argv, "--headless");
    bool listenLan = hasArg(argc, argv, "--remote");
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--listen") == 0 && i + 1 < argc && std::strcmp(argv[i + 1], "lan") == 0) {
            listenLan = true;
        }
    }

    std::mutex paramMutex;
    // Indításkori visszaállítás (startup_restore.hpp): a mentett részeket az restore.json szerint állítjuk vissza.
    // Kérdezés (mód „ask”) esetén a felület válaszáig az alapállapot marad, a mentett adat a fájlokban van.
    std::mutex restoreMutex;
    const auto headlessDec = aq::linux_headless::detect(forceHeadless);
    startup_restore::Pref restorePref = startup_restore::parsePref(linux_store::loadRestorePref());
    ParamData savedChain = transparentParams();
    const bool hasChain = linux_store::loadParams(savedChain);
    IrData savedIr;
    const bool hasIr = linux_store::loadIr(savedIr);
    // A mentett több kimenet: a visszaállítás (multi rész) élesíti; az élő keresztváltó kérdés nélkül áll vissza
    // (crossover_guard.hpp), ezért már a PipeWire indítása előtt kell
    multiout::MultiConfig savedMulti;
    std::array<std::string, 3> savedTargets{};
    const bool hasMulti = linux_store::loadMultiOut(savedMulti, savedTargets);
    const bool savedCrossover = hasMulti && xguard::crossoverLive(savedMulti);
    ParamData current = transparentParams();   // az élő lánc (alap, amíg nincs visszaállítás)
    // A legutóbb alkalmazott fokozat a rendszerhang-híd szűrőválasztásához (liveq::liveUpsampleOptions): a `current`
    // fokozata, de a tanácsadó visszavonása a hangopciók élesítése előtt, előre is beírhatja
    std::atomic<int32_t> liveTier{ liveq::kTierNone };
    bool dirty = false;
    auto lastChange = std::chrono::steady_clock::now();

    const bool lowPower = load::isRaspberryPi();
    AetherSinkNode node(48000, lowPower);
    g_node = &node;
#if defined(AQ_HAVE_SYSTEMD)
    LinuxTray tray;   // tálcaikon: a motor az ablak nélkül is fut, a menü: Megnyitás / Kilépés
#endif
    node.params.write(current);
    // Hangszóróvédelem: a visszaálló keresztváltó az első feldolgozott ütemtől él, teljes sávú jel előtte sem szól
    if (savedCrossover && xguard::planStart(restorePref, { hasChain || hasIr, hasMulti, false }, savedCrossover, headlessDec.headless).now.multi) {
        node.setPreferredOutput(linux_store::loadOutputSink());   // a fő kimenet ehhez az eszközhöz kötött
        node.setMultiOutput(savedMulti, savedTargets);
    }

    pwDeinit.armed = true;
    if (!node.start(argc, argv)) {
        std::cerr << "[Hiba] A PipeWire nem érhető el. Fut a pipewire (és a wireplumber) szolgáltatás?\n";
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
#if defined(AQ_HAVE_SYSTEMD)
    // Tálca „Kilépés”: a nyitott felületablak se maradjon motor nélkül. A systemctl stop és a csomagfrissítés
    // újraindítása nem jár ezen az úton, ott az ablak nyitva marad.
    const auto quitFromTray = [] {
        if (const int n = terminateOwnProcesses("aqulify-gui", 500))   // a felület utolsó mentését a motor még megkapja
            std::cout << "[Tálca] Kilépés: bezárási jelzés " << n << " nyitott felületnek.\n";
        if (g_node) g_node->quit();
    };
    if (tray.start({ std::string(aq_i18n::tr(aq_i18n::Msg::tray_open)), std::string(aq_i18n::tr(aq_i18n::Msg::tray_exit)) }, { openGuiFromTray, quitFromTray }))
        std::cout << "[Tálca] A tálcaikon exportálva; a tálcagazda csatlakozását figyeli.\n";
    else
        std::cout << "[Tálca] Nincs session-busz: a motor tálcaikon nélkül fut.\n";
#endif
    std::cout << "[PipeWire] \"Aqulify\" kimeneti eszköz létrehozva (aqulify_sink).\n";

    // Kezdeti kimenet: csak ha a felhasználó korábban választott. Különben a rendszer (WirePlumber)
    // alapértelmezett eszközén marad – nem kényszerítjük pl. a laptop hangszóróra.
    const std::string initialSink = linux_store::loadOutputSink();
    if (!initialSink.empty()) {
        node.setPreferredOutput(initialSink);
        std::thread([initialSink]() {
            for (int i = 0; i < 25; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                if (applyOutputSink(initialSink, false)) break;
            }
        }).detach();
    }

    // Diagnosztikai hangerő-gyorsítótár (szálbiztos atomikus mezők: a s_healthTick nem indít popen-t)
    std::atomic<int> cachedVolPct{-1};
    std::atomic<int> cachedVolMuted{-1};   // -1: ismeretlen, 0: nincs némítva, 1: némítva

    // Az „Aqulify” a rendszer alapértelmezett kimenete (linux_default_sink.hpp): induláskor átáll rá, és ha a
    // felhasználó a rendszer hangerő-paneljén hangkártyát választ, az lesz a DSP kimenete, az alapértelmezett pedig
    // visszaáll az Aqulify-ra – így a hang (és a vízesés, az EQ) nem kerüli meg a DSP-láncot.
    std::mutex defMu;
    std::condition_variable defCv;
    bool defQuit = false;
    uint64_t followAsked = 0, followDone = 0;   // soron kívüli kör kérése és a kiszolgált kérés sorszáma (defMu)
    std::thread defaultThread([&, hasStoredChoice = !initialSink.empty()] {
        uint64_t serving = 0;   // a mostani kör kezdetekor érvényes kérés
        bool startup = true, warned = false;
        int volTick = 0;
        // Telepítéskor „N” (keep_default): amíg a felhasználó maga nem választja az Aqulify-t, nem vesszük át
        const std::string keepFile = linux_store::configDir(false) + "/keep_default";
        std::string seen;   // a legutóbb látott idegen alapértelmezett, amíg a keep_default él
        bool skipped = false;   // élő keresztváltó miatt kihagyott követés
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(defMu);
                followDone = serving;
                defCv.notify_all();
                defCv.wait_for(lk, std::chrono::milliseconds(startup ? 300 : 1000), [&] { return defQuit || followAsked != serving; });
                if (defQuit) return;
                serving = followAsked;
            }
            std::string cur = runCapture("pactl get-default-sink");
            while (!cur.empty() && (cur.back() == '\n' || cur.back() == '\r' || cur.back() == ' ')) cur.pop_back();
            bool viaWpctl = false;
            if (cur.empty()) {
                cur = liveups::parseWpctlInspectProp(runCapture("wpctl inspect @DEFAULT_AUDIO_SINK@"), "node.name");
                viaWpctl = !cur.empty();
            }
            // Élő keresztváltó és hiányzó fő eszköz: a kimenet szándékosan néma, a figyelő nem köti másik hangkártyára
            const bool held = node.mainOutputHeld();
            // Ha se pactl, se wpctl nem érhető el, a natív PipeWire regiszterből akkor is rögzítjük a fizikai célt
            if (cur.empty()) {
                startup = false;
                if (!held && !node.externalExclusiveActive_.load(std::memory_order_acquire)) {
                    const std::string curTarget = node.outputTarget();
                    const int st = node.playbackState.load(std::memory_order_relaxed);
                    const bool streamBroken = (st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED);
                    const bool unpinned = curTarget.empty() || pw_reconnect::isDummyOrNullSink(curTarget);
                    if (streamBroken || unpinned) {
                        const std::string best = node.bestPhysicalSink(linux_store::loadOutputSink());
                        if (!best.empty()) {
                            if (streamBroken) {
                                node.setPreferredOutput(best);
                                node.requestReconnectIfNeeded();
                            } else {
                                node.switchPlaybackTarget(best);
                            }
                        }
                    }
                }
                continue;
            }
            if (cur == "aqulify_sink") {
                // Ha az előző kártya még megvan, a felhasználó választotta; ha eltűnt, a rendszer esett ide magától
                if (!seen.empty()) {
                    for (const auto& s : listPhysicalSinks())
                        if (s.name == seen) { std::remove(keepFile.c_str()); break; }
                    seen.clear();
                }
                startup = false;
                warned = false;
                // Ha az aqulify_sink maradt az alapértelmezett (pl. crash után), ellenőrizzük, hogy a kimeneti
                // stream valódi fizikai hangkártyára van-e kötve (ne ragadjon error-ban vagy auto_null-on)
                if (!held && !node.externalExclusiveActive_.load(std::memory_order_acquire)) {
                    const int st = node.playbackState.load(std::memory_order_relaxed);
                    const std::string curTarget = node.outputTarget();
                    const auto phys = listPhysicalSinks();
                    std::string siId, curSinkId, actualPhysName;
                    const bool hasPactlInput = findOwnSinkInput(siId, curSinkId);
                    if (hasPactlInput) {
                        for (const auto& s : phys)
                            if (s.id == curSinkId) { actualPhysName = s.name; break; }
                    } else if (!curTarget.empty() && !pw_reconnect::isOwnAqulifyNode(curTarget) &&
                               !pw_reconnect::isDummyOrNullSink(curTarget)) {
                        for (const auto& s : phys)
                            if (s.name == curTarget) { actualPhysName = s.name; break; }
                    }
                    const bool streamBroken = (st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED);
                    const bool onDummyOrUnbound = !streamBroken && actualPhysName.empty() && !phys.empty();
                    if (streamBroken || onDummyOrUnbound) {
                        std::string stored = linux_store::loadOutputSink();
                        // Ha a felhasználó még nem választott, a stream saját célja marad (nem a legnagyobb prioritású kártya)
                        if (stored.empty() && std::any_of(phys.begin(), phys.end(), [&](const SinkInfo& s) { return s.name == curTarget; }))
                            stored = curTarget;
                        // Élő keresztváltónál csak a saját eszköze lehet a cél
                        const bool locked = node.mainOutputLocked();
                        std::string best = locked ? node.resolveMainTarget() : node.bestPhysicalSink(stored);
                        if (locked && best.empty()) continue;
                        if (best.empty()) {
                            std::unordered_set<std::string> physSet;
                            for (const auto& s : phys) physSet.insert(s.name);
                            best = pw_reconnect::resolveTargetOrFallback(stored, physSet);
                        }
                        if (!best.empty()) {
                            node.setPreferredOutput(best);
                            if (!streamBroken) applyOutputSink(best, false, true);
                            else node.requestReconnectIfNeeded();
                        }
                    } else if (!actualPhysName.empty() && (curTarget.empty() || pw_reconnect::isDummyOrNullSink(curTarget))) {
                        // A stream már valódi fizikai sinken szól: rögzítsük rá, ne mozgassuk el más kártyára
                        applyOutputSink(actualPhysName, false, true);
                    } else if (!curTarget.empty() && (cachedVolPct.load(std::memory_order_relaxed) < 0 || (++volTick % 10 == 0))) {
                        double lv = 0.0;
                        bool mu = false;
                        if (sinkVolume(curTarget, lv, mu)) {
                            cachedVolPct.store(static_cast<int>(std::lround(lv * 100.0)), std::memory_order_relaxed);
                            cachedVolMuted.store(mu ? 1 : 0, std::memory_order_relaxed);
                        }
                    }
                }
                continue;
            }
            if (viaWpctl) {
                if (node.ownSinkNodeId() == 0) continue;   // még nem jelent meg a regiszterben
            } else {
                if (runCapture("pactl list short sinks").find("\taqulify_sink\t") == std::string::npos) continue;   // még nem látszik
            }
            std::vector<std::string> others;
            for (const auto& s : listPhysicalSinks()) others.push_back(s.name);
            if (access(keepFile.c_str(), F_OK) == 0) {   // csak a DSP kimenete követi az alapértelmezett hangkártyát
                // Élő keresztváltónál nem (a sáv rossz hangszóróra jutna); a kihagyott váltást a kikapcsolása után pótoljuk
                if (node.mainOutputLocked()) {
                    skipped = skipped || cur != seen;
                } else if ((cur != seen || skipped) && std::find(others.begin(), others.end(), cur) != others.end()) {
                    node.setPreferredOutput(cur);
                    if (!applyOutputSink(cur, false, true)) continue;
                    skipped = false;
                }
                seen = cur;
                startup = false;
                continue;
            }
            defsink::Action a = defsink::decide(cur, others, startup, hasStoredChoice);
            // Élő keresztváltó fő kimenetét nem a rendszer alapértelmezett eszköze jelöli ki: a hangpanelen választott kártya
            // csak az alapértelmezettet állítja vissza az Aqulify-ra, a fő kimenet és a mentett kártya marad
            const bool locked = node.mainOutputLocked();
            if (locked) a.dspTarget.clear();
            // A DSP kimenete rögzített célt kap (a választott vagy a megjegyzett hangkártya). Előbb az alapértelmezett
            // áll át: a WirePlumber ekkor a „követő” streameket újrakötné, a saját kimenetünket máshová is
            const std::string pinTarget = !a.dspTarget.empty() ? a.dspTarget
                                        : a.setDefault && (startup || !locked) ? linux_store::loadOutputSink() : "";
            if (!pinTarget.empty()) node.setPreferredOutput(pinTarget);
            if (a.setDefault) {
                bool defOk = false;
                if (!viaWpctl) {
                    defOk = (std::system("LC_ALL=C pactl set-default-sink aqulify_sink >/dev/null 2>&1") == 0);
                }
                if (!defOk) {
                    const uint32_t ownId = node.ownSinkNodeId();
                    if (ownId > 0) {
                        defOk = (std::system(("LC_ALL=C wpctl set-default " + std::to_string(ownId) + " >/dev/null 2>&1").c_str()) == 0);
                    }
                }
                if (defOk) {
                    std::cout << "[PipeWire] Alapértelmezett kimenet: Aqulify (előtte: " << cur << ")\n";
                    warned = false;
                } else if (!warned) {
                    std::cerr << "[PipeWire] Az Aqulify nem állítható be alapértelmezett kimenetnek (pactl / wpctl).\n";
                    warned = true;
                }
            }
            if (!pinTarget.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));   // a WirePlumber újrakötése után
                for (int i = 0; i < 10 && !applyOutputSink(pinTarget, a.remember, true); ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            startup = false;
        }
    });
    struct DefaultStopper {
        std::function<void()> f;
        ~DefaultStopper() { if (f) f(); }
    } defaultStopper{ [&] {
        { std::lock_guard<std::mutex> lk(defMu); defQuit = true; }
        defCv.notify_all();
        if (defaultThread.joinable()) defaultThread.join();
    } };
    // A rendszer kártyaváltását a figyelő legfeljebb 1 s késéssel követi. Ez egy most kezdődő, teljes kört vár meg, hogy a
    // hívó már a váltás utáni kimenetet lássa. Hamis: a kör nem ért véget időben (a híd őrszeme 5 s után jelezne)
    auto settleDefaultFollow = [&] {
        std::unique_lock<std::mutex> lk(defMu);
        const uint64_t mine = ++followAsked;
        defCv.notify_all();
        return defCv.wait_for(lk, std::chrono::seconds(3), [&] { return defQuit || followDone >= mine; }) && !defQuit;
    };

    uint64_t readPos = 0;
    // Túlterhelés-figyelő: nő, ha új impulzusválasz kerül a láncba (a konvolver újraépül; a figyelő beállásnak veszi)
    std::atomic<uint64_t> loadChainEpoch{0};
#if defined(AQ_HAVE_ALSA)
    // A beépített lejátszó közvetlen ALSA-kimenete (kizárólagos mód): ilyenkor a DSP a lejátszó saját láncában fut,
    // és a mérők / a vízesés ebből kapják a jelet (a PipeWire „Aqulify” eszközén nem szól semmi)
    std::unique_ptr<player::ChainPlayerDsp> playerDsp;
    player::SelectablePlayerOutput* playerSel = nullptr;
    player::AlsaPlayerOutput* alsaRaw = nullptr;
    player::FilePlayer* playerFilePlayer = nullptr;
    uint64_t playerReadPos = 0;
    auto playerExclusive = [&]() { return playerSel && playerSel->exclusiveActive(); };
#else
    auto playerExclusive = []() { return false; };
#endif
    BridgeCallbacks cb;
    cb.liveCap = true;   // a rendszerhang és a zónák láncán fut a késési korlát (AetherSinkNode)
    cb.liveLowPower = lowPower;
    cb.playerLongFilter = true;   // M2: a lejátszó saját lánca (ChainPlayerDsp, ALSA) a hosszú EQ-szűrővel fut
    // M1b: a korlát a hangforrás szerint (PipeWire-regiszter; live_source.hpp)
    cb.liveCapActive = [&]() { return node.liveCapActive(); };
    cb.liveCapStatus = [&]() { return node.liveCapStatusJson(); };
    cb.pullAudio = [&](float* lr, size_t maxFrames) {
#if defined(AQ_TEST_HOOKS)
        // Csak tesztfordításban (AQ_TEST_HOOKS): AQ_TEST_STALL_PULL_AFTER=<s> után a híd szála itt beragad (élő próba)
        static const double stallAfter = [] { const char* e = std::getenv("AQ_TEST_STALL_PULL_AFTER"); return e ? std::atof(e) : -1.0; }();
        static const auto t0 = std::chrono::steady_clock::now();
        if (stallAfter >= 0.0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > stallAfter) {
            std::cout << "[Teszt] A híd szála szándékosan beragad (AQ_TEST_STALL_PULL_AFTER).\n";
            for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
        }
#endif
        auto readEngine = [&](float* d, size_t n) { return readTapRing(node.visualizerTap, readPos, d, n); };
#if defined(AQ_HAVE_ALSA)
        const bool dsdDirect = playerFilePlayer && playerFilePlayer->isDopActive();
        const bool excl = !dsdDirect && playerExclusive();
        return pullVisualAudio(dsdDirect, excl, lr, maxFrames,
                               [&](float* d, size_t n) { return readTapRing(playerDsp->tap(), playerReadPos, d, n); }, readEngine);
#else
        return pullVisualAudio(false, false, lr, maxFrames, [](float*, size_t) -> size_t { return 0; }, readEngine);
#endif
    };
    cb.changeSource = [&]() -> change::ChangeSource {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return { nullptr, "dsd" };
        if (playerExclusive()) return playerDsp->dspBypassed() ? change::ChangeSource{ nullptr, "rate" } : change::ChangeSource{ &playerDsp->changeView(), "ok" };
#endif
        return node.chain.dspBypassedForRate() ? change::ChangeSource{ nullptr, "rate" } : change::ChangeSource{ &node.chain.changeView(), "ok" };
    };
    cb.sampleRate = [&]() {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return static_cast<double>(playerFilePlayer->streamRate());
        if (playerExclusive()) return static_cast<double>(playerDsp->sampleRate());
#endif
        return static_cast<double>(node.sampleRate.load());
    };
    cb.getParams = [&]() { std::lock_guard<std::mutex> lk(paramMutex); return current; };
    // A `current` mindig a felhasználó beállítása (ez mentődik); az élő láncot a kapu küldi ki, mérés alatt a mérésit (K1)
    aqulify::room::ParamGate paramGate(paramMutex, current, [&](const ParamData& live) {
        liveTier.store(live.qualityTier);
        node.params.write(live);
#if defined(AQ_HAVE_ALSA)
        if (playerDsp) playerDsp->setParams(live);
#endif
    });
    cb.setParams = [&](const ParamData& p) {
        paramGate.update([&](ParamData& user) {
            user = p;
            dirty = true;
            lastChange = std::chrono::steady_clock::now();
        });
    };
    cb.setMeasureMode = [&](aqulify::room::MeasureBypass mode) { paramGate.setMode(mode); };
    cb.irDelayMs = [&](const ParamData& d) { return 1000.0 * node.chain.irDelaySeconds(d); };
    cb.monoRuntime = [&](int zone, const ParamData& w) -> MonoRuntime {
        if (zone > 0) return zone < multiout::kMaxOutputs ? node.zoneChain(zone).monoRuntime(w) : MonoRuntime{};
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return MonoRuntime{};
        if (playerExclusive()) return playerDsp->monoRuntime(w);
#endif
        return node.chain.monoRuntime(w);
    };
    cb.gainReduction = [&]() {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return 0.0;
        if (playerExclusive()) return playerDsp->gainReductionDb();
#endif
        return node.chain.gainReductionDb();
    };
    cb.bassHarmonics = [&]() {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return -100.0;
#endif
        return node.chain.bassHarmonicsDb();
    };
    cb.harmonicsInput = [&]() -> HarmonicsLive {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return {};
        if (playerExclusive()) return playerDsp->harmonicsInput();
#endif
        return node.chain.harmonicsInput();
    };
    cb.compressorLive = [&]() -> CompressorLive {
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) return {};
        if (playerExclusive()) return playerDsp->compressorLive();
#endif
        return node.chain.compressorLive();
    };

    std::string cachedSinksJson = "[]";
    std::string cachedCurrentSink = "";
    auto lastSinkQuery = std::chrono::steady_clock::time_point{};

    std::string cachedVolumeJson;   // "level/muted" a kimeneti hangkártyáé (üres: nem ismert)
    auto updateSinksCache = [&]() {
        cachedSinksJson = getOutputSinksJson(&cachedCurrentSink);
        double lv = 0.0;
        bool mu = false;
        if (sinkVolume(cachedCurrentSink, lv, mu)) {
            cachedVolPct.store(static_cast<int>(std::lround(lv * 100.0)), std::memory_order_relaxed);
            cachedVolMuted.store(mu ? 1 : 0, std::memory_order_relaxed);
            cachedVolumeJson = ",\"volume\":{\"level\":" + std::to_string(lv) + ",\"muted\":" + (mu ? "true" : "false") + "}";
        } else {
            cachedVolPct.store(-1, std::memory_order_relaxed);
            cachedVolMuted.store(-1, std::memory_order_relaxed);
            cachedVolumeJson.clear();
        }
        lastSinkQuery = std::chrono::steady_clock::now();
    };

    cb.setOutputSink = [&](const std::string& target) {
        if (!applyOutputSink(target, true))
            std::cerr << "[PipeWire] A kért kimenet nem található vagy nem állítható be.\n";
        updateSinksCache();
    };
    // Automatikus profilváltás: a fizikai nyelő, amelyre a DSP kimenete ténylegesen szól (a pw_reconnect tartaléka, a
    // visszatérés és a kézi váltás után is). A híd szála hívja, mint a statusFields-et; legfeljebb 1 s-os gyorsítótár.
    cb.loadAutoProfile = [] { return linux_store::loadAutoProfile(); };
    cb.saveAutoProfile = [](const std::string& doc) { return linux_store::saveAutoProfile(doc); };
    cb.currentOutputDevice = [&]() {
        if (std::chrono::steady_clock::now() - lastSinkQuery > std::chrono::seconds(1)) updateSinksCache();
        autoprofile::OutputDevice d;
        d.key = cachedCurrentSink;
        d.kind = sinkKind(cachedCurrentSink);
        json::Value list;
        if (!d.key.empty() && json::parse(cachedSinksJson, list) && list.type == json::Value::Type::Array) {
            for (const auto& s : list.arr) {
                const json::Value* n = s.get("name");
                if (n && n->stringOr("") == d.key) {
                    if (const json::Value* desc = s.get("desc")) d.desc = desc->stringOr("");
                    break;
                }
            }
        }
        return d;
    };

    // A telepítés módja (csomag, COPR, install.sh): a felület ebből tudja, milyen paranccsal frissíthető a program
    const char* installKind = update::linuxInstallName(update::detectLinuxInstall(selfExePath(), update::realFs()));
    std::cout << "[Frissítés] A telepítés módja: " << installKind << "\n";
    const char* homeEnv = std::getenv("HOME");
    const char* xdgCfg = std::getenv("XDG_CONFIG_HOME");
    const std::string homeStr = homeEnv ? homeEnv : "";
    const std::string cfgBase = (xdgCfg && *xdgCfg) ? std::string(xdgCfg) : (homeStr.empty() ? std::string() : (homeStr + "/.config"));
    const std::string selfExe = selfExePath();
    const linux_inst::DualInstallInfo dualInstall = linux_inst::detectDualInstall(installKind, selfExe, homeStr, cfgBase);
    if (dualInstall.detected) {
        std::cout << "[Figyelem] Két Aqulify-telepítés van a gépen (fut: " << dualInstall.runningKind
                  << " [" << dualInstall.runningPath << "], másik: " << dualInstall.otherKind
                  << " [" << dualInstall.otherPath << "]). A régi scriptes telepítés eltávolítása:\n  "
                  << dualInstall.removeCmd << "\n";
    }
    std::atomic<bool> defaultPortBusy{false};
    const std::string installJsonBase = std::string(",\"install\":\"") + installKind + "\"";
    cb.statusFields = [&]() {
        auto now = std::chrono::steady_clock::now();
        if (now - lastSinkQuery > std::chrono::seconds(2)) {
            updateSinksCache();
        }
        char buf[256];
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive()) {
            std::snprintf(buf, sizeof(buf),
                          "\"platform\":\"linux\",\"source\":\"ALSA exclusive (DoP)\",\"dspActive\":false,\"sr\":%u,\"gr\":0.00",
                          playerFilePlayer->streamRate());
        } else if (playerExclusive()) {
            std::snprintf(buf, sizeof(buf),
                          "\"platform\":\"linux\",\"source\":\"ALSA (kizárólagos)\",\"dspActive\":true,\"sr\":%u,\"gr\":%.2f",
                          playerDsp->sampleRate(), playerDsp->gainReductionDb());
        } else
#else
        if (false) {} else
#endif
        {
            std::snprintf(buf, sizeof(buf),
                          "\"platform\":\"linux\",\"source\":\"PipeWire – Aqulify\",\"dspActive\":%s,\"sr\":%u,\"gr\":%.2f",
                          node.playbackStreaming.load() ? "true" : "false", node.sampleRate.load(),
                          node.chain.gainReductionDb());
        }
        std::string s = buf;
        s += ",\"currentSink\":\"" + jsonEscape(cachedCurrentSink) + "\"";
        s += ",\"outputSinks\":" + cachedSinksJson;
#if defined(AQ_HAVE_ALSA)
        if (playerFilePlayer && playerFilePlayer->isDopActive())
            s += ",\"volume\":{\"level\":1.0,\"muted\":false,\"digital\":false,\"dop\":true}";
        else if (playerExclusive())   // kizárólagos módban a lejátszó digitális hangereje (a PipeWire-eszközé itt nem hat)
            s += ",\"volume\":{\"level\":" + std::to_string(playerDsp->volumeLevel()) + ",\"muted\":" +
                 (playerDsp->volumeMuted() ? "true" : "false") + ",\"digital\":true}";
        else
#endif
            s += cachedVolumeJson;
        s += installJsonBase;
        if (dualInstall.detected) {
            s += dualInstall.statusJsonField();
        } else if (defaultPortBusy.load(std::memory_order_relaxed) || node.hasDuplicateAqulifySink()) {
            s += linux_inst::detectOtherRunningEngine(defaultPortBusy.load(std::memory_order_relaxed),
                                                      node.hasDuplicateAqulifySink(), installKind, selfExe).statusJsonField();
        }
#if defined(AQ_HAVE_SYSTEMD)
        s += std::string(",\"tray\":") + (tray.registered() ? "true" : "false");
#endif
        return s;
    };
    cb.setVolume = [&](double level, int mute) {
#if defined(AQ_HAVE_ALSA)
        if (playerExclusive()) { playerDsp->setVolume(level, mute); return; }
#endif
        setSinkVolume(cachedCurrentSink, level, mute);
        lastSinkQuery = std::chrono::steady_clock::time_point{};   // a következő állapotüzenet már az új értéket mutatja
    };
    std::atomic<bool> claimVolumeActive{ false };
    cb.getVolume = [&](double& level, int& muted) -> bool {
        bool mu = false;
        if (sinkVolume(cachedCurrentSink, level, mu)) {
            muted = mu ? 1 : 0;
            return true;
        }
        return false;
    };
    cb.setIr = [&](IrData&& ir) {
        if (!linux_store::saveIr(ir)) std::cerr << "[Konvolver] Figyelem: az IR nem menthető.\n";
        loadChainEpoch.fetch_add(1, std::memory_order_relaxed);
#if defined(AQ_HAVE_ALSA)
        if (playerDsp) playerDsp->submitIr(IrData(ir));
#endif
        node.chain.submitIr(std::move(ir));
    };
    cb.getIr = [&]() { return node.chain.irCopy(); };
    cb.irFailed = [&]() { return node.chain.convolverBuildFailed(); };
    cb.loadLibraryIr = linux_store::loadLibraryIr;
    cb.saveLibraryIr = linux_store::saveLibraryIr;
    cb.removeLibraryIr = linux_store::removeLibraryIr;
    std::mutex presetMutex;
    std::string presetDoc = linux_store::loadPresets();
    cb.getPresets = [&]() { std::lock_guard<std::mutex> lk(presetMutex); return presetDoc; };
    cb.setPresets = [&](const std::string& doc) {
        std::lock_guard<std::mutex> lk(presetMutex);
        presetDoc = doc;
        if (!linux_store::savePresets(doc)) std::cerr << "[Profilok] Figyelem: a presets.json nem írható.\n";
    };
    cb.magicDiagJson = [&]() {
        {
            std::lock_guard<std::mutex> lk(paramMutex);
            if (!(current.has(kFlagMagic) && current.magicAmount > 0.0f)) return std::string();
        }
        magic::MagicDiag d;
        return node.chain.magicDiag(d) ? magic::diagToJson(d) : std::string();
    };
    // A gépen szóló lejátszó (MPRIS): „most szól” és vezérlés a felületről és a távirányítóról
    media::MprisSession mediaSession;
    mediaSession.start();
    // A beépített lejátszó (2.x): az „Aqulify” eszközre játszik, így a hang a DSP-láncon át szól. Amíg van betöltött
    // szám, a „most szól” és a vezérlés ezt mutatja; utána ismét a gépen futó lejátszót (MPRIS).
    player::PwPlayerOutput* pwPlayerRaw = nullptr;
#if defined(AQ_HAVE_ALSA)
    // Kizárólagos módban (beállítás: exclusive) közvetlenül az ALSA-eszközre, a lejátszó saját DSP-láncán át
    {
        std::lock_guard<std::mutex> lk(paramMutex);
        playerDsp = std::make_unique<player::ChainPlayerDsp>(current);
    }
    auto alsaOut = std::make_unique<player::AlsaPlayerOutput>();
    alsaOut->setExclusiveDsp(playerDsp.get());
    alsaRaw = alsaOut.get();   // a jelút állapotához (natív DSD és formátuma)
    auto pwOut = std::make_unique<player::PwPlayerOutput>("aqulify_sink");
    pwPlayerRaw = pwOut.get();
    auto selOut = std::make_unique<player::SelectablePlayerOutput>(std::move(pwOut), std::move(alsaOut));
    selOut->setBeforeFallbackToSharedHook([&node]() {
        // Működő közvetlen ALSA lezárása után a WirePlumbernek idő kell a DAC visszavételéhez:
        // kérjük az újracsatlakozást, és legfeljebb ~1,2 s-ig megvárjuk, amíg a fizikai kimenet újra kész.
        node.requestReconnectIfNeeded();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1200);
        while (std::chrono::steady_clock::now() < deadline && !node.hasReadyPhysicalOutput()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
        }
    });
    playerSel = selOut.get();
    player::preload::removeStale();   // egy korábbi, összeomlott futás ott maradt másolatai (élő motoréhoz nem nyúl)
    player::FilePlayer filePlayer(std::move(selOut));
    filePlayer.setInputModifiedSink(
        [](void* ctx, bool m) noexcept { static_cast<player::ChainPlayerDsp*>(ctx)->setInputModified(m); },
        playerDsp.get());
    // Új szám: a Kompresszor a felvétel átlagát elölről méri, a lejátszó saját láncában és a közös (PipeWire-) láncban is
    struct TrackStart { player::ChainPlayerDsp* own; AetherChain* shared; } trackStart{ playerDsp.get(), &node.chain };
    filePlayer.setTrackStartSink(
        [](void* ctx) noexcept {
            const auto* c = static_cast<const TrackStart*>(ctx);
            c->own->newTrack();
            c->shared->newTrack();
        },
        &trackStart);
    playerFilePlayer = &filePlayer;
#else
    auto pwOut = std::make_unique<player::PwPlayerOutput>("aqulify_sink");
    pwPlayerRaw = pwOut.get();
    player::preload::removeStale();   // egy korábbi, összeomlott futás ott maradt másolatai (élő motoréhoz nem nyúl)
    player::FilePlayer filePlayer(std::move(pwOut));
    filePlayer.setTrackStartSink([](void* ctx) noexcept { static_cast<AetherChain*>(ctx)->newTrack(); }, &node.chain);
#endif
    // Zene közben a zenetár magától induló bejárása és a frissítéskeresés vár (mindig); a memória védelme az „Audiofil úri huncutság”
    // kapcsolóé. A két háttérmunka előtt jön létre, így utánuk szűnik meg: a szálaik innen kérdezik, mennyit várjanak.
    player::QuietMode quiet(filePlayer);
    // Zenetár (2.x): a mentett zenei mappák, különben a Zene mappa; a bejárás a háttérben indul
    library::MusicLibrary musicLibrary;
    musicLibrary.setHoldCheck([&quiet] { return quiet.backgroundWait(); });
    vercheck::Checker versionChecker;   // a híd előtt jön létre, így utána szűnik meg; lent indul
    versionChecker.setHoldCheck([&quiet] { return quiet.backgroundWait(); });
    std::atomic<bool> measuring{ false };   // szól-e épp mérőjel (a lánc mérési módban)
    {
        const auto base = cb.setMeasureMode;
        cb.setMeasureMode = [&, base](aqulify::room::MeasureBypass mode) {
            measuring = mode != aqulify::room::MeasureBypass::Off;
            quiet.setMeasuring(measuring);
            if (base) base(mode);
        };
    }
    // A lejátszási napló (3c2, stats.json): a sor előtt, mert a sor mérőszála a megszűnéséig hívhatja
    player::PlayStats playStats([](const std::string& doc) {
        if (!linux_store::saveStats(doc)) std::cerr << "[Lejátszó] Figyelem: a stats.json nem írható.\n";
    });
    playStats.load(linux_store::loadStats());
    // Telefonos zeneátvitel gyorsítótára (4b)
    player::PhoneCache phoneCache(linux_store::configDir(true) + "/phone-cache");
    // Videó a sorban (video_controller.hpp): a képet a felület játssza, a hangja az aqulify_sink-re megy. A sor előtt jön
    // létre, mert a sor a megszűnéséig hívja; a sort és a rádiót a visszahívások csak futás közben érik el.
    player::VideoStore videoStore([](const std::string& doc) {
        if (!linux_store::saveVideos(doc)) std::cerr << "[Videó] Figyelem: a videos.json nem írható.\n";
    });
    videoStore.load(linux_store::loadVideos());
    std::function<void()> beforeVideo;
    player::PlayQueue* queueForVideo = nullptr;
    player::VideoController::Config videoCfg;
    videoCfg.send = [relay = cb.relay](uint64_t client, const std::string& text) { relay->sendTo(client, text); };
    videoCfg.refuse = [&] { return std::string(measuring ? "measuring" : ""); };   // a mérőjelre és a felvételbe film ne szóljon
    videoCfg.beforePlay = [&] { if (beforeVideo) beforeVideo(); };
    videoCfg.silenced = [&] { if (!filePlayer.isPlaying()) node.requestQuietFlush(); };
    videoCfg.ended = [&](uint64_t token) { if (queueForVideo) queueForVideo->videoEnded(token); };
    videoCfg.failed = [&](uint64_t token, bool fatal) { if (queueForVideo) queueForVideo->videoFailed(token, fatal); };
    videoCfg.inputPeak = [&] { return static_cast<double>(node.takeInputPeak()); };
    std::function<void()> nightZones;   // a zónák lánca is megkapja; lent kap értéket
    videoCfg.night = [&](bool on) {
        paramGate.setNight(on);
        if (nightZones) nightZones();
    };
    videoCfg.nightLimiter = [&] { return paramGate.nightLimiter(); };
    player::VideoController videoCtl(videoStore, videoCfg);
    // Lejátszási sor (3b): a zenetár azonosítóival; a queue.json-ból visszaáll, de magától nem indul el
    player::PlayQueue playQueue(
        filePlayer, [&](const std::string& id, std::string& path) -> bool {
            if (id.rfind("p_", 0) == 0) {
                if (phoneCache.resolve(id, path)) return true;
                cb.send("{\"type\":\"phone_track_demand\",\"id\":\"" + media::jsonEscape(id) + "\"}");
                return phoneCache.waitForTrack(id, std::chrono::milliseconds(2500), path);
            }
            if (player::VideoStore::isVideoId(id)) return videoStore.resolve(id, path);
            return musicLibrary.trackPath(id, path);
        },
        [](const std::string& doc) {
            if (!linux_store::saveQueue(doc)) std::cerr << "[Lejátszó] Figyelem: a queue.json nem írható.\n";
        });
    queueForVideo = &playQueue;
    playQueue.setVideoOutput(&videoCtl);
    playQueue.restore(linux_store::loadQueue());
    cb.videoHost = [&](uint64_t client, const std::string& type, const json::Value& msg) { videoCtl.hostMessage(client, type, msg); };
    cb.videoHostGone = [&](uint64_t client) { videoCtl.hostGone(client); };
    cb.videoSet = [&](const json::Value& msg, bool remote) { videoCtl.set(msg, remote); };
    cb.videoList = [&](uint64_t client) { videoCtl.sendList(client); };
    cb.videoStateJson = [&](bool remote, bool guest) { return videoCtl.stateJson(remote, guest); };
    cb.videoVersion = [&] { return videoCtl.version(); };
    cb.compressorTouched = [&] { videoCtl.compressorTouched(); };
    // Lejátszási listák (3c): a motor tárolja (playlists.json)
    player::PlaylistStore playlists([](const std::string& doc) {
        if (!linux_store::savePlaylists(doc)) std::cerr << "[Lejátszó] Figyelem: a playlists.json nem írható.\n";
    });
    playlists.load(linux_store::loadPlaylists());
    // Okos listák (3c2): az alaplisták az első induláskor, a felület nyelvén; a napló a sor mérőjéből
    playQueue.setPlayedCallback([&](const std::string& id) { playStats.record(id); });
    playlists.seedOnce(library::defaultSmartLists(aq_i18n::code()));
    library::relocalizeDefaultSmartLists(playlists, aq_i18n::code());   // korábban más nyelven magolt nevek
    // Dalszöveg a szóló fájl mellől vagy a címkéjéből (saját szálon olvas, a lejátszás nem vár rá)
    lyrics::LyricsService lyricsService;
    // „Most szól”: a szüneteltetett / véget ért helyi szám nem takarja el a közben szóló másik lejátszót (pl. TIDAL)
    media::SourcePicker mediaPick;
    auto mediaUsePlayer = [&](const media::Info& ext) {
        const media::Info v = videoCtl.info();
        quiet.setOtherPlaying(ext.playing || v.playing);
        return mediaPick.usePlayer(v.available || filePlayer.hasTrack(), v.playing || filePlayer.isPlaying(), ext.available, ext.playing);
    };
    cb.mediaJson = [&]() {
        const media::Info ext = mediaSession.snapshot();
        if (!mediaUsePlayer(ext)) return media::toJson(ext);
        media::Info m = playQueue.mediaInfo();
        lyricsService.annotate(m);
        return media::toJson(m);
    };
    cb.mediaCommand = [&](const std::string& action, double value) {
        const media::Info ext = mediaSession.snapshot();
        // (bezárt ablak után a sor videója várhat: más lejátszó híján a „lejátszás” azt folytatja)
        if (mediaUsePlayer(ext) || (!ext.available && playQueue.videoWaiting())) playQueue.command(action, value);
        else mediaSession.command(action == "stop" ? "pause" : action, value);   // más lejátszót csak szüneteltetünk
    };
    cb.mediaArt = [&](const std::string& id, std::string& mime, std::string& bytes, std::string& url) {
        if (filePlayer.art(id, mime, bytes)) return true;
        return mediaSession.art(id, mime, bytes, url);
    };
    cb.mediaLyrics = [&](const std::string& id) { return lyricsService.reply(id); };
    auto openFile = [&](const std::string& path, std::string& error) {
        if (!filePlayer.open(path, &error)) {
            std::cerr << "[Lejátszó] " << path << ": " << error << "\n";
            return false;
        }
        std::cout << "[Lejátszó] Szól: " << path << "\n";
        return true;
    };
    cb.playerOpen = [&, openFile](const std::string& path, std::string& error) {
        // Videó közben előbb az áll le; a híd szála nem várhat rá, ezért a fájlt a sor szála nyitja meg
        if (playQueue.runAfterVideo([openFile, path] { std::string e; openFile(path, e); })) return true;
        return openFile(path, error);
    };
    cb.playerOpenBypass = [&](const std::string& path, std::string& error) {
        if (!filePlayer.open(path, &error, 0, /*bypassUpsample=*/true)) {
            std::cerr << "[Lejátszó/Mérés] " << path << ": " << error << "\n";
            return false;
        }
        std::cout << "[Lejátszó/Mérés] Mérőjel (felmintavételezés megkerülve): " << path << "\n";
        return true;
    };
    cb.playerStop = [&] { filePlayer.stop(); };
    cb.speakClaimCode = [&](const std::string& code, const std::string& lang) -> bool {
        // RAII hangerő-őrző: hiba, megszakítás vagy kivétel esetén is visszaállítja az eredeti hangerőt
        claim_audio::ClaimVolumeGuard volGuard(cb.getVolume, cb.setVolume, &claimVolumeActive);
        const std::string tmpWav = "/tmp/aq-claim-" + bridge_detail::randomHex(8) + ".wav";
        struct TmpCleanup {
            std::string p;
            ~TmpCleanup() { if (!p.empty()) std::remove(p.c_str()); }
        } cleanup{ tmpWav };

        const std::string exePath = selfExePath();
        const std::string exeDir = exePath.empty() ? std::string() : std::filesystem::path(exePath).parent_path().string();
        const std::vector<std::string> roots = claim_audio::defaultAudioSearchRoots(exeDir);
        const int durMs = claim_audio::buildCodeWav(code, lang, roots, tmpWav);
        if (durMs <= 0) {
            std::cerr << "[Headless] A számjegy-hangminták nem találhatók.\n";
            return false;
        }
        std::string err;
        if (!filePlayer.open(tmpWav, &err, 0, /*bypassUpsample=*/true)) {
            std::cerr << "[Headless] A beállítási kód hangja nem játszható le: " << err << "\n";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(durMs + 300));
        filePlayer.stop();
        return true;
    };
    // Szobamérés: mikrofonfelvétel PipeWire-rel (room/mic_capture_pipewire.hpp)
    cb.makeMicCapture = [] { return aqulify::room::createMicCapture(); };
    cb.micCalDir = [] { return linux_store::configDir(true) + "/mic-cal"; };   // K2: kalibrációtár
    cb.measurementsDir = [] { return linux_store::configDir(true) + "/measurements"; };   // N8: a szobamérések megőrzése
    // Média-hivatkozás (URL) megnyitása: csak grafikus munkamenetben (DISPLAY / WAYLAND_DISPLAY)
    const char* disp = std::getenv("DISPLAY");
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if ((disp && *disp) || (wayland && *wayland)) {
        cb.openUrl = [](const std::string& u) -> bool {
            pid_t pid = -1;
            char* const argv[] = {
                const_cast<char*>("xdg-open"),
                const_cast<char*>(u.c_str()),
                nullptr
            };
            posix_spawn_file_actions_t fa;
            posix_spawn_file_actions_init(&fa);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34)
            // A megnyitott alkalmazás (böngésző stb.) ne örökölje a motor socketjeit (lásd openGuiFromTray)
            posix_spawn_file_actions_addclosefrom_np(&fa, STDERR_FILENO + 1);
#endif
            const int rc = posix_spawnp(&pid, "xdg-open", &fa, nullptr, argv, environ);
            posix_spawn_file_actions_destroy(&fa);
            if (rc != 0) {
                return false;
            }
            std::thread([pid]() {
                waitpid(pid, nullptr, 0);
            }).detach();
            return true;
        };
        // Van-e alkalmazás a protokollhoz (pl. "tidal" → a SONE vagy más TIDAL-kliens, "spotify" → Spotify): az
        // xdg-mime alapértelmezett kezelője (a Flatpak- és Snap-alkalmazások exportált .desktop fájljaival is)
        cb.hasUrlHandler = [](const std::string& scheme) -> bool {
            // A protokollnév a parancssorba kerül: csak kisbetű, legfeljebb 20 karakter
            if (scheme.empty() || scheme.size() > 20) return false;
            for (char ch : scheme)
                if (ch < 'a' || ch > 'z') return false;
            const std::string cmd = "xdg-mime query default x-scheme-handler/" + scheme + " 2>/dev/null";
            FILE* f = popen(cmd.c_str(), "re");
            if (!f) return false;
            char buf[256] = {};
            const bool got = std::fgets(buf, sizeof(buf), f) != nullptr;
            pclose(f);
            return got && std::strstr(buf, ".desktop") != nullptr;
        };
    }
    {
        musicLibrary.setCacheStorage([] { return linux_store::loadLibraryCache(); },
                                     [](const std::string& doc) {
                                         if (!linux_store::saveLibraryCache(doc))
                                             std::cerr << "[Zenetár] Figyelem: a library-cache.json nem írható.\n";
                                     });
        musicLibrary.setRoots(library::startupRoots(linux_store::loadLibrary(), library::MusicLibrary::defaultMusicDir()));
    }
    library::attachLibrary(cb, musicLibrary, playQueue, playlists, playStats, [](const std::string& doc) {
        if (!linux_store::saveLibrary(doc)) std::cerr << "[Zenetár] Figyelem: a library.json nem írható.\n";
    }, &phoneCache, &videoStore);
    player::MarkStore marks([](const std::string& doc) {
        if (!linux_store::saveMarks(doc)) std::cerr << "[Lejátszó] Figyelem: a marks.json nem írható.\n";
    });
    marks.load(linux_store::loadMarks());
    library::attachPlayback(cb, musicLibrary, playQueue, marks, &videoStore);
    // Internetrádió: a felhasználó állomáslistája (radio.json); a lejátszás a beépített lejátszón, a DSP-láncon át
    radio::StationStore radioStations([](const std::string& doc) {
        if (!linux_store::saveRadio(doc)) std::cerr << "[Rádió] Figyelem: a radio.json nem írható.\n";
    });
    radioStations.load(linux_store::loadRadio());
    radio::RadioController radioCtl(filePlayer, radioStations);
    radio::attachRadio(cb, radioCtl, radioStations);
    // Helyi zene / rádió / UPnP indítása előtt minden éppen szóló külső lejátszót (MPRIS) szüneteltetünk,
    // és megszakítjuk az esetlegesen még csatlakozó internetrádiót, így nem szólhat két zene egymásra.
    filePlayer.setBeforePlayCallback([&]() {
        radioCtl.cancelPendingIfExternal();
        mediaSession.pauseAllPlaying();
        videoCtl.stopForOther();   // rádió, UPnP, mérőjel: a videó előbb leáll
    });
    // Ha a film ennyi idő alatt sem állt le, a zene, a rádió, az UPnP és a mérőjel nem indul rá
    filePlayer.setPlayGate([&] { return std::string(videoCtl.running() ? "stop_timeout" : ""); });
    beforeVideo = [&] {
        radioCtl.stop();
        mediaSession.pauseAllPlaying();
    };
    cb.loadRemote = [] { return linux_store::loadRemote(); };
    cb.saveRemote = [](const std::string& doc) { return linux_store::saveRemote(doc); };
    cb.localKey = bridge_key::engineProvider();
    cb.loadTargets = [] { return linux_store::loadRemoteTargets(); };
    cb.saveTargets = [](const std::string& doc) { return linux_store::saveRemoteTargets(doc); };
    // Ablak bezárása „Bezárás” választással: rendes leállás (0-s kilépési kód, a systemd nem indítja újra)
    cb.quitEngine = [] { if (g_node) g_node->quit(); };

    // Több kimenet (2–4 hangkártya). A független zónák induláskor ki vannak kapcsolva (csak a fő kimenet szól, a hangzás
    // nem változik), amíg a visszaállítás nem élesíti őket; a mentett keresztváltó kérdés nélkül visszaáll. A 2–4. kimenet
    // céleszköze csak létező fizikai nyelő lehet. A beállítás és a zónák lánca / IR-je megmarad (multiout.bin, zoneN_ir.bin).
    std::mutex multiMutex;
    multiout::MultiConfig multiState;             // az élő állapot (alap, amíg nincs visszaállítás)
    std::array<std::string, 3> multiTargets{};
    // A zónák mentett IR-je: a visszaállítás (multi rész) élesíti
    std::array<IrData, multiout::kMaxOutputs> savedZoneIr{};
    if (hasMulti) {
        for (int k = 1; k < multiout::kMaxOutputs; ++k)
            linux_store::loadIrFile("zone" + std::to_string(k + 1) + "_ir.bin", savedZoneIr[k]);
    }
    static std::atomic<bool> s_multiDirty{ false };
    std::atomic<bool> crossoverLive{ false };     // a multiState szerint él-e a keresztváltó
    std::atomic<bool> autoCrossover{ false };     // induláskor kérdés nélkül visszaállt, és azóta nem módosították
    // A zónák élő beállítása: a felhasználóé, a film alatt az éjszakai réteggel (a keresztváltó útjai a fő láncból kapják)
    auto liveMulti = [&] {
        multiout::MultiConfig m = multiState;
        if (paramGate.night() && m.mode == multiout::Mode::Zones)
            for (int k = 1; k < multiout::kMaxOutputs; ++k) m.outputs[k].chain = night::apply(m.outputs[k].chain);
        return m;
    };
    auto applyMulti = [&] {
        node.setMultiOutput(liveMulti(), multiTargets);
        crossoverLive = xguard::crossoverLive(multiState);
    };
    auto pushMulti = [&] { applyMulti(); s_multiDirty = true; };
    nightZones = [&] {
        std::lock_guard<std::mutex> lk(multiMutex);
        if (multiState.enabled && multiState.mode == multiout::Mode::Zones) applyMulti();
    };
    // A lejátszó kizárólagos kimenetének tiltása és feloldása a keresztváltóval együtt (lent kap értéket); multiMutex nélkül hívandó
    std::function<void()> syncExclusiveGuard;
    struct MultiSaver { std::mutex* m; multiout::MultiConfig* c; std::array<std::string, 3>* t; };
    static MultiSaver s_multiSaver{ &multiMutex, &multiState, &multiTargets };
    node.addTimer([](void* data, uint64_t) {
        if (!s_multiDirty.exchange(false)) return;
        auto* ms = static_cast<MultiSaver*>(data);
        std::lock_guard<std::mutex> lk(*ms->m);
        if (!linux_store::saveMultiOut(*ms->c, *ms->t)) std::cerr << "[Több kimenet] Figyelem: a multiout.bin nem írható.\n";
    }, &s_multiSaver, 1000);
    cb.setMultiOut = [&](const multiout::MultiConfig& in, const std::array<std::string, 3>& sinks) {
        // A keresztváltó az eszközéhez köti a fő kimenetet, ezért a bekapcsolása megvárja a folyamatban lévő kártyaváltást:
        // különben a régi kártyán ragadna, és az lenne a mentett is. A multiMutex nélkül, mert azt a fő hurok is felveszi
        if (xguard::crossoverLive(in) && !node.mainOutputLocked() && !settleDefaultFollow()) {
            std::cerr << "[Több kimenet] A keresztváltó nem kapcsolt be: a rendszer kártyaváltása 3 s alatt nem fejeződött be. "
                         "Próbáld újra.\n";
            return;
        }
        const std::vector<SinkInfo> phys = listPhysicalSinks();
        std::unique_lock<std::mutex> lk(multiMutex);
        autoCrossover = false;
        multiout::MultiConfig c = in;
        for (int k = 1; k < multiout::kMaxOutputs; ++k) c.outputs[k].chain = multiState.outputs[k].chain;   // a zónák lánca marad
        multiout::sanitize(c);
        for (int k = 0; k < 3; ++k) {
            const std::string& t = sinks[k];
            // A már beállított, de most hiányzó eszköz megmarad (néma, amíg meg nem jön); új cél csak létező nyelő lehet
            const bool known = !t.empty() && isSafeSinkName(t) &&
                               (t == multiTargets[k] ||
                                std::any_of(phys.begin(), phys.end(), [&](const SinkInfo& si) { return si.name == t; }));
            if (!t.empty() && !known) std::cerr << "[Több kimenet] Ismeretlen céleszköz, kihagyva: " << t << "\n";
            multiTargets[k] = known ? t : std::string();
        }
        multiState = c;
        pushMulti();
        linux_store::saveMultiOut(multiState, multiTargets);
        s_multiDirty = false;
        // A keresztváltó fő kimenetének eszköze a következő indításkor is ugyanaz legyen. A mentett eszköz eltérhet attól,
        // amelyen most szól (a rendszer kártyáját követte, vagy a mentett épp hiányzott)
        if (xguard::crossoverLive(c)) {
            const std::string main = node.resolveMainTarget();   // a kötött eszköz; a stream még épp átépülhet rá
            if (isSafeSinkName(main) && !pw_reconnect::isDummyOrNullSink(main) && main != linux_store::loadOutputSink())
                linux_store::saveOutputSink(main);
        }
        std::cout << "[Több kimenet] " << (c.enabled ? "bekapcsolva" : "kikapcsolva") << ", " << c.numOutputs << " kimenet, "
                  << (c.mode == multiout::Mode::Crossover ? "keresztváltó" : "független zónák") << "\n";
        lk.unlock();
        if (syncExclusiveGuard) syncExclusiveGuard();
    };
    cb.multiOutStatus = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(multiMutex);
        const auto& c = multiState;
        std::string s = "{\"enabled\":" + std::string(c.enabled ? "true" : "false") + ",\"mode\":\"" +
                        (c.mode == multiout::Mode::Crossover ? "crossover" : "zones") + "\",\"slope\":" +
                        std::to_string(c.slopeDbPerOct) + ",\"crossovers\":[";
        for (int j = 0; j < c.numCrossovers; ++j) s += (j ? "," : "") + std::to_string(c.crossoverHz[j]);
        s += "],\"outputs\":[";
        for (int k = 0; k < c.numOutputs; ++k) {
            const auto& o = c.outputs[k];
            if (k) s += ",";
            s += "{\"sink\":\"" + jsonEscape(k == 0 ? std::string() : multiTargets[k - 1]) + "\",\"band\":" + std::to_string(o.band) +
                 ",\"gain\":" + std::to_string(o.gainDb) + ",\"delay\":" + std::to_string(o.delayMs) +
                 ",\"invert\":" + (o.invert ? "true" : "false") + ",\"enabled\":" + (o.enabled ? "true" : "false") +
                 ",\"way\":" + multiout::wayEqToJson(o.way) + "}";
        }
        const double curSr = std::max(1.0, static_cast<double>(node.sampleRate.load()));
        s += "],\"zones\":" + node.multiStatusJson() + ",\"response\":" + multiout::multiResponseJson(c, curSr) + ",\"sinks\":" + cachedSinksJson + "}";
        return s;
    };
    cb.getMultiOut = [&]() -> multiout::MultiConfig {
        std::lock_guard<std::mutex> lk(multiMutex);
        return multiState;
    };
    cb.setWayEq = [&](int output, const multiout::WayEq& w) {
        std::lock_guard<std::mutex> lk(multiMutex);
        if (output < 0 || output >= multiState.numOutputs || output >= multiout::kMaxOutputs) return;
        multiState.outputs[output].way = w;
        multiout::sanitize(multiState);
        pushMulti();
        linux_store::saveMultiOut(multiState, multiTargets);
        s_multiDirty = false;
    };
    cb.getZoneParams = [&](int zone) -> ParamData {
        std::lock_guard<std::mutex> lk(multiMutex);
        return multiState.outputs[std::clamp(zone, 0, multiout::kMaxOutputs - 1)].chain;
    };
    cb.setZoneIr = [&](int zone, IrData&& ir) {
        if (zone < 1 || zone >= multiout::kMaxOutputs) return;
        std::cout << "[Több kimenet] " << (zone + 1) << ". kimenet impulzusválasza: " << (ir.empty() ? "nincs" : ir.name) << "\n";
        if (!linux_store::saveIrFile("zone" + std::to_string(zone + 1) + "_ir.bin", ir))
            std::cerr << "[Több kimenet] Figyelem: a zóna IR-je nem menthető.\n";
        node.zoneChain(zone).submitIr(std::move(ir));
    };
    cb.getZoneIr = [&](int zone) -> IrData {
        return (zone < 1 || zone >= multiout::kMaxOutputs) ? IrData{} : node.zoneChain(zone).irCopy();
    };
    cb.setZoneParams = [&](int zone, const ParamData& p) {
        std::lock_guard<std::mutex> lk(multiMutex);
        multiState.outputs[std::clamp(zone, 1, multiout::kMaxOutputs - 1)].chain = p;
        pushMulti();
    };
    // Haladó hangkimenet: pufferméret, ébren tartás, mintavétel, újramintavételezés (audio.json; megmarad).
    // A PipeWire mintavételi beállítását a motor leálláskor visszaállítja az eredetire.
    std::mutex audioMutex;
    audioopt::AudioOptions audioOpts;             // az élő beállítás (alap, amíg nincs visszaállítás)
    audioopt::AudioOptions savedAudio;            // a mentett (audio.json), a visszaállítás (audio rész) élesíti
    bool dsdDop = false;
    bool savedDsdDop = false;
    const bool hasAudio = [&] {
        const std::string doc = linux_store::loadAudioOptions();
        json::Value v;
        if (doc.empty() || !json::parse(doc, v)) return false;
        savedAudio = audioopt::fromJson(v);
        if (const json::Value* dopVal = v.get("dsdDop"); dopVal && dopVal->type == json::Value::Type::Bool) {
            savedDsdDop = dopVal->b;
        }
        return true;
    }();
    // Új telepítés (még nincs audio.json): szinkron kimeneti felmintavételezés; mentett beállításnál marad a régi út
    if (!hasAudio) audioOpts = audioopt::newInstallDefaults();
    audioOpts.errorReports = savedAudio.errorReports;           // hozzájárulás: a visszaállítás módjától függetlenül él
    audioOpts.errorReportsAsked = savedAudio.errorReportsAsked; // első indításkori kérdés állapota
    audioOpts.netRecv = savedAudio.netRecv;                     // hálózati vevő: szolgáltatás, mindig visszaáll
    audioOpts.netRecvName = savedAudio.netRecvName;
    // Hálózati vevő (net_receiver.hpp): a rendszer shairport-sync programja gyermekfolyamatként, a hangja az
    // aqulify_sink eszközre megy (az élő út EQ-zza). Alapból ki; a beállítás az audio.json része.
    aq::netrecv::Receiver::Config netRecvCfg;
    netRecvCfg.configPath = linux_store::configDir(true) + "/netrecv.conf";
    aq::netrecv::Receiver netReceiver(netRecvCfg);
    netReceiver.setLineHandler([](const std::string& line) { std::cout << "[Hálózati vevő] " << line << std::endl; });
    // UPnP / DLNA lejátszó (upnp_bridge.hpp): a telefonos vezérlők (BubbleUPnP, mconnect, …) a beépített lejátszón
    // át, a teljes láncon (bitpontos / hi-res, DSD). Alapból ki; a beállítás az audio.json része, mindig visszaáll.
    audioOpts.upnp = savedAudio.upnp;
    audioOpts.upnpName = savedAudio.upnpName;
    audioOpts.upnpFixedVolume = savedAudio.upnpFixedVolume;
    audioOpts.upnpAllow = savedAudio.upnpAllow;
    upnp::UpnpService upnpService(filePlayer, playQueue, cb.setVolume, cb.getVolume);
    cb.selfUpnpUdn = [] { return upnp::UpnpService::udn(); };
    // Streamer-cél (streamer_bridge.hpp): a sor, a "media" parancsok és a hangerő-csúszka a kiválasztott streamerre
    // mennek. A UPnP-lejátszó (fent) a helyi hangerőt kapta: a telefonos vezérlő továbbra is a gépet szabályozza.
    upnp::target::StreamerService::Config streamerCfg;
    streamerCfg.selfUdn = [] { return upnp::UpnpService::udn(); };
    upnp::target::StreamerService streamerTarget(playQueue, filePlayer, streamerCfg);
    cb.streamerSelect = [&](const std::string& id, const std::string& mode, bool remote) { return streamerTarget.select(id, mode, remote); };
    cb.streamerTargetJson = [&] { return streamerTarget.targetJson(); };
    cb.streamerVersion = [&] { return streamerTarget.version(); };
    cb.streamersFound = [&](const std::vector<streamer::Device>& d) { streamerTarget.devicesFound(d); };
    cb.streamerSinkJson = [&](const std::string& id) { return streamerTarget.sinkJson(id); };
    {
        // a csúszka (set_volume) streamer-célnál a streameré; a párosítási kód felolvasása (ClaimVolumeGuard) a helyi
        // kimeneten szól, az a helyi hangerőt állítja. A streamer hangereje a streamer_target "volume" mezőjében megy.
        auto localSet = cb.setVolume;
        cb.setVolume = [&, localSet](double level, int mute) {
            if (claimVolumeActive.load() || !streamerTarget.setVolume(level, mute)) localSet(level, mute);
        };
    }
    cb.mediaJson = [&]() {
        if (streamerTarget.active()) {   // a streamer szól (vagy áll)
            media::Info s = playQueue.mediaInfo();
            lyricsService.annotate(s);
            return media::toJson(s);
        }
        const media::Info ext = mediaSession.snapshot();
        if (!mediaUsePlayer(ext)) return media::toJson(ext);
        media::Info m = playQueue.mediaInfo();
        if (m.video) return media::toJson(m);   // a hely már a hallott hangé: a lejátszó számol a jelzett késéssel
        upnpService.patchInfo(m);
        // Megosztott módban a hang a virtuális eszköz láncán megy át: a kiírt hely (és a szöveg) a hallott hanghoz igazodik.
        // A konvolver impulzusválaszának saját késése is számít. Kizárólagos módban a lánc késését a FilePlayer már
        // beszámolja (dspLatencyFrames), az impulzusválaszét nem.
        if (!playerExclusive()) {
            double irSec = 0.0;
            { std::lock_guard<std::mutex> lk(paramMutex); irSec = node.chain.irDelaySeconds(current); }
            media::subtractLatency(m, irSec + static_cast<double>(node.chain.dspLatencySamples(node.actualQuantum())) /
                                                  std::max<uint32_t>(1, node.sampleRate.load()));
        }
        lyricsService.annotate(m);
        return media::toJson(m);
    };
    cb.mediaCommand = [&](const std::string& action, double value) {
        if (streamerTarget.mediaCommand(action, value)) return;
        const media::Info ext = mediaSession.snapshot();
        // (bezárt ablak után a sor videója várhat: más lejátszó híján a „lejátszás” azt folytatja)
        if (mediaUsePlayer(ext) || (!ext.available && playQueue.videoWaiting())) playQueue.command(action, value);
        else mediaSession.command(action == "stop" ? "pause" : action, value);   // más lejátszót csak szüneteltetünk
    };
    auto optsToJsonWithDop = [](const audioopt::AudioOptions& o, bool dop) {
        std::string j = audioopt::toJson(o);
        if (!j.empty() && j.back() == '}') {
            j.pop_back();
            j += std::string(",\"dsdDop\":") + (dop ? "true}" : "false}");
        }
        return j;
    };
    const std::string origAllowedRates = pwSetting("clock.allowed-rates");
    const std::string origForceRate = pwSetting("clock.force-rate");
    int cachedAutoQuantum = [] {
        const int q = std::atoi(pwSetting("clock.quantum").c_str());
        return q > 0 ? q : 1024;
    }();
    int lastAppliedBufFrames = -1;
    bool ratesTouched = false;
    std::atomic<bool> playerStreamOpenFlag{false};
    auto playerStreamOpen = [&]() { return playerStreamOpenFlag.load(); };
    // Felmintavételezés az élő úton (más programból, pl. MPD-ből az Aqulify eszközre szóló hang; live_upsample.hpp):
    // a gráf mintavétele a célra emelkedik (clock.force-rate), a forrást a PipeWire saját átalakítója hozza fel.
    std::mutex liveMu;
    std::condition_variable liveCv;
    bool liveWake = false, liveQuit = false;          // liveMu alatt
    uint32_t liveForced = 0;                          // az általunk kért force-rate (0: nincs); liveMu alatt
    uint32_t liveOwnTarget = 0;                       // saját motoros rendszerhang-felmintavételezés célja (0: ki); liveMu alatt
    liveups::Decision liveState;                      // a felületnek; liveMu alatt
    bool liveDacKnown = false;                        // liveMu alatt
    // A kényszer feloldása: forrás-követésnél 0, rendszer-mintavételnél az eredeti érték. liveMu alatt hívandó.
    auto liveReleaseLocked = [&](audioopt::RateMode rm) {
        if (liveForced == 0) return;
        pwSetSetting("clock.force-rate", rm == audioopt::RateMode::System && !origForceRate.empty() ? origForceRate : "0");
        std::cout << "[Felmintavételezés] Élő út: a gráf mintavétele újra szabad.\n";
        liveForced = 0;
        node.setLiveRateForced(false);
    };
    auto applyAudio = [&](const audioopt::AudioOptions& o) {
        audioopt::resampleQuality().store(o.resampleQuality);
        netReceiver.requestApply(o.netRecv, o.netRecvName);
        upnpService.apply(o.upnp, o.upnpName, o.upnpFixedVolume, o.upnpAllow);
        filePlayer.setReplayGain(o.replayGain, o.rgPreampDb, o.rgPreventClip);
        filePlayer.setPreload(o.preload || o.quietPlayback);   // a mód a RAM-lejátszást is kéri, a saját kapcsoló állása marad
        quiet.setEnabled(o.quietPlayback);
#if defined(AQ_HAVE_ALSA)
        // A DoP-ot a syncDsdDop állítja, az audioMutex elengedése után (a szóló DSD-számot újranyitja)
        if (playerSel && playerSel->wantExclusive() != o.exclusive) {
            playerSel->setExclusive(o.exclusive);   // a következő számtól
            std::cout << "[Lejátszó] Közvetlen ALSA-kimenet (kizárólagos mód): " << (o.exclusive ? "be" : "ki")
                      << " (a következő számtól).\n";
        }
#endif
        // Csak pufferméret-váltáskor kérdezzük le frissen a clock.quantum-ot (csúszkahúzáskor ne indítson popen-t!)
        if (o.bufferFrames != lastAppliedBufFrames) {
            if (o.bufferFrames == 0 && lastAppliedBufFrames > 0) {
                const int q = std::atoi(pwSetting("clock.quantum").c_str());
                if (q > 0) cachedAutoQuantum = q;
            }
            lastAppliedBufFrames = o.bufferFrames;
        }
        const auto pauseForPlayer = [&] { return o.rateMode == audioopt::RateMode::Follow && playerStreamOpen(); };
        node.setAudioOptions(o.bufferFrames, o.keepAwake, cachedAutoQuantum);
        node.setLiveCapPolicy(o.liveCapMode, o.liveCapApps);   // élő korlát: üzemmód és felülbírálás (M1b)
        node.setKeepAliveSuppressedForPlayer(pauseForPlayer());
        node.setRateFollow(o.rateMode == audioopt::RateMode::Follow);
        {
            // Az alábbi ágak a force-rate-et felülírják (forrás-követés, fix, vagy visszaállítás): az élő út kényszere
            // így megszűnik; a figyelő szál az új beállítás szerint azonnal újra dönt
            std::lock_guard<std::mutex> lk(liveMu);
            if (o.rateMode != audioopt::RateMode::System || ratesTouched) liveForced = 0;
            liveWake = true;
        }
        liveCv.notify_all();
        if (o.rateMode == audioopt::RateMode::Follow) {
            pwSetSetting("clock.force-rate", "0");
            // A forrás (vagy a felmintavételezés célja) szerint vált a gráf; a hangkártya által nem tudott értéket a
            // PipeWire nem választja. 384 kHz fölött a DSP-lánc bitpontosan átenged (AetherChain).
            pwSetSetting("clock.allowed-rates", "[ 44100 48000 88200 96000 176400 192000 352800 384000 705600 768000 ]");
            ratesTouched = true;
        } else if (o.rateMode == audioopt::RateMode::Fixed) {
            pwSetSetting("clock.force-rate", std::to_string(o.fixedRate));
            ratesTouched = true;
        } else if (ratesTouched) {
            pwSetSetting("clock.force-rate", origForceRate.empty() ? "0" : origForceRate);
            if (!origAllowedRates.empty()) pwSetSetting("clock.allowed-rates", origAllowedRates);
            else runCapture("pw-metadata -n settings 0 -d clock.allowed-rates");
            ratesTouched = false;
        }
        // Utoljára, mert a megnyitási horgok ettől látják az új beállítást (openOptions): a PipeWire addigra már ezen áll.
        // Egy közben futó megnyitás a horgában még a régi szerint állíthatta az ébren tartást: utána az új az érvényes.
        filePlayer.setUpsampleOptions(o);
        bool pause = false;
        do node.setKeepAliveSuppressedForPlayer(pause = pauseForPlayer());
        while (pause != pauseForPlayer());
    };
    applyAudio(audioOpts);
    // A syncDsdDop és a syncExclusiveGuard közös, legkülső zárja (alatta jöhet a lejátszó zárja, az alatt az audioMutex)
    std::mutex guardMutex;
    // A DoP-kérés átadása a lejátszónak. Az audioMutex NÉLKÜL hívandó: szóló DSD-számnál a setDsdDop újranyitja a
    // kimenetet, és a megnyitási horgok is az audioMutex-et veszik fel. A guardMutex miatt mindig a legutóbbi beállítás
    // marad érvényben. Élő keresztváltónál nincs kizárólagos kimenet, így DoP sem; a beállítás megmarad.
    auto syncDsdDop = [&] {
#if defined(AQ_HAVE_ALSA)
        std::lock_guard<std::mutex> glk(guardMutex);
        bool want = false;
        { std::lock_guard<std::mutex> lk(audioMutex); want = audioOpts.exclusive && dsdDop; }
        filePlayer.setDsdDop(want && !crossoverLive.load());
#endif
    };
    syncDsdDop();
    syncExclusiveGuard = [&] {
#if defined(AQ_HAVE_ALSA)
        std::lock_guard<std::mutex> glk(guardMutex);
        const bool guard = crossoverLive.load();
        if (!playerSel || playerSel->exclusiveBlocked() == guard) return;
        // Az újranyitás az audioMutex NÉLKÜL: a kimenet megnyitási horga (pwBeforeOpenHook) is azt veszi fel
        bool exclusive = false, dop = false;
        { std::lock_guard<std::mutex> lk(audioMutex); exclusive = audioOpts.exclusive; dop = dsdDop; }
        const bool wasOpen = playerSel->setExclusiveBlocked(guard);
        filePlayer.setDsdDop(exclusive && dop && !guard);
        if (guard && exclusive)
            std::cout << "[Lejátszó] Élő keresztváltó: a kizárólagos mód szünetel, a lejátszó a keresztváltón át szól.\n";
        if (!wasOpen) return;
        // A most kizárólagosan szóló szám ugyanott folytatódik a megosztott úton; ha ez nem sikerül, inkább álljon le
        if (playerSel->exclusiveActive()) filePlayer.reopenOutput();
        if (playerSel->exclusiveActive()) filePlayer.stop();
#endif
    };

    // Indításkori visszaállítás: a mentett részek alkalmazása (mód „always”: azonnal; „ask”: a felület kérdezi, kivéve az
    // élő keresztváltót, amely kérdés nélkül visszaáll)
    auto applyRestoreParts = [&](const startup_restore::Parts& want) {
        if (want.chain) {
            if (hasChain) paramGate.update([&](ParamData& user) { user = savedChain; });
            if (hasIr) {
                std::cout << "[Konvolver] Mentett impulzusválasz visszaállítva: " << savedIr.name << "\n";
                loadChainEpoch.fetch_add(1, std::memory_order_relaxed);
                node.chain.submitIr(IrData(savedIr));
#if defined(AQ_HAVE_ALSA)
                if (playerDsp) playerDsp->submitIr(IrData(savedIr));
#endif
            }
        }
        if (want.multi && hasMulti) {
            std::lock_guard<std::mutex> lk(multiMutex);
            multiState = savedMulti;
            multiTargets = savedTargets;
            for (int k = 1; k < multiout::kMaxOutputs; ++k)
                if (!savedZoneIr[k].empty()) node.zoneChain(k).submitIr(IrData(savedZoneIr[k]));
            pushMulti();
        }
        if (want.multi && hasMulti) syncExclusiveGuard();
        if (want.audio && hasAudio) {
            if (!want.chain && hasChain) {
                // Csak a hangopciók állnak vissza: a fokozat jelölése (a szűrő gazdája) velük jön, a lánc nem változik
                std::lock_guard<std::mutex> lk(paramMutex);
                current.qualityTier = savedChain.qualityTier;
                liveTier.store(current.qualityTier);
            }
            {
                std::lock_guard<std::mutex> lk(audioMutex);
                audioOpts = savedAudio;
                dsdDop = savedDsdDop;
                applyAudio(audioOpts);
            }
            syncDsdDop();
        }
    };
    const xguard::StartPlan startPlan =
        xguard::planStart(restorePref, { hasChain || hasIr, hasMulti, hasAudio }, savedCrossover, headlessDec.headless);
    applyRestoreParts(startPlan.now);
    autoCrossover = startPlan.autoCrossover;
    if (startPlan.autoCrossover)
        std::cout << "[Több kimenet] A mentett keresztváltó kérdés nélkül visszaállt (hangszóróvédelem).\n";
    const bool restoredAny = (startPlan.now.chain && (hasChain || hasIr)) || (startPlan.now.multi && hasMulti) ||
                             (startPlan.now.audio && hasAudio);
    if (headlessDec.headless && restorePref.mode == startup_restore::Mode::Ask && restoredAny)
        std::cout << "[Beállítások] Képernyő nélküli gép: a mentett beállítás kérdés nélkül visszaállt.\n";
    std::atomic<bool> restorePending{ startPlan.ask };
    if (restorePending) std::cout << "[Beállítások] Indításkor a felület megkérdezi, mit állítson vissza.\n";
    cb.restoreStatus = [&]() {
        std::lock_guard<std::mutex> lk(restoreMutex);
        // Amíg a kérdés nyitva van, a már visszaállt keresztváltó nem választható
        const bool multiAsk = hasMulti && !(restorePending.load() && startPlan.autoCrossover);
        return startup_restore::statusMessage(restorePending.load(), restorePref, hasChain || hasIr, multiAsk, hasAudio);
    };
    cb.restoreRequest = [&](const std::string& type, const json::Value& msg) {
        std::lock_guard<std::mutex> lk(restoreMutex);
        if (type == "restore_choice") {
            // choice: "restore" (a kijelölt részek) vagy "default" (semmi); remember: legközelebb ne kérdezzen
            const bool restore = msg.get("choice") && msg.get("choice")->stringOr("") == "restore";
            const xguard::ChoicePlan plan = xguard::planChoice(
                restore, startup_restore::partsFromJson(msg.get("parts"), startup_restore::Parts{}), startPlan.autoCrossover);
            const startup_restore::Parts want = plan.remember;
            if (restorePending.exchange(false)) {
                applyRestoreParts(plan.apply);
                // „Alapállapot”: a kérdés nélkül visszaállt keresztváltó is lekapcsol (ha azóta nem módosították); a mentése marad
                if (plan.dropCrossover) {
                    {
                        std::lock_guard<std::mutex> lk(multiMutex);
                        if (autoCrossover.exchange(false)) {
                            multiState = multiout::MultiConfig{};
                            multiTargets = {};
                            for (int k = 1; k < multiout::kMaxOutputs; ++k)
                                if (!savedZoneIr[k].empty()) node.zoneChain(k).submitIr(IrData{});
                            applyMulti();
                            s_multiDirty = false;
                        }
                    }
                    syncExclusiveGuard();
                }
            }
            const json::Value* rem = msg.get("remember");
            if (rem && rem->type == json::Value::Type::Bool && rem->b) {
                restorePref.parts = want;
                restorePref.mode = startup_restore::anyPart(want) ? startup_restore::Mode::Always : startup_restore::Mode::Never;
                if (!linux_store::saveRestorePref(startup_restore::serializePref(restorePref)))
                    std::cerr << "[Beállítások] Figyelem: a restore.json nem írható.\n";
            }
        } else if (type == "restore_mode") {
            // a Kimenet menü beállítása: mode („ask” / „always” / „never”) és a részek
            if (const json::Value* m = msg.get("mode"); m && m->type == json::Value::Type::String)
                restorePref.mode = startup_restore::modeFromName(m->str);
            restorePref.parts = startup_restore::partsFromJson(msg.get("parts"), restorePref.parts);
            if (!linux_store::saveRestorePref(startup_restore::serializePref(restorePref)))
                std::cerr << "[Beállítások] Figyelem: a restore.json nem írható.\n";
        }
    };

    // „A forrást követi” + ébren tartás: a folyamatosan szóló csendes hangfolyam mellett a PipeWire nem vált
    // mintavételt. Amíg a beépített lejátszó hangfolyama nyitva van, a hangkártya úgyis szól, ezért az ébren tartás
    // addig szünetel; a hangfolyam bezárása után 1,5 s-mal visszakapcsol (ha közben új szám nyílt, nem). Külső
    // program új hangfolyamakor az ébren tartás szintén rövid időre szünetel (AetherSinkNode::onRegistryGlobal).
    static std::atomic<uint64_t> s_playerTicket{0};
    static std::atomic<bool> s_engineQuit{false};
    std::atomic<bool>& s_playerOpen = playerStreamOpenFlag;
    auto readCardStream0Rates = [](int card) -> std::vector<uint32_t> {
        if (card < 0) return {};
        std::ifstream f("/proc/asound/card" + std::to_string(card) + "/stream0");
        if (!f) return {};
        const std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return liveups::parseStream0PlaybackRates(txt);
    };
    auto readAlsaCardsTxt = []() -> std::string {
        std::ifstream f("/proc/asound/cards");
        if (!f) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    // Végső tartalék: ha csak egyetlen USB hangkártya van a gépen (/proc/asound/card*/stream0), annak rátáit olvassuk ki
    auto readSingleUsbStream0Rates = [&]() -> std::vector<uint32_t> {
        DIR* d = opendir("/proc/asound");
        if (!d) return {};
        std::vector<uint32_t> found;
        int usbCards = 0;
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.rfind("card", 0) != 0 || n.size() <= 4) continue;
            const int card = liveups::parseAlsaCardNumber(n.substr(4));
            if (card < 0) continue;
            auto rates = readCardStream0Rates(card);
            if (!rates.empty()) {
                if (++usbCards == 1) found = std::move(rates);
                else found.clear();   // egynél több USB kártya: nem találgatunk
            }
        }
        closedir(d);
        return usbCards == 1 ? found : std::vector<uint32_t>{};
    };
    // Az aktív fizikai DAC valós támogatott rátáinak felderítése (pactl nélkül is: natív PipeWire regiszter, EnumFormat és stream0)
    auto detectTargetDacCapabilities = [&](const std::string& explicitSinkId,
                                           std::vector<uint32_t>& nodeAllowedOut,
                                           std::vector<uint32_t>& stream0Out,
                                           std::vector<uint32_t>& enumFormatOut) {
        nodeAllowedOut.clear();
        stream0Out.clear();
        enumFormatOut.clear();
        int card = -1;
        std::string outSinkId = explicitSinkId;
        std::string sinkName;
        if (outSinkId.empty()) {
            std::string siId;
            findOwnSinkInput(siId, outSinkId);
        }
        if (!outSinkId.empty()) {
            card = liveups::alsaCardOfSink(runCapture("pactl list sinks"), outSinkId);
            for (const auto& s : listPhysicalSinks()) {
                if (s.id == outSinkId) { sinkName = s.name; break; }
            }
        }
        if (sinkName.empty()) sinkName = node.outputTarget();
        if (sinkName.empty()) sinkName = node.bestPhysicalSink(linux_store::loadOutputSink());

        pw_reconnect::SinkCandidate sc;
        if (node.resolvePhysicalSink(sinkName, sc)) {
            if (sinkName.empty()) sinkName = sc.name;
            nodeAllowedOut = sc.allowedRates;
            enumFormatOut = sc.enumFormatRates;
            if (card < 0 && sc.alsaCard >= 0) card = sc.alsaCard;
            if (card < 0 && !sc.alsaId.empty()) {
                card = liveups::parseAlsaCardByIdFromCardsTxt(readAlsaCardsTxt(), sc.alsaId);
            }
        }
        if (card >= 0) {
            stream0Out = readCardStream0Rates(card);
        }
        if (stream0Out.empty() && (sinkName.empty() || liveups::isAlsaSinkName(sinkName))) {
            stream0Out = readSingleUsbStream0Rates();
        }
    };
    // A megnyitási horgok és a kizárólagos mód jelzése a lejátszó zárja alatt futnak, az audioMutex-et tilos kérniük: a
    // beállítás élesítése az audioMutex alatt várja a lejátszó zárját. A beállítást a filePlayer.openOptions() adja.
    player::pwAllowedRatesHook() = [&, detectTargetDacCapabilities]() -> std::vector<uint32_t> {
        const auto opt = filePlayer.openOptions();
        // Rögzített mintavétel: a gráf csak ezen szól, a lejátszó ide alakít (fel- vagy lefelé) a választott motorral
        if (opt.mode() == audioopt::RateMode::Fixed && opt.fixedRate > 0) return { opt.fixedRate };
        // Rendszer és „forrást követi”: a PipeWire csomópont (audio.allowed-rates), az USB DAC (/proc/asound/cardN/stream0),
        // a nem-USB SPA_PARAM_EnumFormat és a PipeWire clock.allowed-rates közös rátái — pactl nélkül is
        const auto pwRates = liveups::parseRatesList(pwSetting("clock.allowed-rates"));
        std::vector<uint32_t> nodeAllowed, stream0Rates, enumFormatRates;
        detectTargetDacCapabilities("", nodeAllowed, stream0Rates, enumFormatRates);
        const auto resolved = liveups::resolveDacRates(nodeAllowed, stream0Rates, pwRates, enumFormatRates);
        if (!resolved.empty()) return resolved;
        return { 44100, 48000, 88200, 96000, 176400, 192000 };
    };
    player::pwActualRateHook() = [&]() -> uint32_t {
        return node.actualGraphRate();
    };
    player::pwBeforeOpenHook() = [&](uint32_t) {
        s_playerTicket.fetch_add(1);
        s_playerOpen = true;
        const auto opt = filePlayer.openOptions();
        {
            // A beépített lejátszó a saját (libsoxr / FFT64) útján dönt a mintavételről: az élő út kényszere megszűnik
            std::lock_guard<std::mutex> lk(liveMu);
            liveReleaseLocked(opt.mode());
            if (liveOwnTarget != 0) {
                node.setLiveUpsample(false, 0, 0, audioopt::AudioOptions{});
                liveOwnTarget = 0;
            }
        }
        if (opt.mode() == audioopt::RateMode::Follow && opt.keepAwake) {
            node.setKeepAliveSuppressedForPlayer(true);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));   // az ébren tartó hangfolyam megszűnik
        }
    };
    player::pwAfterCloseHook() = [&]() {
        const uint64_t ticket = s_playerTicket.fetch_add(1) + 1;
        std::thread([&, ticket] {
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            if (s_playerTicket.load() != ticket || s_engineQuit.load()) return;   // közben új szám nyílt, vagy leállás
            s_playerOpen = false;
            node.setKeepAliveSuppressedForPlayer(false);
            {
                std::lock_guard<std::mutex> lk(liveMu);
                liveWake = true;
            }
            liveCv.notify_all();
        }).detach();
    };
#if defined(AQ_HAVE_ALSA)
    // Kizárólagos ALSA módnál a pwBeforeOpenHook nem fut le, ezért itt is szinkronban tartjuk az élő felmintavételező
    // szállal (s_playerOpen), hogy a háttérben ne maradjon beragadva a régi rendszerhang-híd vagy force-rate.
    if (playerSel) {
        playerSel->setExclusiveChangedCallback([&](bool active) {
            node.setExternalExclusiveActive(active);
            if (active) {
                s_playerTicket.fetch_add(1);
                s_playerOpen = true;
                {
                    std::lock_guard<std::mutex> lk(liveMu);
                    liveReleaseLocked(filePlayer.openOptions().mode());
                    if (liveOwnTarget != 0) {
                        node.setLiveUpsample(false, 0, 0, audioopt::AudioOptions{});
                        liveOwnTarget = 0;
                    }
                }
            } else {
                const uint64_t ticket = s_playerTicket.fetch_add(1) + 1;
                std::thread([&, ticket] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
                    if (s_playerTicket.load() != ticket || s_engineQuit.load()) return;
                    s_playerOpen = false;
                    {
                        std::lock_guard<std::mutex> lk(liveMu);
                        liveWake = true;
                    }
                    liveCv.notify_all();
                }).detach();
            }
        });
    }
#endif
    // Az élő út figyelője: másodpercenként megnézi, milyen mintavételű külső hangfolyam szól az Aqulify eszközre, és
    // bekapcsolt felmintavételezésnél a gráfot a célra állítja. Csak akkor kérdez (pactl), ha van mit eldönteni.
    std::thread liveThread([&] {
        std::string ownSinkId, dacSinkId;
        std::vector<uint32_t> dacRates;
        int idleTicks = 0;
        const std::vector<uint32_t> fallback{ 44100, 48000, 88200, 96000, 176400, 192000 };
        for (;;) {
            audioopt::AudioOptions o;
            { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
            const bool relevant = o.upsampleRule != audioopt::UpsampleRule::Off && o.rateMode != audioopt::RateMode::Fixed;
            {
                std::unique_lock<std::mutex> lk(liveMu);
                liveCv.wait_for(lk, std::chrono::milliseconds(relevant ? 1000 : 5000), [&] { return liveWake || liveQuit; });
                if (liveQuit) return;
                liveWake = false;
            }
            // A híd szűrője a hangopciókból és a fokozatból együtt adódik; a kettő az audioMutex alatt, együtt olvasva
            // összetartozik (a fokozatváltás a Legjobbra a fokozatot, onnan elváltva a hangopciókat írja előbb)
            int32_t tier = liveq::kTierNone;
            { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; tier = liveTier.load(); }
            uint32_t src = 0;
            const bool playerOpen = s_playerOpen.load();
            if (o.upsampleRule != audioopt::UpsampleRule::Off && o.rateMode != audioopt::RateMode::Fixed && !playerOpen) {
                if (ownSinkId.empty()) ownSinkId = liveups::sinkIdByName(runCapture("pactl list short sinks"), "aqulify_sink");
                const auto inputs = liveups::parseSinkInputs(runCapture("pactl list sink-inputs"));
                src = liveups::liveSourceRate(inputs, ownSinkId);
                std::string outSink;
                for (const auto& s : inputs)
                    if (s.nodeName == "aqulify_sink_output") outSink = s.sinkId;
                const std::string sinkKey = outSink + "|" + node.outputTarget();
                if (src > 0 && sinkKey != dacSinkId) {   // a DAC (a mi kimenetünk célja) tudott mintavételei
                    dacSinkId = sinkKey;
                    std::vector<uint32_t> nodeAllowed, stream0Rates, enumFormatRates;
                    detectTargetDacCapabilities(outSink, nodeAllowed, stream0Rates, enumFormatRates);
                    dacRates = liveups::resolveDacRates(nodeAllowed, stream0Rates, {}, enumFormatRates);
                }
            }
            const liveups::Decision d = liveups::decide(src, o, dacRates, fallback, playerOpen);
            std::lock_guard<std::mutex> lk(liveMu);
            if (liveQuit) return;
            liveState = d;
            liveDacKnown = !dacRates.empty();
            // Szám közti szünetnél (nincs forrás) nem engedjük el rögtön: 3 s után
            idleTicks = (d.reason == "no_source") ? idleTicks + 1 : 0;
            if (o.upsampleSystemAudio) {
                // Saját motoros mód (libsoxr / Aqulify FFT64 / FFT-DD): a ráta-invariáns őrző a fő hurok szálán
                // ellenőrzi a tényleges capture/playback/DAC mintavételeket, és eltérésnél közvetlen módra lép vissza.
                if (liveForced != 0) liveReleaseLocked(o.rateMode);
                if (d.forceRate > 0 && d.srcRate > 0 && d.forceRate > d.srcRate) {
                    node.setLiveUpsample(true, d.srcRate, d.forceRate, liveq::liveUpsampleOptions(o, tier, /*capImplemented=*/true));
                    liveOwnTarget = d.forceRate;
                } else {
                    if (d.reason == "off" || d.reason == "rate_mode") {
                        node.resetLiveUpsampleGuard();
                    }
                    if (liveOwnTarget != 0 && (d.reason != "no_source" || idleTicks >= 3)) {
                        node.setLiveUpsample(false, 0, 0, o);
                        liveOwnTarget = 0;
                    }
                }
            } else {
                node.resetLiveUpsampleGuard();
                if (liveOwnTarget != 0) {
                    node.setLiveUpsample(false, 0, 0, o);
                    liveOwnTarget = 0;
                }
                if (d.forceRate > 0) {
                    if (d.forceRate != liveForced) {
                        pwSetSetting("clock.force-rate", std::to_string(d.forceRate));
                        std::cout << "[Felmintavételezés] Élő út: " << d.srcRate << " Hz -> " << d.forceRate
                                  << " Hz (a PipeWire átalakítójával; a DAC mintavételei: "
                                  << (dacRates.empty() ? std::string("ismeretlen") : std::to_string(dacRates.size()) + " db") << ").\n";
                        liveForced = d.forceRate;
                        node.setLiveRateForced(true);
                    }
                } else if (liveForced != 0 && (d.reason != "no_source" || idleTicks >= 3)) {
                    liveReleaseLocked(o.rateMode);
                }
            }
        }
    });
    auto stopLiveThread = [&] {
        filePlayer.setPlayGate(nullptr);
        filePlayer.setBeforePlayCallback(nullptr);
#if defined(AQ_HAVE_ALSA)
        if (playerSel) playerSel->setExclusiveChangedCallback(nullptr);
#endif
        {
            std::lock_guard<std::mutex> lk(liveMu);
            liveQuit = true;
        }
        liveCv.notify_all();
        if (liveThread.joinable()) liveThread.join();
        audioopt::RateMode rm = audioopt::RateMode::System;
        { std::lock_guard<std::mutex> lk(audioMutex); rm = audioOpts.rateMode; }
        std::lock_guard<std::mutex> lk(liveMu);
        liveReleaseLocked(rm);
        if (liveOwnTarget != 0) {
            node.setLiveUpsample(false, 0, 0, audioopt::AudioOptions{});
            liveOwnTarget = 0;
        }
    };
    // Korai kilépésnél (pl. foglalt portok) is le kell állnia, különben a std::thread megszűnése leállítja a programot
    struct LiveStopper {
        std::function<void()> f;
        ~LiveStopper() { if (f) f(); }
    } liveStopper{ stopLiveThread };
    cb.audioOptionsJson = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(audioMutex);
#if defined(AQ_HAVE_ALSA)
        const char* exclCap = ",\"exclusive\":true,\"exclusiveKind\":\"alsa\",\"dop\":true";   // közvetlen ALSA-kimenet (hardveres hangerő nincs, DoP támogatott)
#else
        const char* exclCap = "";
#endif
        // nincs telepítve: minden lekérdezéskor újra keresi (a felhasználó közben telepíthette)
        if (audioOpts.netRecv && netReceiver.state() == aq::netrecv::State::Missing)
            netReceiver.requestApply(true, audioOpts.netRecvName);
        return "{\"opts\":" + optsToJsonWithDop(audioOpts, dsdDop) +
               ",\"caps\":{\"buffer\":true,\"keepAwake\":true,\"rate\":true,\"resample\":true,\"player\":true,\"upsample\":true,\"systemUpsample\":true,\"quietPlayback\":true" +
               exclCap + ",\"netRecv\":true,\"upnp\":true},\"netRecvState\":" + netReceiver.statusJson() +
               ",\"upnpState\":" + upnpService.statusJson() + "}";
    };
    // Az új hangopciók élesítése és mentése. Az audioMutex alatt hívandó (ha a DoP vagy a kizárólagos mód is változhat,
    // utána, a zár nélkül: syncDsdDop). A kliens üzenete (cb.setAudioOptions) és a
    // terhelés-tanácsadó könnyítő lépése (lent) is ezt hívja, így a kettő ugyanazt csinálja.
    const auto commitAudioLocked = [&](const audioopt::AudioOptions& o, bool wantDop) {
        const bool livePolicyChanged = (o.rateMode != audioOpts.rateMode ||
                                        o.upsampleSystemAudio != audioOpts.upsampleSystemAudio ||
                                        o.upsampleRule != audioOpts.upsampleRule ||
                                        o.upsampleMaxRate != audioOpts.upsampleMaxRate ||
                                        o.upsampleCustom != audioOpts.upsampleCustom);
        audioOpts = o;
        dsdDop = wantDop;
        if (livePolicyChanged) node.resetLiveUpsampleGuard();
        health.setEnabled(o.errorReports);
        reportService.setEnabled(o.errorReports);
        applyAudio(o);
        const std::string savedJson = optsToJsonWithDop(o, dsdDop);
        if (!linux_store::saveAudioOptions(savedJson)) std::cerr << "[Hangkimenet] Figyelem: az audio.json nem írható.\n";
        std::cout << "[Hangkimenet] " << savedJson << "\n";
    };
    cb.setAudioOptions = [&](const json::Value& v) {
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            const audioopt::AudioOptions o = audioopt::fromJson(v, audioOpts);
            bool wantDop = dsdDop;
            if (const json::Value* dopVal = v.get("dsdDop"); dopVal && dopVal->type == json::Value::Type::Bool) {
                wantDop = dopVal->b;
            }
            if (o == audioOpts && wantDop == dsdDop) return;
            commitAudioLocked(o, wantDop);
        }
        syncDsdDop();
    };
    // Terhelés-tanácsadó, beavatkozás (3b): az érvényben lévő könnyítések és a pillanatkép-fájl. Zársorrend: az
    // advisorMu a legkülső (alatta jöhet az audioMutex, a paramMutex és a figyelő zárja); fordítva soha.
    namespace ov = load::overload;
    std::mutex advisorMu;
    ov::ActionLog advisorLog;                         // advisorMu alatt
    uint64_t advisorLastApplyMs = 0;                  // a legutóbbi elfogadott lépés ideje (a figyelő óráján); advisorMu alatt
    std::mutex advisorJsonMu;
    std::string advisorAppliedJson;                   // az `applied` / `appliedAt` kész töredéke; advisorJsonMu alatt
    std::atomic<bool> advisorBusy{false};             // a motor épp ír / újranyit: a figyelő addig nem igazol vissza
    std::atomic<uint32_t> advisorAsync{0};            // utólagos esemény a hídnak: 1 sikertelen, 2 hangopciók, 4 fokozatmezők
    const std::string advisorPath = linux_store::configDir(true) + "/load_advisor.json";
    // Terhelés-tanácsadó (valódi túlterhelés-érzékelés, 3a): saját szálon, másodpercenként olvassa a halmozott
    // mérőszámokat (tünetek, szálankénti CPU-idő / hangidő), és ebből adja a `loadAdvisor` mezőit. A figyelő maga
    // semmit nem állít át: az elfogadott könnyítést a motor írja be (lent, 3b). A forrásolvasó a figyelő szálán fut; a
    // motor zárait egyenként, röviden veszi fel, és nem várakozó olvasókat hív (a hangszálat nem érinti). Itt jön
    // létre, a lejátszó és a csomópont UTÁN, így előttük szűnik meg; a szálát a leállítás a bridge->stop() után, a
    // lejátszó és a csomópont lebontása előtt állítja le.
    load::overload::Watcher loadWatcher([&]() -> load::overload::WatchSample {
        ov::WatchSample w;
        audioopt::AudioOptions o;
        { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
        ParamData p = paramGate.effective();
        bool zonesOn = false;
        { std::lock_guard<std::mutex> lk(multiMutex); zonesOn = multiState.enabled; }
        uint32_t ownTarget = 0;
        { std::lock_guard<std::mutex> lk(liveMu); ownTarget = liveOwnTarget; }
        const livebridge::BridgeStatus bst = node.liveUpsampleStatus();
        const bool bridgeOn = node.liveUpsampleActive() && ownTarget > 0 && bst.active;
        bool exclusive = false;
        uint32_t chainRate = node.sampleRate.load();

        // Tünetek (T1–T4) és szálankénti mérők; a dsp és a helper két forrása külön marad (a figyelő a nagyobbikat veszi)
        w.symptoms.playerUnderruns = filePlayer.playerUnderruns();
        w.symptoms.setBridge(node.liveBridgeLoadCounters());
        w.symptoms.lateAudioPeriods = node.lateAudioPeriods() + filePlayer.outputLateAudioPeriods();
        w.symptoms.helperStops = node.chain.helperStops() + node.zoneHelperStops();
        bool fallback = node.chain.helperFallbackActive() || node.zoneHelperFallbackActive();
        w.decoderCpu = filePlayer.decoderPairCpuSnapshot();
        w.bridgeCpu = node.liveBridgeCpuSnapshot();
        w.dspCpu[0] = node.dspCpuSnapshot();
        w.dspCpu[1] = filePlayer.outputDspCpuSnapshot();
        w.helperCpu[0] = node.chain.helperCpuSnapshot();
#if defined(AQ_HAVE_ALSA)
        exclusive = playerExclusive();
        if (playerDsp) {
            w.symptoms.helperStops += playerDsp->helperStops();
            fallback = fallback || playerDsp->helperFallbackActive();
            w.helperCpu[1] = playerDsp->helperCpuSnapshot();
            if (exclusive) chainRate = playerDsp->sampleRate();
        }
#endif
        w.ctx.playerPlaying = filePlayer.isPlaying();
        w.ctx.helperFallbackActive = fallback;
        w.ctx.bridgeOutRateHz = bst.dstRate > 0 ? bst.dstRate : ownTarget;
        w.bridgePrefilling = bst.active && !bst.prefilled;   // előtöltés alatt (ha jön bemenet) a mérés nem számít
        // NINCS MEGVALÓSÍTVA: outputNotOurs és bridgeSilentIdle (Linuxon nincs forrásuk; hamis marad)

        // A motor futó tényei
        const unsigned usable = ov::usableCores();
        ov::Facts& f = w.facts;
        f.cores = usable;
        const bool uActive = filePlayer.isUpsampleActive();
        const uint32_t uSrc = filePlayer.upsampleSrcRate();
        const uint32_t streamTarget = filePlayer.targetRateInUse();
        const int eng = filePlayer.engineInUse();
        // Két szálra csak a libsoxr-ág bont (UpsampleEngine::init); az FFT-motoroknál a kért 2 szál mellett is 1 fut
        const bool split = eng == 0 && filePlayer.upsampleThreadsInUse() == 2;
        const int workerCore = filePlayer.upsampleWorkerCore();
        f.player.active = uActive && eng >= 0 && uSrc > 0 && streamTarget > uSrc;
        f.player.engine = std::max(eng, 0);
        f.player.precision = filePlayer.precisionInUse();
        f.player.sourceRate = uSrc;
        f.player.targetRate = streamTarget;
        f.player.threadsInUse = split ? 2 : 1;
        f.player.stereo = true;   // a lejátszó felmintavételezője mindig két csatornát kap (a monót előbb sztereóra keveri)
        f.player.threadsShareCore = usable <= 1 || (split && workerCore >= 0 && workerCore == filePlayer.dedicatedCoreApplied());
        f.live.active = bridgeOn && bst.srcRate > 0 && bst.dstRate > bst.srcRate;
        f.live.engine = bst.engineType;
        f.live.precision = node.liveBridgePrecisionInUse();
        f.live.sourceRate = bst.srcRate;
        f.live.targetRate = bst.dstRate;
        f.live.threadsInUse = node.liveBridgeThreadsInUse();
        f.live.stereo = true;
        f.live.threadsShareCore = usable <= 1;   // a híd szálait senki nem rögzíti magra
        const bool firHelpers = (p.has(kFlagMono) && p.monoMode >= mono::kModeFir) ||
                                (p.subsonicHz > 0 && p.subsonicMode >= mono::kModeFir);
        // A zónák segédszálainak CPU-idejét nem mérjük: bekapcsolt zónáknál a „futhat segédszál” óvatos feltevés marad
        f.helpersRunning = zonesOn || p.has(kFlagConvolver) || firHelpers;
        f.dspModulesActive = node.chain.modifiesSignalHere(p);
        f.outputRate = chainRate;
        // A fokozat ugyanúgy, ahogy a state.quality adja: a mentett mezők ÉS a felmintavételezési szűrő egyezése
        int32_t tier = liveq::matchTierParams(p);
        if (!liveq::matchesUpsample(o, tier)) tier = liveq::kTierNone;
        f.tier = static_cast<ov::Tier>(tier);
        f.localFile = filePlayer.audibleIsPlainFile();
        f.engineSetting = o.upsampleEngine;
        f.maxRateSetting = o.upsampleMaxRate;
        f.applyBusy = advisorBusy.load(std::memory_order_relaxed);
        f.preloadOn = o.preload;
        f.advisorEnabled = o.loadAdvisor;
        f.upsampleOn = o.upsampleRule != audioopt::UpsampleRule::Off;
        f.systemAudioOn = o.upsampleSystemAudio;
        f.upsampleThreadsSetting = o.upsampleThreads;
        f.precisionSetting = o.upsamplePrecision;
        f.legacyCurrentTarget = uActive ? filePlayer.upsampleTargetRate() : uSrc;

        // Beállási kulcs: ha bármelyik eleme változik, a következő másodpercek mérése nem számít
        ov::SettleKey& k = w.settleKey;
        k.playerEpoch = filePlayer.settleEpoch();
        k.streamRate = streamTarget;
        k.exclusive = exclusive;
        k.bridgeOn = bst.active;
        k.bridgeSrcRate = bst.srcRate;
        k.bridgeDstRate = bst.dstRate;
        k.bridgeEngine = bst.engineType;
        k.graphRate = node.actualGraphRate();
        k.outputDevice = std::hash<std::string>{}(node.outputTarget());
        // A segédszálas modulok újraépülése (új IR, a FIR-módok és a határfrekvenciák, a quantum): az áttűnés alatt két
        // példány ír ugyanabba a számlálóba, ezért a váltás utáni másodpercek hányada nem megbízható
        uint64_t ce = loadChainEpoch.load(std::memory_order_relaxed);
        const auto mix = [&ce](uint64_t v) { ce = (ce ^ v) * 1099511628211ull; };
        mix(p.has(kFlagConvolver) ? 1u : 0u);
        mix(p.has(kFlagMono) ? 1u : 0u);
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.monoMode)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicHz)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicMode)));
        mix(static_cast<uint64_t>(std::lround(static_cast<double>(p.monoFreqHz) * 10.0)));
        mix(node.actualQuantum());
        k.chainEpoch = ce;
        return w;
    }, load::defaultThresholdPct());

    // ---------------------------------------------------------------------------------------------------------
    // Terhelés-tanácsadó, beavatkozás (3b; terv 4.2 és 5.2). A könnyítő lépést a figyelő bírálja el (szerepel-e most a
    // javaslatok között), a motor írja be a beállításokba, és a lejátszó a szóló számot a helyén újranyitja. Az
    // érvényben lévő könnyítések a load_advisor.json fájlban is megvannak, így a visszavonás újraindítás után is megy.
    // ---------------------------------------------------------------------------------------------------------
    const auto advisorStore = [&] {   // advisorMu alatt: a pillanatkép mentése és az `applied` töredék frissítése
        if (!advisorLog.saveToFile(advisorPath)) std::cerr << "[Terhelés] Figyelem: a load_advisor.json nem írható.\n";
        std::lock_guard<std::mutex> lk(advisorJsonMu);
        advisorAppliedJson = advisorLog.json();
    };
    // A tanácsadó a beállításokat a kliensek útja MELLETT írja (a lenti külső burkolók nélkül): a saját írása nem
    // „külső beállításváltás”, nem oldja fel az állapotot.
    const auto advisorSetParams = cb.setParams;
    const auto advisorWriteParams = [&, advisorSetParams](ParamData p) {
        p.set(kFlagInitialized, true);
        sanitizeParams(p);
        advisorSetParams(p);
    };
    const auto advisorApply = [&](ov::StepId id, int64_t to) -> LoadAdvisorResult {
        LoadAdvisorResult res;
        std::lock_guard<std::mutex> alk(advisorMu);
        struct Busy {
            std::atomic<bool>& f;
            explicit Busy(std::atomic<bool>& x) : f(x) { f.store(true); }
            ~Busy() { f.store(false); }
        } busy(advisorBusy);
        const uint64_t now = ov::watchClockMs();
        ov::Option opt;
        switch (loadWatcher.requestApply(id, to, now, &opt)) {
        case ov::ApplyResult::Busy:
            res.code = LoadAdvisorResult::Code::Busy;
            return res;
        case ov::ApplyResult::NotOffered:
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        default:
            break;
        }
        ParamData p;
        { std::lock_guard<std::mutex> lk(paramMutex); p = current; }
        const ParamData pBefore = p;
        ov::AppliedEntry step;
        bool planned = false;
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            audioopt::AudioOptions o = audioOpts;
            planned = ov::planStep(opt, o, p, step);
            if (planned) {
                advisorLog.record(step, static_cast<int64_t>(std::time(nullptr)));
                if (id == ov::StepId::Preload) advisorLog.commitLast();   // nincs mit visszaigazolni (a következő számtól hat)
                advisorLastApplyMs = now;
                advisorStore();
                ov::writeEntry(step, o, p);
                if (!(o == audioOpts)) {
                    commitAudioLocked(o, dsdDop);
                    res.optsChanged = true;
                }
            }
        }
        if (!planned) {   // a listán szerepelt, de az értéke nem írható be: az állapot visszaáll
            loadWatcher.abortApply(now);
            res.code = LoadAdvisorResult::Code::Failed;
            return res;
        }
        if (std::memcmp(&p, &pBefore, sizeof(ParamData)) != 0) {
            advisorWriteParams(p);
            res.paramsChanged = true;
        }
        std::cout << "[Terhelés] Könnyítés: " << ov::stepJson(opt.id, opt.hasValue, opt.from, opt.to) << "\n";
        // A lejátszó a futó számra csak újranyitással veszi át (a setUpsampleOptions csak eltárol). A híd magától
        // újrakonfigurál. A fokozat és az előbetöltés a meglévő útjukon, a következő számtól hat.
        if (ov::isConverterStep(id) && (opt.paths & ov::kPathPlayer) != 0) filePlayer.reopenForSettings();
        return res;
    };
    const auto advisorUndo = [&]() -> LoadAdvisorResult {
        LoadAdvisorResult res;
        std::lock_guard<std::mutex> alk(advisorMu);
        if (advisorLog.empty()) {
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        }
        ParamData p;
        { std::lock_guard<std::mutex> lk(paramMutex); p = current; }
        ov::ActionLog::Change ch;
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            audioopt::AudioOptions o = audioOpts;
            ch = advisorLog.undoAll(o, p);
            if (ch.params && p.qualityTier == liveq::kTierBest) liveTier.store(p.qualityTier);   // a híd előbb a fokozatot lássa
            if (ch.opts) commitAudioLocked(o, dsdDop);
        }
        advisorStore();
        if (ch.params) advisorWriteParams(p);
        loadWatcher.notifyUndo(ov::watchClockMs());   // visszavonás után mindig `snoozed` (különben hurok)
        std::cout << "[Terhelés] A könnyítések visszavonva.\n";
        if (ch.stream) filePlayer.reopenForSettings();   // a szóló szám is a visszaállított beállítással menjen
        res.optsChanged = ch.opts;
        res.paramsChanged = ch.params;
        return res;
    };
    // Külső beállításváltás (kliens üzenete, visszaállítás): az érintett könnyítés kiesik a listából; terhelést
    // érintő váltásnál a figyelő állapota is feloldódik és beállási idő indul.
    const auto advisorExternalChange = [&](bool loadRelevant) {
        {
            std::lock_guard<std::mutex> alk(advisorMu);
            if (!advisorLog.empty()) {
                audioopt::AudioOptions o;
                { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
                ParamData p;
                { std::lock_guard<std::mutex> lk(paramMutex); p = current; }
                if (advisorLog.prune(o, p)) advisorStore();
            }
        }
        if (loadRelevant) loadWatcher.notifyLoadSettingsChanged();
    };
    // Képességjelző (terv 5.1): ez a motor ismeri az új mezőket és mind a négy üzenetet (load_advisor_apply / _undo /
    // _snooze, live_upsample_retry). A felület ebből dönti el, hogy az új sávot mutatja-e.
    loadWatcher.setAnnounceV2(true);
    // A figyelő eseményei (a figyelő szálán, a figyelő zárjai nélkül)
    loadWatcher.setEventHandler([&](ov::Event ev, const ov::Option&) {
        if (ev != ov::Event::ApplyConfirmed && ev != ov::Event::ApplyFailed) return;
        std::lock_guard<std::mutex> alk(advisorMu);
        if (ev == ov::Event::ApplyConfirmed) {
            advisorLog.commitLast();
            return;
        }
        // Sikertelen alkalmazás: a futó adatfolyam a határidőig nem vette át a lépést. A pillanatkép visszaíródik.
        // Ha közben már új lépés érkezett (a kérés megelőzte ezt a kezelőt), az marad: csak lejárt lépés íródik vissza.
        const uint64_t age = load::counterDelta(advisorLastApplyMs, ov::watchClockMs());
        if (age + 1500 < loadWatcher.applyTimeoutMs()) return;
        ParamData p;
        { std::lock_guard<std::mutex> lk(paramMutex); p = current; }
        ov::ActionLog::Change ch;
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            audioopt::AudioOptions o = audioOpts;
            ch = advisorLog.rollbackLast(o, p);
            if (ch.params && p.qualityTier == liveq::kTierBest) liveTier.store(p.qualityTier);   // a híd előbb a fokozatot lássa
            if (ch.opts) commitAudioLocked(o, dsdDop);
        }
        advisorStore();
        if (ch.params) advisorWriteParams(p);
        std::cout << "[Terhelés] A könnyítés a határidőig nem lépett életbe; a beállítás visszaírva.\n";
        if (ch.stream) filePlayer.reopenForSettings();
        advisorAsync.fetch_or(1u | (ch.opts ? 2u : 0u) | (ch.params ? 4u : 0u), std::memory_order_relaxed);
    });
    cb.loadAdvisorCommand = [&](const std::string& command, const std::string& idName, const json::Value* to) {
        LoadAdvisorResult res;
        if (command == "undo") return advisorUndo();
        if (command == "snooze") {
            // `resolved` állapotban bezárás, különben „Most nem” (9.8 K1); alkalmazás közben nem megy
            if (!loadWatcher.snoozeOrDismiss(ov::watchClockMs())) res.code = LoadAdvisorResult::Code::Busy;
            return res;
        }
        if (command == "live_retry") {
            // live_upsample_retry: a védőháló tiltásának feloldása a futó forrásmunkameneten belül (terv 4.5). Ha a
            // védőháló nem tilt, nincs mit újrapróbálni. A feloldás a PipeWire hurok szálán történik; az élő út
            // figyelője másodpercenként kéri a felmintavételezést, így a híd a feloldás után magától újraindul.
            if (!node.liveUpsampleSafetyOff()) {
                res.code = LoadAdvisorResult::Code::NotOffered;
                return res;
            }
            node.retryLiveUpsampleAfterSafetyOff();
            { std::lock_guard<std::mutex> lk(liveMu); liveWake = true; }
            liveCv.notify_all();
            return res;
        }
        ov::StepId id = ov::StepId::Preload;
        int64_t toVal = 0;
        if (command != "apply" || !ov::stepIdFromName(idName, id) || !ov::parseStepTo(id, to, toVal)) {
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        }
        return advisorApply(id, toVal);
    };
    cb.loadAdvisorPoll = [&]() {
        LoadAdvisorResult res;
        const uint32_t a = advisorAsync.exchange(0, std::memory_order_relaxed);
        if ((a & 1u) != 0) {
            res.code = LoadAdvisorResult::Code::Failed;
            res.optsChanged = (a & 2u) != 0;
            res.paramsChanged = (a & 4u) != 0;
        }
        return res;
    };
    // A kliensek beállító útjai mostantól jelzik a tanácsadónak a külső váltást
    {
        const auto base = cb.setAudioOptions;
        cb.setAudioOptions = [&, base](const json::Value& v) {
            audioopt::AudioOptions before, after;
            { std::lock_guard<std::mutex> lk(audioMutex); before = audioOpts; }
            base(v);
            { std::lock_guard<std::mutex> lk(audioMutex); after = audioOpts; }
            advisorExternalChange(ov::loadSettingsDiffer(before, after));
        };
    }
    {
        const auto base = cb.setParams;
        cb.setParams = [&, base](const ParamData& p) {
            ParamData before;
            { std::lock_guard<std::mutex> lk(paramMutex); before = current; }
            base(p);
            advisorExternalChange(ov::loadSettingsDiffer(before, p));
        };
    }
    {
        const auto base = cb.setIr;
        cb.setIr = [&, base](IrData&& ir) {
            base(std::move(ir));
            loadWatcher.notifyLoadSettingsChanged();   // új impulzusválasz: a konvolver terhe más
        };
    }
    {
        const auto base = cb.setOutputSink;
        cb.setOutputSink = [&, base](const std::string& target) {
            base(target);
            loadWatcher.notifyLoadSettingsChanged();   // másik kimeneti eszköz
        };
    }
    {
        const auto base = cb.restoreRequest;
        cb.restoreRequest = [&, base](const std::string& type, const json::Value& msg) {
            base(type, msg);
            if (type == "restore_choice") advisorExternalChange(true);   // a mentett beállítások most léptek életbe (vagy nem)
        };
    }
    // Indulás: a pillanatkép betöltése. Ami már nem a tanácsadó által beírt értéken áll, kiesik; ha a felület még
    // megkérdezi, mit állítson vissza, az ellenőrzés a válasz után fut (fent, restore_choice).
    {
        std::lock_guard<std::mutex> alk(advisorMu);
        if (!advisorLog.loadFromFile(advisorPath))
            std::cerr << "[Terhelés] A load_advisor.json hibás: nincs visszavonható könnyítés.\n";
        if (!advisorLog.empty() && !restorePending.load()) {
            audioopt::AudioOptions o;
            { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
            ParamData p;
            { std::lock_guard<std::mutex> lk(paramMutex); p = current; }
            if (advisorLog.prune(o, p)) advisorLog.saveToFile(advisorPath);
        }
        std::lock_guard<std::mutex> lk(advisorJsonMu);
        advisorAppliedJson = advisorLog.json();
    }
    // Jelút és késleltetés a felület állapotsorába: quantum, a DSP saját késleltetése, terhelés, bitpontosság
    {
        auto base = cb.statusFields;
        cb.statusFields = [&, base]() {
            std::string s = base ? base() : std::string();
            s += ",\"preload\":" + filePlayer.preloadJson() + ",\"quiet\":" + quiet.json();   // a szám betöltése a memóriába: állapot, a kimaradás oka
            const double sr = std::max<uint32_t>(1, node.sampleRate.load());
            const uint32_t q = node.actualQuantum();
            ParamData p = paramGate.effective();
            bool multiAlters = false;
            {
                std::lock_guard<std::mutex> lk(multiMutex);
                multiAlters = multiout::altersSignal(liveMulti(), [](const ParamData& z) { return AetherChain::modifiesSignal(z); });
            }
            const size_t eqLat = p.has(kFlagEq) ? node.chain.eqLatencySamples() : 0;
            const size_t limLat = p.has(kFlagLimiter) ? node.chain.limiterLatencySamples() : 0;
            const size_t convLat = p.has(kFlagConvolver) && q ? node.chain.convolverLatencySamples() : 0;
            // A teljes DSP-késleltetés (a Loudness, a mélyvágás és a mono FIR-je is); az eqLat / limLat / convLat mezők maradnak
            const double dspMs = 1000.0 * static_cast<double>(node.chain.dspLatencySamples(q)) / sr;
            const double bufMs = 1000.0 * q / sr;
            int reqBuf = 0;
            bool keep = false;
            { std::lock_guard<std::mutex> lk(audioMutex); reqBuf = audioOpts.bufferFrames; keep = audioOpts.keepAwake; }
            bool dopActive = false;
            bool dopWant = false;
            bool dsdNative = false;
            uint32_t dopDsdRate = 0;
            std::string dopFb, dsdFormat;
#if defined(AQ_HAVE_ALSA)
            dopActive = filePlayer.isDopActive();
            dopWant = filePlayer.dsdDop();
            dopDsdRate = filePlayer.dopDsdRate();
            dopFb = filePlayer.dopFallbackReason();
            if (dopActive && alsaRaw && alsaRaw->isNativeDsd()) {   // natív DSD (DSD_U32 / U16 / U8), nem DoP
                dsdNative = true;
                dsdFormat = alsaRaw->nativeDsdFormat();
            }
#endif
            // Bluetooth-kimeneten nincs bitpontos átvitel (tömörített codec: SBC/AAC/aptX stb.)
            const bool isBtOutput = sinkKind(cachedCurrentSink) == "bluetooth";
            // A lánc mellett a lejátszó mintái is számítanak (dekóder, ReplayGain; közvetlen ALSA-nál a hangkártya formátuma is)
            player::FilePlayer::DirectOutput direct;
            bool isDirect = false;
#if defined(AQ_HAVE_ALSA)
            if (playerExclusive() && alsaRaw) {
                isDirect = true;
                direct = alsaRaw->directOutput();
                direct.volumeTouches = playerDsp->volumeTouches();
            }
#endif
            const bool transparent = !isBtOutput && (dopActive || (!node.chain.modifiesSignalHere(p) && !multiAlters &&
                                                                   filePlayer.samplesIntact(isDirect ? &direct : nullptr)));
            const bool dspTransparent = dopActive || !node.chain.modifiesSignalHere(p);
            char buf[720];
            std::snprintf(buf, sizeof(buf),
                          ",\"path\":{\"quantum\":%u,\"bufReq\":%d,\"bufMs\":%.2f,\"eqLat\":%zu,\"limLat\":%zu,\"convLat\":%zu,"
                          "\"dspMs\":%.2f,\"totalMs\":%.1f,\"load\":%.1f,\"peak\":%.1f,\"overruns\":%u,\"transparent\":%s,"
                          "\"dspTransparent\":%s,\"keepAwake\":%s,\"playerRate\":%u,\"playerGain\":%.2f,"
                          "\"dop\":{\"want\":%s,\"active\":%s,\"dsdRate\":%u,\"fallback\":\"%s\",\"native\":%s,\"format\":\"%s\"}}",
                          q, reqBuf, bufMs, eqLat, limLat, convLat, dspMs, 2.0 * bufMs + dspMs, 100.0 * node.dspLoad(),
                          100.0 * node.takeDspPeak(), node.overruns(), transparent ? "true" : "false",
                          dspTransparent ? "true" : "false",
                          keep && node.keepAwakeActive() ? "true" : "false", filePlayer.streamRate(),
                          filePlayer.hasTrack() ? filePlayer.currentGainDb() : 0.0f,
                          dopWant ? "true" : "false", dopActive ? "true" : "false",
                          dopDsdRate, dopFb.c_str(), dsdNative ? "true" : "false", dsdFormat.c_str());
            const bool uActive = filePlayer.isUpsampleActive();
            const uint32_t uSrc = filePlayer.upsampleSrcRate();
            const uint32_t uTgt = filePlayer.upsampleTargetRate();
            uint32_t uActual = node.actualGraphRate();
#if defined(AQ_HAVE_ALSA)
            if (playerSel && playerSel->exclusiveActive()) {
                uActual = playerSel->actualRate();
            }
#endif
            const bool uResampleWarn = uActive && uActual > 0 && uTgt > 0 && uActual != uTgt;
            const std::string uReason = filePlayer.upsampleReason();
            const uint64_t uClipped = filePlayer.upsampleClippedSamples();
            const uint64_t uProcessed = filePlayer.upsampleProcessedFrames();
            const double uDelayMs = filePlayer.upsampleDelayMs();
            char ubuf[384];
            std::snprintf(ubuf, sizeof(ubuf),
                          ",\"upsample\":{\"active\":%s,\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                          "\"resampleWarning\":%s,\"reason\":\"%s\",\"clippedSamples\":%llu,"
                          "\"processedFrames\":%llu,\"delayMs\":%.2f}",
                          uActive ? "true" : "false", uSrc, uTgt, uActual,
                          uResampleWarn ? "true" : "false", uReason.c_str(),
                          static_cast<unsigned long long>(uClipped),
                          static_cast<unsigned long long>(uProcessed), uDelayMs);
            // Élő út (más programból az Aqulify eszközre szóló hang): saját motor (libsoxr / Aqulify FFT64 / FFT-DD) vagy PipeWire
            char lbuf[384];
            bool liveSafetyOff = false, liveShort = false, liveShortFailed = false;
            {
                std::lock_guard<std::mutex> lk(liveMu);
                const bool ownOn = node.liveUpsampleActive() && liveOwnTarget > 0;
                const auto bst = ownOn ? node.liveUpsampleStatus() : livebridge::BridgeStatus{};
                liveShort = bst.shortPath;
                liveShortFailed = bst.shortFailed;
                const std::string guardReason = (!ownOn && liveOwnTarget > 0) ? node.liveUpsampleGuardReason() : std::string();
                const bool active = ownOn || liveForced > 0;
                const char* conv = ownOn
                    ? audioopt::upsampleConverterCode(bst.engineType)
                    : (liveForced > 0 ? "pipewire" : "none");
                const uint32_t tgtRate = ownOn ? liveOwnTarget : liveForced;
                const std::string effectiveReason = active ? std::string()
                                                           : (!guardReason.empty() ? guardReason : liveState.reason);
                std::snprintf(lbuf, sizeof(lbuf),
                              ",\"liveUpsample\":{\"active\":%s,\"ownEngine\":%s,\"engine\":%d,"
                              "\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                              "\"latencyMs\":%.1f,\"driftPpm\":%.1f,\"underruns\":%llu,"
                              "\"reason\":\"%s\",\"dacRatesKnown\":%s,\"converter\":\"%s\"}",
                              active ? "true" : "false",
                              ownOn ? "true" : "false",
                              ownOn ? bst.engineType : 0,
                              ownOn ? bst.srcRate : liveState.srcRate,
                              tgtRate, node.actualGraphRate(),
                              ownOn ? node.bridgeDelayMs(bst.latencyMs) : 0.0,
                              ownOn ? bst.driftPpm : 0.0,
                              static_cast<unsigned long long>(ownOn ? bst.underruns : 0),
                              jsonEscape(effectiveReason).c_str(), liveDacKnown ? "true" : "false", conv);
                // Végső védőháló (terv 4.5 / M5): a saját motoros felmintavételezést súlyos, tartós akadozás kapcsolta
                // ki, és a tiltás még él. A `reason` régi értéke (rate_mismatch) a régi klienseknek marad.
                liveSafetyOff = !ownOn && node.liveUpsampleSafetyOff();
            }
            std::string liveJson = lbuf;
            // Új mezők, csak amikor igazak: a híd rövid úton szól, illetve a rövid út ezen a gépen elakadt
            for (const auto& [on, key] : { std::pair<bool, const char*>{ liveShort, "shortPath" }, { liveShortFailed, "shortFailed" } })
                if (on && !liveJson.empty() && liveJson.back() == '}') liveJson.insert(liveJson.size() - 1, std::string(",\"") + key + "\":true");
            // Új mező, csak amikor igaz (terv 5.1); a tanácsadó kapcsolójától független.
            if (liveSafetyOff && !liveJson.empty() && liveJson.back() == '}') {
                liveJson.insert(liveJson.size() - 1, ",\"safetyOff\":true");
            }
            {   // a kimenet késése, ahogy a rendszer jelzi (ismeretlen, amíg nincs hangfolyam)
                char obuf[48];
                const double outMs = node.outputDelayMs();
                if (outMs >= 0.0 && std::snprintf(obuf, sizeof(obuf), ",\"liveOutputMs\":%.1f", outMs) > 0) liveJson += obuf;
            }
            const bool dspBypassed = node.chain.dspBypassedForRate() || filePlayer.streamRate() > audioopt::kMaxDspRate;
            // A figyelő json()-ja csak olvas: az állapot a saját ütemén lép, nem a kliensek kérésein. Az érvényben
            // lévő könnyítések (`applied`, `appliedAt`) kész töredéke a tanácsadó listájából jön.
            std::string applied;
            { std::lock_guard<std::mutex> lk(advisorJsonMu); applied = advisorAppliedJson; }
            return s + buf + ubuf + liveJson +
                   loadWatcher.json(load::overload::LegacyLive{ filePlayer.underruns(), dspBypassed,
                                                                filePlayer.upsampleThreadsInUse(),
                                                                filePlayer.dedicatedCoreApplied() },
                                    applied);
        };
    }
    cb.getLanguage = [] { return aq_i18n::savedLanguage(); };
    cb.setLanguage = [&playlists](const std::string& l) {
        if (!aq_i18n::set(l)) return;
        if (!aq_i18n::saveLanguage(l)) std::cerr << "[Nyelv] Figyelem: a language.txt nem írható.\n";
        library::relocalizeDefaultSmartLists(playlists, aq_i18n::code());
    };
    // A legújabb kiadás ellenőrzése (6 óránként, a rendszer curl programjával; AQULIFY_NO_UPDATE_CHECK=1: kikapcsolva).
    // A híd előtt jön létre, így utána szűnik meg (a híd a statusJson-t hívja).
    if (!std::getenv("AQULIFY_NO_UPDATE_CHECK")) {
        versionChecker.start(vercheck::fetchWithCurl, AQULIFY_VERSION);
        cb.versionStatus = [&versionChecker] { return versionChecker.statusJson(); };
    }
    cb.errorReportStatus = [&reportService] { return reportService.statusJson(); };
    cb.errorReportPreview = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                             std::string& preview, size_t& bytes, bool& configured) {
        reportService.buildPreview(kind, symptom, note, preview, bytes, configured);
    };
    cb.errorReportSend = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                          std::function<void(bool, long long, const std::string&)> onDone) {
        reportService.sendAsync(kind, symptom, note, [onDone = std::move(onDone)](const aq::report::SendResult& r) {
            if (onDone) onDone(r.ok, r.id, r.error);
        });
    };
    cb.errorReportSave = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                          std::string& filename, std::string& err) {
        return reportService.saveReport(kind, symptom, note, filename, err);
    };
    cb.errorReportDismissPrevious = [&reportService] { reportService.dismissPrevious(); };
    cb.errorLogRead = [&reportService](int lines, int& outLines) { return reportService.readLog(lines, outLines); };

    // Boot-partíciós aqulify-reset ellenőrzése még a híd indulása előtt
    {
        const auto resetRes = headless::applyBootReset(headless::defaultBootDirs(),
                                                       linux_store::configDir(true) + "/remote.json");
        if (resetRes.triggered) {
            std::cout << "[Headless] aqulify-reset észlelve (" << resetRes.flagPath
                      << "): párosítások törölve=" << (resetRes.configCleared ? "igen" : "nem")
                      << ", jelzőfájl törölve=" << (resetRes.flagRemoved ? "igen" : "nem") << ".\n";
            if (!resetRes.error.empty()) std::cerr << "[Headless] Figyelem: " << resetRes.error << "\n";
        }
    }

    std::cout << aq::linux_headless::formatLogLine(headlessDec) << "\n";
    if (const std::string w = aq::linux_headless::lingerWarning(headlessDec, aq::linux_headless::currentUserName());
        !w.empty())
        std::cout << w << "\n";

    std::unique_ptr<WebSocketBridge> bridge;
    for (int p : ports) {
        auto b = std::make_unique<WebSocketBridge>(p);
        b->setHeadlessMode(headlessDec.headless);
        // Képernyő nélküli (headless) első indítás: automatikusan gazdátlan (claimable) módban indul
        b->setRemoteAtStart(listenLan ? WebSocketBridge::RemoteAtStart::On
                            : headlessDec.headless ? WebSocketBridge::RemoteAtStart::OnIfNew : WebSocketBridge::RemoteAtStart::AsSaved);
        if (b->start(cb)) {
            if (ports.size() > 1 && p != kEnginePorts[0]) defaultPortBusy.store(true, std::memory_order_relaxed);
            bridge = std::move(b);
            break;
        }
        std::cout << "[Info] A " << p << " port foglalt, a következőt próbálom.\n";
    }
    if (!bridge) {
        std::cerr << "[Hiba] Minden kapcsolódási port foglalt; a felület nem tud csatlakozni.\n"
                     "       Ellenőrizd: ss -ltnp | grep -E '4781|8080'\n";
        node.shutdown();
        return 1;
    }

    if (listenLan) {
        std::cout << "[Hálózat] Távvezérlés parancssorból bekapcsolva (--listen lan).\n";
    } else if (bridge->remoteStartedAsNew()) {
        std::cout << "[Headless] Képernyő nélküli mód: gazdátlan beállítás aktív (mDNS claimable=1).\n";
    }

    Saver saver{ &paramMutex, &current, &dirty, &lastChange };
    node.addTimer(saveTick, &saver, 1000);

    // Beépített hibajelentés: őrszál, állapotfájl, az előző futás rendellenes végének helyi jelentése (küldés nincs)
    {
        aq::health::Config hc;
        hc.dir = diagDir;
        hc.logPath = diagDir + "/engine.log";
        hc.version = AQULIFY_VERSION;
        hc.platform = "linux";
        hc.package = installKind;
        { std::lock_guard<std::mutex> lk(audioMutex); hc.enabled = audioOpts.errorReports; }
        hc.crashHandlers = true;
        if (const char* s = std::getenv("AQULIFY_WATCHDOG_SECONDS"); s && std::atof(s) >= 1.0) hc.thresholdSec = std::atof(s);
        for (const auto& n : aq::report::namesFromJson(linux_store::loadRemote())) hc.scrubNames.push_back(n);
        for (const auto& n : aq::report::namesFromJson(linux_store::loadRemoteTargets())) hc.scrubNames.push_back(n);
        if (!health.start(hc)) std::cerr << "[Hibajelentés] A diagnosztikai mappa nem írható: " << diagDir << "\n";
        reportService.start(hc.dir, hc.logPath, hc.scrubNames, hc.enabled);
        reportService.setNamesProvider([] {
            std::vector<std::string> names;
            for (const auto& n : aq::report::namesFromJson(linux_store::loadRemote())) names.push_back(n);
            for (const auto& n : aq::report::namesFromJson(linux_store::loadRemoteTargets())) names.push_back(n);
            return names;
        });
    }
    health.setSection("system", systemSectionJson());
    // A motor állapota az állapotfájlba (2 s-onként, a PipeWire fő szálán; az őrszál csak ezt a másolatot olvassa)
    static std::function<void()> s_healthTick;
    int healthTicks = 0;
    s_healthTick = [&] {
        if (healthTicks++ % 15 == 0) health.setSoundCards(asoundSummary());
        audioopt::AudioOptions o;
        bool dop = false;
        { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; dop = dsdDop; }
        std::string path;
        uint32_t rate = node.sampleRate.load();
#if defined(AQ_HAVE_ALSA)
        if (filePlayer.isDopActive()) {
            const uint32_t dsd = filePlayer.dopDsdRate();
            const bool native = alsaRaw && alsaRaw->isNativeDsd();
            path = std::string(native ? "native DSD" : "DoP") + ", DSD" + std::to_string(dsd / 44100) + ", exclusive ALSA" +
                   (native ? " (" + alsaRaw->nativeDsdFormat() + ")" : std::string());
            rate = filePlayer.streamRate();
        } else if (playerExclusive()) {
            rate = playerDsp->sampleRate();
            path = "PCM " + std::to_string(rate) + " Hz, exclusive ALSA";
        } else
#endif
        {
            path = filePlayer.hasTrack() ? "PCM " + std::to_string(filePlayer.streamRate()) + " Hz, player via PipeWire"
                                         : "PipeWire (system sound through the Aqulify device)";
        }
        char buf[512];
        std::snprintf(buf, sizeof(buf),
                      "{\"path\":\"%s\",\"rate\":%u,\"player\":%s,\"dsp_streaming\":%s,\"dsp_load_pct\":%.1f,\"overruns\":%u,"
                      "\"player_underruns\":%llu,\"upsample\":%s,\"dsd_dop_setting\":%s,\"audio_opts\":",
                      jsonEscape(path).c_str(), rate, filePlayer.hasTrack() ? "true" : "false",
                      node.playbackStreaming.load() ? "true" : "false", 100.0 * node.dspLoad(), node.overruns(),
                      static_cast<unsigned long long>(filePlayer.underruns()), filePlayer.isUpsampleActive() ? "true" : "false",
                      dop ? "true" : "false");
        // „Nincs hang” diagnosztika: hová megy a kimenet (üres: a PipeWire alapértelmezettje), a kimeneti stream
        // állapota, mikor jött utoljára nem néma rendszerhang (-1: az indulás óta nem), és a kimenet hangereje/némítása
        const std::string target = node.outputTarget();
        const int volPct = cachedVolPct.load(std::memory_order_relaxed);
        const int volMut = cachedVolMuted.load(std::memory_order_relaxed);
        const std::string guardReason = node.liveUpsampleGuardReason();
        const std::string diag = "\"output_target\":\"" + jsonEscape(target.empty() ? std::string("(default)") : target) +
                                 "\",\"output_state\":\"" + node.playbackStateName() +
                                 "\",\"capture_rate\":" + std::to_string(node.captureRate()) +
                                 ",\"graph_rate\":" + std::to_string(node.actualGraphRate()) +
                                 ",\"live_upsample_active\":" + (node.liveUpsampleActive() ? "true" : "false") +
                                 ",\"live_upsample_guard\":\"" + jsonEscape(guardReason) +
                                 "\",\"input_signal_age_ms\":" + std::to_string(node.inputSignalAgeMs()) +
                                 ",\"output_volume_pct\":" + std::to_string(volPct) +
                                 ",\"output_muted\":" + (volMut < 0 ? "null" : (volMut ? "true" : "false")) +
                                 (pwPlayerRaw ? (std::string(",\"player_pw_state\":\"") + pwPlayerRaw->streamStateName() + "\"") : std::string()) + ",";
        std::string head(buf);
        head.insert(1, diag);   // a nyitó { után
        // A túlterhelés-figyelő pillanatképe (csak számok és rögzített szavak): "load":{...}
        health.setSection("engine", head + audioopt::toJson(o) + "," + loadWatcher.reportJson() + "}");
    };
    s_healthTick();
    node.addTimer([](void*, uint64_t) { if (s_healthTick) s_healthTick(); }, nullptr, 2000);
    loadWatcher.start();

    std::cout << "Fut. Leállítás: Ctrl+C (vagy systemctl --user stop aqulify).\n";
    node.run();

    std::cout << "[Info] Leállítás...\n";
    bridge->stop();
    videoCtl.stop();                      // a félbehagyott film helye megmarad
    playQueue.setVideoOutput(nullptr);
    // A figyelő szál a forrásai (lejátszó, csomópont, láncok) lebontása ELŐTT áll le: a stop() megvárja a futó ütemet,
    // utána a forrásolvasó többé nem fut. A híd (a json() egyetlen hívója) ekkor már áll.
    loadWatcher.stop();
    s_engineQuit = true;
    quiet.stop();                         // a memória védelme visszaáll
    filePlayer.setPlayGate(nullptr);
    filePlayer.setBeforePlayCallback(nullptr);
#if defined(AQ_HAVE_ALSA)
    if (playerSel) playerSel->setExclusiveChangedCallback(nullptr);
#endif
    player::pwBeforeOpenHook() = nullptr;
    player::pwAfterCloseHook() = nullptr;
    player::pwAllowedRatesHook() = nullptr;
    player::pwActualRateHook() = nullptr;
    filePlayer.stop();
    mediaSession.stop();
    {
        // Az utolsó beállítás marad a params.bin-ben: a következő indításkor visszaáll
        std::lock_guard<std::mutex> lk(paramMutex);
        if (dirty) linux_store::saveParams(current);
    }
    stopLiveThread();   // az élő út kényszere megszűnik, mielőtt az eredeti beállítás visszaáll
    {
        // A PipeWire mintavételi beállítása visszaáll (a program bezárása után a rendszer a régi)
        audioopt::AudioOptions off = audioOpts;
        off.rateMode = audioopt::RateMode::System;
        off.netRecv = false;
        off.upnp = false;
        applyAudio(off);
    }
#if defined(AQ_HAVE_SYSTEMD)
    tray.stop();
#endif
    const bool crashedDaemon = node.coreError.load();
    netReceiver.apply(false, "");   // a vevő az Aqulify eszköz megszűnése előtt álljon le
    node.shutdown();
    s_healthTick = nullptr;
    reportService.stop(); // nem vár hálózati időkorlátra
    health.stopClean();   // a „rendben leállt” jel: a következő indítás nem készít rendellenes-vég jelentést
    return crashedDaemon ? 2 : 0;
}
