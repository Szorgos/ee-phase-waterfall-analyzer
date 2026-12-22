#pragma once
/**
 * @file tcc_access.hpp
 * @brief A macOS hozzáférési engedélyei (TCC): lekérdezés és kérés. Objective-C++ (blokkok).
 *
 * A Core Audio Tap a "Rendszerhang-felvétel" engedélyt kéri. Az állapot lekérdezésére nincs nyilvános függvény: a rendszer
 * TCC keretrendszerét (ugyanazt, amit a többi hangrögzítő is használ) futás közben töltjük be; ha nem érhető el, a rendszer
 * az első olvasáskor maga kérdez. A mikrofonengedély ugyanezen az úton megy (mikor kell: input_permission.hpp).
 */
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>

#include <functional>
#include <iostream>
#include <mutex>
#include <string>

#include "input_permission.hpp"

namespace ee_analyzer::mac {

enum class Tcc { Authorized, Denied, Unknown };

inline void* tccHandle() {
    static void* h = dlopen("/System/Library/PrivateFrameworks/TCC.framework/Versions/A/TCC", RTLD_NOW);
    return h;
}

inline Tcc tccPreflight(CFStringRef service = CFSTR("kTCCServiceAudioCapture")) {
    void* h = tccHandle();
    if (!h) return Tcc::Unknown;
    using Fn = long (*)(CFStringRef, CFDictionaryRef);
    auto f = reinterpret_cast<Fn>(dlsym(h, "TCCAccessPreflight"));
    if (!f) return Tcc::Unknown;
    const long r = f(service, nullptr);
    return r == 0 ? Tcc::Authorized : r == 1 ? Tcc::Denied : Tcc::Unknown;
}

inline bool tccRequest(void (^done)(bool granted), CFStringRef service = CFSTR("kTCCServiceAudioCapture")) {
    void* h = tccHandle();
    if (!h) return false;
    using Fn = void (*)(CFStringRef, CFDictionaryRef, void (^)(BOOL));
    auto f = reinterpret_cast<Fn>(dlsym(h, "TCCAccessRequest"));
    if (!f) return false;
    f(service, nullptr, ^(BOOL granted) { done(granted); });
    return true;
}

/** A mikrofonengedély állapota. Unavailable, ha a TCC nem érhető el, vagy a program nem kérheti (nincs indoklása). */
inline aq::inperm::Access micAccess() {
    using aq::inperm::Access;
    // Indoklás nélkül (pl. parancssori próbaprogram) a kérést a macOS a program leállításával bünteti
    if (!CFBundleGetValueForInfoDictionaryKey(CFBundleGetMainBundle(), CFSTR("NSMicrophoneUsageDescription"))) return Access::Unavailable;
    void* h = tccHandle();
    if (!h || !dlsym(h, "TCCAccessPreflight") || !dlsym(h, "TCCAccessRequest")) return Access::Unavailable;
    const Tcc t = tccPreflight(CFSTR("kTCCServiceMicrophone"));
    return t == Tcc::Authorized ? Access::Granted : t == Tcc::Denied ? Access::Denied : Access::Undecided;
}

/** A mikrofonengedély kérése háttérszálon: a hívó nem vár. A done bármely szálon jöhet, a felhasználó válasza után. */
inline void requestMicAccess(void (^done)(aq::inperm::Access)) {
    using aq::inperm::Access;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        if (!tccRequest(^(bool granted) { done(granted ? Access::Granted : Access::Denied); }, CFSTR("kTCCServiceMicrophone")))
            done(Access::Unavailable);
    });
}

/**
 * A motor és a beépített lejátszó közös mikrofonengedély-kapuja. A hívó sosem vár: a kérés háttérszálon fut, egyszerre egy.
 * Amíg nincs válasz, az állapotot 3 s-onként is lekérdezzük (ez nem nyit újabb ablakot), így a Rendszerbeállításokban
 * megadott engedély és az elveszett válasz után is továbbmegy.
 */
class MicPermission {
public:
    using Access = aq::inperm::Access;
    using Client = aq::inperm::Client;
    using Step = aq::inperm::Step;

    /** Soha nem szűnik meg: a felhasználó válasza a kilépés közben is jöhet. */
    static MicPermission& shared() {
        static MicPermission* p = new MicPermission;
        return *p;
    }

    /** Megnyitás előtt; ha nincs döntés, elindítja a kérést. Csak Step::Open után szabad megnyitni. */
    Step next(Client c, bool hasInputs, bool inputIsSource) {
        const Access now = hasInputs || inputIsSource ? micAccess() : Access::Unavailable;
        Step step;
        {
            std::lock_guard<std::mutex> lk(m_);
            step = gate_.next(c, hasInputs, inputIsSource, now);
        }
        if (step == Step::Ask) {
            MicPermission* self = this;
            requestMicAccess(^(Access a) { self->answer(a); });
            poll();
        }
        return step;
    }
    bool waiting(Client c) const {
        std::lock_guard<std::mutex> lk(m_);
        return gate_.waiting(c);
    }
    bool takeReady(Client c) {
        std::lock_guard<std::mutex> lk(m_);
        return gate_.takeReady(c);
    }
    void stopWaiting(Client c) {
        std::lock_guard<std::mutex> lk(m_);
        gate_.stopWaiting(c);
    }
    /** A válasz után hívódik, tetszőleges háttérszálon. */
    void setOnAnswer(std::function<void()> fn) {
        std::lock_guard<std::mutex> lk(m_);
        onAnswer_ = std::move(fn);
    }

private:
    void answer(Access a) {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (!gate_.answered(a)) return;
            fn = onAnswer_;
        }
        std::cout << "[Core Audio] Mikrofonengedély: "
                  << (a == Access::Granted ? "megadva" : a == Access::Denied ? "elutasítva" : "nem kérhető") << ".\n";
        if (fn) fn();
    }
    void poll() {
        MicPermission* self = this;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3'000'000'000LL), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            {
                std::lock_guard<std::mutex> lk(self->m_);
                if (!self->gate_.asking()) return;
            }
            const Access now = micAccess();
            if (now == Access::Undecided) self->poll();
            else self->answer(now);
        });
    }

    mutable std::mutex m_;
    aq::inperm::Gate gate_;
    std::function<void()> onAnswer_;
};

/** Van-e az eszköznek saját bemenete. */
inline bool hasInputStreams(AudioObjectID dev) {
    const AudioObjectPropertyAddress a{ kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    return AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) == noErr && size >= sizeof(AudioStreamID);
}

/** A beépített lejátszó kimenete előtt: megnyitható-e az eszköz. Ha nem, a hiba a teendőt mondja; a hívó nem vár. */
inline bool playerMicReady(AudioObjectID dev, std::string* error) {
    if (MicPermission::shared().next(aq::inperm::Client::Player, dev != kAudioObjectUnknown && hasInputStreams(dev), false) ==
        aq::inperm::Step::Open)
        return true;
    if (error)
        *error = "a hangkártyának mikrofonbemenete is van, ezért a macOS mikrofonengedélyt kér: a válasz után indítsd újra a lejátszást";
    return false;
}

} // namespace ee_analyzer::mac
