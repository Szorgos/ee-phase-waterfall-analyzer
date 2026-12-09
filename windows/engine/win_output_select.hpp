#pragma once
/**
 * @file win_output_select.hpp
 * @brief Windows: a felület kimenetválasztója (Eszköz panel, „Kimeneti eszköz (DAC)”).
 *
 * A választott valódi WASAPI-eszköz a beépített lejátszó és a „Minden hang” híd közös kimenete. A lista a Linux- és a
 * macOS-motorral azonos formátumú (outputSinks + currentSink): első a „Rendszer alapértelmezett” elem ("default"),
 * utána a valódi eszközök. A virtuális kábelek (VB-Cable: CABLE Input, CABLE In 16ch, …) kimaradnak, mert azok a híd
 * bemenetei. A választás azonosítója a WASAPI-végpont azonosítója (UTF-8); üres: a rendszer alapértelmezettje.
 * Ha a választott eszköz nincs csatlakoztatva, a hang az alapértelmezetten szól (ezt egyszer naplózzuk), a választás
 * megmarad, és az eszköz visszadugásakor újra az a kimenet.
 */
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "audio_options.hpp"
#include "auto_profile.hpp"
#include "live_upsample_bridge.hpp"
#include "wasapi_loopback.hpp"

namespace ee_analyzer::win {

/** A „Rendszer alapértelmezett” elem azonosítója a felületen. */
inline constexpr const char* kDefaultOutputSink = "default";

/** Választható-e kimenetnek: valódi eszköz (a virtuális kábel a híd bemenete). */
inline bool selectableOutput(const WasapiEndpointInfo& d) {
    return !d.isVirtual && !livebridge::isVirtualCableName(d.name);
}

/** A felület listájába kerülő valódi kimeneti eszközök (a sorrend a Windowsé). */
inline std::vector<const WasapiEndpointInfo*> selectableOutputs(const std::vector<WasapiEndpointInfo>& devices) {
    std::vector<const WasapiEndpointInfo*> out;
    for (const auto& d : devices)
        if (selectableOutput(d)) out.push_back(&d);
    return out;
}

/** A választás feloldása a mostani eszközlistán. */
struct OutputChoice {
    std::wstring id;        // a céleszköz; üres: a rendszer alapértelmezettje
    std::string name;
    bool missing = false;   // van választás, de az eszköz nincs csatlakoztatva (vissza az alapértelmezettre)
};

inline OutputChoice resolveOutputChoice(const std::vector<WasapiEndpointInfo>& devices, const std::string& selectedUtf8) {
    OutputChoice c;
    if (selectedUtf8.empty() || selectedUtf8 == kDefaultOutputSink) return c;
    for (const auto& d : devices) {
        if (d.idUtf8 == selectedUtf8 && selectableOutput(d)) {
            c.id = d.id;
            c.name = d.name;
            return c;
        }
    }
    c.missing = true;
    return c;
}

/**
 * A tényleges céleszköz: a választott, ha csatlakoztatva van; különben a tartalék (a híd megjegyzett valódi DAC-ja,
 * amíg a Windows kimenete a kábelen áll), vagy üres (a rendszer alapértelmezettje).
 */
inline std::wstring effectiveOutputId(const OutputChoice& c, const std::wstring& fallbackId) {
    return c.id.empty() ? fallbackId : c.id;
}

/**
 * A „Rendszer alapértelmezett” elemhez kiírt eszköznév: a Windows alapértelmezettje, ha valódi; ha a kábel az
 * (a híd átállította), a híd megjegyzett valódi DAC-ja.
 */
inline std::string defaultOutputName(const std::vector<WasapiEndpointInfo>& devices, const std::wstring& bridgeRealId) {
    for (const auto& d : devices)
        if (d.isDefault && selectableOutput(d)) return d.name;
    if (!bridgeRealId.empty())
        for (const auto& d : devices)
            if (d.id == bridgeRealId) return d.name;
    return {};
}

/**
 * A felület listája (a "outputSinks" tömb) és a kiválasztott elem neve (currentSink: "default" vagy az eszköz
 * azonosítója). A "kind" "bluetooth" Bluetooth-végpontnál, egyébként üres.
 */
inline std::string outputSinksJson(const std::vector<WasapiEndpointInfo>& devices, const std::string& selectedUtf8,
                                   const std::wstring& bridgeRealId, std::string& currentSink) {
    const OutputChoice c = resolveOutputChoice(devices, selectedUtf8);
    const bool useDefault = c.id.empty();
    const std::string defName = defaultOutputName(devices, bridgeRealId);
    // Az alapértelmezett eszköz tényleges fajtája (pl. "bluetooth") a devKind mezőhöz.
    // A kind mező marad "default" – a régi felület és a telefon ez alapján írja ki az „Alapértelmezett" feliratot.
    std::string defaultDevKind;
    for (const auto* d : selectableOutputs(devices))
        if (d->isDefault) { defaultDevKind = d->isBluetooth ? "bluetooth" : ""; break; }
    std::string j = "[{\"id\":\"default\",\"name\":\"default\",\"kind\":\"default\",\"devKind\":\"" +
                    defaultDevKind + "\",\"desc\":\"" +
                    audioopt::jsonStringBody(defName) + "\",\"label\":\"" +
                    audioopt::jsonStringBody(defName.empty() ? std::string("default") : defName) +
                    "\",\"active\":" + (useDefault ? "true" : "false") + "}";
    for (const WasapiEndpointInfo* d : selectableOutputs(devices)) {
        const bool active = !useDefault && d->id == c.id;
        const std::string kind = d->isBluetooth ? "bluetooth" : "";
        j += ",{\"id\":\"" + audioopt::jsonStringBody(d->idUtf8) + "\",\"name\":\"" + audioopt::jsonStringBody(d->idUtf8) +
             "\",\"kind\":\"" + kind + "\",\"desc\":\"" + audioopt::jsonStringBody(d->name) + "\",\"label\":\"" +
             audioopt::jsonStringBody(d->name) + "\",\"active\":" + (active ? "true" : "false") + "}";
    }
    j += "]";
    currentSink = useDefault ? std::string(kDefaultOutputSink) : selectedUtf8;
    return j;
}

/**
 * A ténylegesen szóló kimeneti eszköz az automatikus profilváltáshoz (auto_profile.hpp): a választott, ha csatlakoztatva
 * van; különben a Windows alapértelmezettje, ha valódi eszköz; különben (a híd a kábelre állította az alapértelmezettet)
 * a híd megjegyzett valódi DAC-ja. Kulcs: a végpont azonosítója, leírás: a neve (újrapárosítás után az azonosító
 * változhat, a név a tartalék kulcs). Üres kulcs: nincs ismert eszköz.
 */
inline autoprofile::OutputDevice effectiveOutputDevice(const std::vector<WasapiEndpointInfo>& devices,
                                                       const std::string& selectedUtf8, const std::wstring& bridgeRealId) {
    autoprofile::OutputDevice out;
    auto take = [&](const WasapiEndpointInfo& d) {
        out.key = d.idUtf8;
        out.desc = d.name;
        out.kind = d.isBluetooth ? "bluetooth" : "";
    };
    const OutputChoice c = resolveOutputChoice(devices, selectedUtf8);
    if (!c.id.empty()) {
        for (const auto& d : devices)
            if (d.id == c.id) { take(d); return out; }
    }
    for (const auto& d : devices)
        if (d.isDefault && selectableOutput(d)) { take(d); return out; }
    if (!bridgeRealId.empty())
        for (const auto& d : devices)
            if (d.id == bridgeRealId && selectableOutput(d)) { take(d); return out; }
    return out;
}

/** A mentett választás (output_device.txt): első sor az azonosító, második a név (a naplóhoz). */
inline void parseOutputSelectionDoc(const std::string& doc, std::string& id, std::string& name) {
    id.clear();
    name.clear();
    size_t p = 0;
    auto line = [&]() {
        const size_t e = doc.find('\n', p);
        std::string l = doc.substr(p, e == std::string::npos ? std::string::npos : e - p);
        p = e == std::string::npos ? doc.size() : e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        return l;
    };
    id = line();
    name = line();
    if (id == kDefaultOutputSink) id.clear();
    if (id.empty()) name.clear();
}

inline std::string serializeOutputSelection(const std::string& id, const std::string& name) {
    return id.empty() ? std::string() : id + "\n" + name + "\n";
}

/**
 * A választás szálbiztos tárolója (a felület hídja, a beépített lejátszó és a „Minden hang” híd figyelőszála is
 * olvassa). A resolve() naplózza, ha a választott eszköz eltűnt (egyszer), és ha újra megjelent.
 */
class OutputSelection {
public:
    void set(const std::string& idUtf8, const std::string& name) {
        std::lock_guard<std::mutex> lk(mu_);
        id_ = idUtf8 == kDefaultOutputSink ? std::string() : idUtf8;
        name_ = id_.empty() ? std::string() : name;
        state_ = State::Unknown;
    }
    std::string id() const {
        std::lock_guard<std::mutex> lk(mu_);
        return id_;
    }
    std::string name() const {
        std::lock_guard<std::mutex> lk(mu_);
        return name_;
    }

    OutputChoice resolve(const std::vector<WasapiEndpointInfo>& devices) {
        std::lock_guard<std::mutex> lk(mu_);
        OutputChoice c = resolveOutputChoice(devices, id_);
        if (id_.empty()) return c;
        const std::string shown = name_.empty() ? id_ : name_;
        if (c.missing && state_ != State::Missing) {
            std::cout << "[Kimenet] A választott kimeneti eszköz („" << shown
                      << "”) nincs csatlakoztatva: a hang a rendszer alapértelmezett kimenetén szól.\n";
        } else if (!c.missing && state_ == State::Missing) {
            std::cout << "[Kimenet] A választott kimeneti eszköz újra elérhető: " << c.name << ".\n";
        }
        state_ = c.missing ? State::Missing : State::Present;
        if (!c.missing && !c.name.empty()) name_ = c.name;
        return c;
    }

private:
    enum class State { Unknown, Present, Missing };
    mutable std::mutex mu_;
    std::string id_, name_;
    State state_ = State::Unknown;
};

} // namespace ee_analyzer::win
