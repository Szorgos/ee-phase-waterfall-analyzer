/**
 * @file test_output_turns.cpp
 * @brief Kié a hangkimenet (output_turns.hpp): átvétel halkítással, hatástalan kései hívások, egyidejű nyitás és zárás. A
 *        kimenet utánzat, saját „hangszállal”; TSAN alatt is futtatható.
 */
#include "output_turns.hpp"

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

using namespace ee_analyzer::player;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "[OK]  " : "[HIBA]", what);
    if (!ok) ++failures;
}
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

/** A közös DSP-lánc helye: egyszerre csak egy render-szál lehet benne. */
struct Chain {
    std::atomic<int> inside{ 0 }, clashes{ 0 };
};

/** Mint a Core Audio kimenete: nem szálbiztos megnyitás és lezárás, saját szál, a render a zárja alatt fut. */
class Fake final : public PlayerOutput {
public:
    explicit Fake(Chain& c) : chain_(c) {}
    ~Fake() override { close(); }
    bool open(uint32_t, RenderFn r, std::string*) override {
        Guard g(*this);
        stop();
        { std::lock_guard<std::mutex> l(m_); render_ = std::move(r); heard.clear(); }
        active_ = false;
        run_ = true;
        ++opens;
        th_ = std::thread([this] {
            std::vector<float> b(256 * 2);
            while (run_) {
                {
                    std::lock_guard<std::mutex> l(m_);
                    std::fill(b.begin(), b.end(), 0.0f);
                    if (active_ && render_) {
                        if (chain_.inside.fetch_add(1) != 0) ++chain_.clashes;
                        render_(b.data(), 256);
                        chain_.inside.fetch_sub(1);
                    }
                    if (heard.size() < 48000 * 8) heard.insert(heard.end(), b.begin(), b.end());
                }
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
        });
        return true;
    }
    void close() override {
        Guard g(*this);
        stop();
        std::lock_guard<std::mutex> l(m_);
        render_ = nullptr;
        ending = heard;
    }
    void setActive(bool a) override { active_ = a; }
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }
    void flush() override { ++flushes; }
    bool isOpen() const { return run_; }
    std::vector<float> take() { std::lock_guard<std::mutex> l(m_); return heard; }

    std::atomic<int> opens{ 0 }, flushes{ 0 }, misuse{ 0 };
    std::vector<float> heard, ending;   // ending: ami a legutóbbi lezárásig szólt

private:
    /** A megnyitás és a lezárás nem futhat egyszerre két szálon: a valódiban ez összeomlás. */
    struct Guard {
        explicit Guard(Fake& f) : f_(f) { if (f_.busy_.exchange(true)) ++f_.misuse; }
        ~Guard() { f_.busy_ = false; }
        Fake& f_;
    };
    void stop() { run_ = false; if (th_.joinable()) th_.join(); }
    Chain& chain_;
    std::mutex m_;
    RenderFn render_;
    std::thread th_;
    std::atomic<bool> run_{ false }, active_{ false }, busy_{ false };
};

static PlayerOutput::RenderFn tone(float level) {
    return [level](float* o, size_t n) { for (size_t i = 0; i < 2 * n; ++i) o[i] = level; };
}
static float steepest(const std::vector<float>& x) {
    float m = 0;
    for (size_t i = 2; i < x.size(); i += 2) m = std::max(m, std::abs(x[i] - x[i - 2]));
    return m;
}

