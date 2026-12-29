#pragma once
/**
 * @file page_lock.hpp
 * @brief A zene memóriájának védelme a lapozás ellen: egy terület rögzítése (mlock / VirtualLock), illetve Linuxon a motor saját
 *        szolgáltatásának lapozástiltása. Rendszergazdai jogot egyik sem kér; ha a rendszer nem engedi, a visszatérés ezt mondja meg.
 *
 * Mindkettő a folyamattal együtt szűnik meg, tartós rendszerbeállítást egyik sem ír.
 */
#include <cstddef>
#include <functional>
#include <string>

namespace ee_analyzer::pagelock {

/** A terület rögzítése a memóriában. Windowson előtte a folyamat munkakészletének alsó határa ennyivel nő. Nem valós idejű szálról. */
bool lock(void* p, size_t n);
/** Egy sikeres lock() párja, ugyanazzal a területtel, a terület felszabadítása előtt. */
void unlock(void* p, size_t n);
/** A rendszer hívása, amellyel a rögzítés történik: "mlock" vagy "virtuallock". */
const char* callName() noexcept;

/**
 * Linux: a motor saját szolgáltatásának (aqulify*.service) memory.swap.max értéke 0, amíg tart. Más vezérlőcsoporthoz nem nyúl: ha a
 * motor nem a saját szolgáltatásaként fut (pl. terminálból), abban más programok is vannak. A közvetlen írás az újraindítás után magától
 * az alapértékre áll vissza; a rendszer beállításainak újratöltése is felülírhatja, ezért a holds() visszaolvas.
 * Máshol az engage() mindig hamis.
 */
class SwapGuard {
public:
    explicit SwapGuard(std::string selfFile = "/proc/self/cgroup", std::string root = "/sys/fs/cgroup")
        : selfFile_(std::move(selfFile)), root_(std::move(root)) {}
    ~SwapGuard() { release(); }
    SwapGuard(const SwapGuard&) = delete;
    SwapGuard& operator=(const SwapGuard&) = delete;
    /**
     * Induláskor: egy összeomlott előző futás tiltásának feloldása. A systemd újraindításkor új csoportot ad, ezért a tiltás rendesen nem
     * marad meg; csak akkor, ha a régi csoport egy bent ragadt folyamat miatt nem szűnhetett meg. Ha az érték 0, a rendszer által ismert
     * beállítás íródik vissza (ha az is 0, a felhasználó kérte, és marad). ask: a szolgáltatás MemorySwapMax értéke; üres: a systemctl-től.
     */
    void recover(const std::function<std::string(const std::string& unit)>& ask = {});
    /** Igaz, ha a tiltás érvényben van (visszaolvasva). Ismételten hívható. */
    bool engage();
    /** Az eredeti érték visszaírása. */
    void release();

private:
    std::string selfFile_, root_;
    std::string file_, original_;   // nem üres, amíg a tiltás a miénk
};

} // namespace ee_analyzer::pagelock
