#pragma once
/**
 * @file natural_order.hpp
 * @brief Fájlnevek természetes sorrendje („2. rész” a „10. rész” előtt): a Zenetár és a film mappája ugyanezt használja.
 */
#include <cctype>
#include <string>

namespace ee_analyzer {

/** Rendezéshez: kisbetűs, a számokat számként hasonlítja ("2" < "10"), az elöl álló "The " / "A " nélkül nem bonyolítunk. */
inline bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const unsigned char ca = static_cast<unsigned char>(a[i]), cb = static_cast<unsigned char>(b[j]);
        if (std::isdigit(ca) && std::isdigit(cb)) {
            size_t ei = i, ej = j;
            while (ei < a.size() && std::isdigit(static_cast<unsigned char>(a[ei]))) ++ei;
            while (ej < b.size() && std::isdigit(static_cast<unsigned char>(b[ej]))) ++ej;
            const std::string na = a.substr(i, ei - i), nb = b.substr(j, ej - j);
            const size_t za = na.find_first_not_of('0'), zb = nb.find_first_not_of('0');
            const std::string sa = za == std::string::npos ? "0" : na.substr(za), sb = zb == std::string::npos ? "0" : nb.substr(zb);
            if (sa.size() != sb.size()) return sa.size() < sb.size();
            if (sa != sb) return sa < sb;
            i = ei;
            j = ej;
            continue;
        }
        const int la = std::tolower(ca), lb = std::tolower(cb);
        if (la != lb) return la < lb;
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

} // namespace ee_analyzer
