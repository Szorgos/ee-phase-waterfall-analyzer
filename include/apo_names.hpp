#pragma once
/**
 * @file apo_names.hpp
 * @brief Windows hangfeldolgozó (APO) osztálynevek besorolása – platformfüggetlen, ezért Linuxon is tesztelhető.
 *
 * A lejátszóoldali felismerés (`windows/engine/apo_detect.hpp`) és a mikrofonoldali (`room/mic_raw_state.hpp`)
 * közösen használja. Csak a Registryben talált osztálynevet (HKLM\SOFTWARE\Classes\CLSID\{…} alapértéke) sorolja be:
 *  - Equalizer APO: az osztálynév „EqualizerAPO” kezdetű;
 *  - a Windows beépített, rendszerszintű APO-i (Microsoft, audio engine, WM LFX/GFX, SysFx, CplPage…);
 *  - minden más gyártói feldolgozónak számít (pl. a hangkártya vagy a mikrofon gyártójáé).
 * Keskeny (UTF-8) és széles karakteres szövegre is működik; a kis- és nagybetűt csak ASCII-ban egyezteti.
 */
#include <string>

namespace aqulify::apo {

template <class C>
bool isEqApoClassName(const std::basic_string<C>& name) {
    static const char kPrefix[] = "EqualizerAPO";
    constexpr size_t n = sizeof(kPrefix) - 1;
    if (name.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (name[i] != static_cast<C>(kPrefix[i])) return false;
    return true;
}

/** A Windows beépített, rendszerszintű APO-ja-e (ezek nem gyártói feldolgozók). */
template <class C>
bool isSystemApoClassName(const std::basic_string<C>& name) {
    std::string low;
    low.reserve(name.size());
    for (C c : name) {
        const auto u = static_cast<unsigned long>(c);
        low.push_back(u < 0x80 ? static_cast<char>((u >= 'A' && u <= 'Z') ? u - 'A' + 'a' : u) : '?');
    }
    static const char* kSystemHints[] = {"microsoft", "windows audio", "audio engine", "audioendpoint", "wmalfxgfxdsp",
                                         "sysfx", "wm lfx", "wm gfx", "cplpage"};
    for (const char* h : kSystemHints)
        if (low.find(h) != std::string::npos) return true;
    return false;
}

/**
 * Gyártói hangfeldolgozó APO-osztálynév-e, amely a Windows megosztott módjában módosítja a hangot. Az Equalizer APO
 * és a Windows beépített alap APO-i nem számítanak gyártóinak; az üres név sem.
 */
template <class C>
bool isVendorApoClassName(const std::basic_string<C>& name) {
    return !name.empty() && !isEqApoClassName(name) && !isSystemApoClassName(name);
}

} // namespace aqulify::apo