int main() {
    Chain chain;
    OutputTurns turns;
    auto a = std::make_unique<Fake>(chain), b = std::make_unique<Fake>(chain);
    Fake &shared = *a, &exclusive = *b;
    MusicOutput music(std::move(a), turns), hog(std::move(b), turns);
    FilmOutput film(shared, turns);
    std::string err;

    std::printf("1. Átvétel\n");
    check(film.open(48000, tone(0.5f), &err), "szabad kimenet: a film megkapja");
    film.setActive(true);
    sleepMs(30);
    check(music.open(44100, tone(0.25f), &err), "film közben induló zene: megkapja");
    // a film első hangjától: az utánzat a bekapcsolás előtt csendet ad, és az ugrás nem az átvételé
    const std::vector<float> last(std::find(shared.ending.begin(), shared.ending.end(), 0.5f), shared.ending.end());
    check(!last.empty() && last.back() == 0.0f && steepest(last) < 0.5f / 400, "a film halkítva hallgat el, ugrás nélkül");
    check(film.taken() && shared.isOpen() && shared.opens == 2, "a kimenet a zenéé");
    music.setActive(true);
    const int flushes = shared.flushes;
    film.setActive(false);
    film.lock();
    film.flush();
    film.unlock();
    film.clearDspPauseFade();
    film.close();
    sleepMs(10);
    check(shared.isOpen() && shared.flushes == flushes && !shared.take().empty() && shared.take().back() == 0.25f, "a film kései hívásai hatástalanok: a zene szól tovább");
    check(film.dspLatencyFrames() == 0 && film.dspPauseFadeDone() && !film.startDspPauseFade(48000), "a film oldala nem vár semmire");
    check(!film.open(48000, tone(0.5f), &err) && !err.empty() && shared.isOpen(), "a film a zenétől nem veheti el");
    music.close();
    check(!shared.isOpen() && film.open(48000, tone(0.5f), &err) && !film.taken(), "a zene után a film ismét megkapja");
    music.close();
    music.setActive(false);
    music.flush();
    check(shared.isOpen(), "a zárt zenei kimenet hívásai a filmet nem zárják le");

    std::printf("2. Kizárólagos kimenet: ugyanaz a lánc\n");
    film.setActive(true);
    check(hog.open(96000, tone(0.1f), &err) && !shared.isOpen() && exclusive.isOpen() && film.taken(), "a megnyitása is elveszi a filmtől");
    hog.setActive(true);
    check(!film.open(48000, tone(0.5f), &err), "alatta film nem nyílik");
    hog.close();
    check(film.open(48000, tone(0.5f), &err), "utána igen");
    film.close();
    check(!shared.isOpen(), "a film rendes lezárása");

    std::printf("3. Szüneteltetett film: nincs mire várni\n");
    film.open(48000, tone(0.5f), &err);
    const auto t0 = std::chrono::steady_clock::now();
    music.open(48000, tone(0.2f), &err);
    check(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(100), "a zene rögtön indul");
    music.close();

    music.open(48000, tone(0.2f), &err);
    music.lock();
    std::atomic<int> step{ 0 };
    std::thread other([&] { step = 1; music.close(); step = 2; std::string e; music.open(48000, tone(0.3f), &e); step = 3; });
    sleepMs(30);
    const int during = step;
    music.flush();
    music.unlock();
    other.join();
    check(during == 1 && step == 3 && shared.isOpen(), "a lock és az unlock között más szál zár és nyit: az unlockig vár, ugyanaz a zár oldódik");
    music.lock();
    music.unlock();
    music.close();

    std::printf("4. Egyidejű nyitás, zárás és hívások öt szálról\n");
    std::atomic<bool> stop{ false };
    std::atomic<int> filmOpens{ 0 }, wrong{ 0 };
    std::mutex player;   // a FilePlayer saját zárja: a zene hívásai egymás után jönnek
    std::vector<std::thread> th;
    th.emplace_back([&] {
        std::string e;
        while (!stop) {
            if (film.open(48000, tone(0.5f), &e)) ++filmOpens;
            film.setActive(true);
            sleepMs(3);
            film.lock();
            film.flush();
            film.unlock();
            film.startDspPauseFade(48000);
            film.setActive(false);
            film.close();
        }
    });
    th.emplace_back([&] { while (!stop) { (void)film.dspLatencyFrames(); (void)film.dspPauseFadeDone(); (void)film.taken(); film.clearDspPauseFade(); std::this_thread::yield(); } });
    th.emplace_back([&] {   // a nyitással és a zárással nem egyeztetett zárolás mindkét zenei kimeneten
        while (!stop)
            for (MusicOutput* m : { &music, &hog }) {
                m->lock();
                m->flush();
                std::this_thread::yield();
                m->unlock();
            }
    });
    for (MusicOutput* m : { &music, &hog })
        th.emplace_back([&, m] {
            std::mt19937 r(m == &music ? 1 : 2);
            std::string e;
            while (!stop) {
                {
                    std::lock_guard<std::mutex> l(player);
                    if (!m->open(48000, tone(0.2f), &e)) ++wrong;
                    m->setActive(true);
                    sleepMs(static_cast<int>(r() % 4));
                    m->lock();
                    m->flush();
                    m->unlock();
                    m->close();
                }
                sleepMs(static_cast<int>(r() % 12));
            }
        });
    sleepMs(3000);
    stop = true;
    for (auto& t : th) t.join();
    std::printf("    a film %d-szer nyílt meg, a zene %d-szer\n", filmOpens.load(), exclusive.opens.load());
    check(filmOpens > 10 && exclusive.opens > 20, "mindkét fél sokszor sorra került");
    check(wrong == 0, "a zene mindig megkapta");
    check(shared.misuse == 0 && exclusive.misuse == 0, "a kimenetet soha nem nyitotta vagy zárta egyszerre két szál");
    check(chain.clashes == 0, "a láncot soha nem futtatta egyszerre két hangszál");
    check(!shared.isOpen() && !exclusive.isOpen(), "a végén minden zárva");

    std::printf("%s (%d hiba)\n", failures ? "SIKERTELEN" : "Minden rendben", failures);
    return failures ? 1 : 0;
}
