#pragma once
/**
 * @file player_output_coreaudio.hpp
 * @brief A beépített lejátszó hangkimenete macOS-en: Core Audio Output AudioUnit (kAudioUnitSubType_DefaultOutput
 *        vagy kAudioUnitSubType_HALOutput), 32-bites lebegőpontos sztereó PCM folyam.
 *
 * A hang az alapértelmezett kimeneti eszközre vagy a megadott AudioObjectID eszközre megy. A DSP-lánc két helyen futhat:
 *  - BlackHole módban az alapértelmezett eszköz maga a BlackHole: a motor onnan olvas és dolgoz fel, itt nincs lánc;
 *  - rendszerhang-tapnél a saját folyamat ki van zárva a tapből, a motor ezt a hangot nem látja, és forrás nélkül sem
 *    dolgozza fel senki. Ilyenkor a lejátszó saját lánca (setDsp) fut itt, a render-visszahívásban, mint a kizárólagos módban (shared_player_dsp.hpp).
 */
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "coreaudio_render_meter.hpp"
#include "file_player.hpp"
#include "shared_player_dsp.hpp"
#include "tcc_access.hpp"
#include "watchdog.hpp"

namespace ee_analyzer::player {

class CoreAudioPlayerOutput : public PlayerOutput {
public:
    explicit CoreAudioPlayerOutput(AudioObjectID targetDev = kAudioObjectUnknown)
        : targetDev_(targetDev) {}

    ~CoreAudioPlayerOutput() override {
        close();
    }

    /**
     * A lejátszó saját lánca és a motorral közös kapcsolója (Engine::playerChain). Nem birtokolt, a
     * kimenet élettartama alatt élnek; a kimenet első megnyitása előtt hívandó.
     */
    void setDsp(ExclusiveDsp* dsp, PlayerChainGate* gate) { shared_.attach(dsp, gate); }
    /** Fut-e most itt a lejátszó lánca (nyitott kimenet, és a motor kéri). Bármely szálról. */
    bool dspRunning() const noexcept { return shared_.running(); }

    bool open(uint32_t sampleRate, RenderFn render, std::string* error) override {
        close();
        // Bemenettel is rendelkező eszköznél a megnyitás a macOS mikrofonkérdésére várna, a lejátszó zárja alatt
        // (input_permission.hpp)
        if (!mac::playerMicReady(currentDevice(), error)) return false;
        {
            std::lock_guard<std::mutex> lk(renderMutex_);
            render_ = std::move(render);
        }
        rate_ = sampleRate;
        active_ = false;
        consumed_ = 0;

        AudioComponentDescription desc{};
        desc.componentType = kAudioUnitType_Output;
        desc.componentSubType = (targetDev_ != kAudioObjectUnknown) ? kAudioUnitSubType_HALOutput : kAudioUnitSubType_DefaultOutput;
        desc.componentManufacturer = kAudioUnitManufacturer_Apple;
        desc.componentFlags = 0;
        desc.componentFlagsMask = 0;

        AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
        if (!comp) {
            if (error) *error = "A Core Audio kimeneti komponens nem található.";
            return false;
        }

        OSStatus st = AudioComponentInstanceNew(comp, &unit_);
        if (st != noErr || !unit_) {
            if (error) *error = "Az AudioUnit kimeneti példány nem hozható létre (hiba: " + std::to_string(st) + ").";
            return false;
        }

        // Célzott eszköz beállítása HALOutput esetén
        if (targetDev_ != kAudioObjectUnknown) {
            st = AudioUnitSetProperty(unit_, kAudioOutputUnitProperty_CurrentDevice,
                                      kAudioUnitScope_Global, 0, &targetDev_, sizeof(targetDev_));
            if (st != noErr) {
                AudioComponentInstanceDispose(unit_);
                unit_ = nullptr;
                if (error) *error = "A célzott kimeneti eszköz nem állítható be az AudioUnit számára (hiba: " + std::to_string(st) + ").";
                return false;
            }
        }

        // Bemeneti formátum az Output AudioUnit 0-s bemeneti buszára (kAudioUnitScope_Input)
        // 32 bites natív float, 2 csatorna sztereó
        AudioStreamBasicDescription fmt{};
        fmt.mSampleRate = static_cast<Float64>(sampleRate);
        fmt.mFormatID = kAudioFormatLinearPCM;
        fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        fmt.mBytesPerPacket = 2 * sizeof(float);
        fmt.mFramesPerPacket = 1;
        fmt.mBytesPerFrame = 2 * sizeof(float);
        fmt.mChannelsPerFrame = 2;
        fmt.mBitsPerChannel = 32;

        st = AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat,
                                  kAudioUnitScope_Input, 0, &fmt, sizeof(fmt));
        if (st != noErr) {
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
            if (error) *error = "A kimeneti formátum nem állítható be az AudioUnit számára (hiba: " + std::to_string(st) + ").";
            return false;
        }

        // Render visszahívás regisztrálása
        AURenderCallbackStruct cbStruct{};
        cbStruct.inputProc = &onRender;
        cbStruct.inputProcRefCon = this;
        st = AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback,
                                  kAudioUnitScope_Input, 0, &cbStruct, sizeof(cbStruct));
        if (st != noErr) {
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
            if (error) *error = "A render visszahívás nem állítható be az AudioUnit számára (hiba: " + std::to_string(st) + ").";
            return false;
        }

        st = AudioUnitInitialize(unit_);
        if (st != noErr) {
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
            if (error) *error = "Az AudioUnit inicializálása sikertelen (hiba: " + std::to_string(st) + ").";
            return false;
        }

        // A legnagyobb blokk: a lánc és az átmeneti puffer előre lefoglalva (a hangszálon nincs foglalás)
        UInt32 maxSlice = 0, sliceSize = sizeof(maxSlice);
        AudioUnitGetProperty(unit_, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maxSlice, &sliceSize);
        const uint32_t maxFrames = std::max<uint32_t>(4096u, maxSlice);
        interleaved_.assign(static_cast<size_t>(maxFrames) * 2, 0.0f);
        meter_.setRate(sampleRate);
        shared_.open(sampleRate, maxFrames);

        st = AudioOutputUnitStart(unit_);
        if (st != noErr) {
            shared_.close();
            AudioUnitUninitialize(unit_);
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
            if (error) *error = "Az AudioUnit indítása sikertelen (hiba: " + std::to_string(st) + ").";
            return false;
        }
        hb_.beat("coreaudio: render");   // a címke itt; a valós idejű visszahívás csak időbélyeget ír
        hbRunning_ = true;
        return true;
    }

    /**
     * Megosztott módban a Core Audio a hangeszköz névleges mintavételén szól, minden mást ő alakít át: a lejátszó
     * ide alakít (fel- vagy lefelé) a választott motorral.
     */
    std::vector<uint32_t> supportedRates() const override {
        const AudioObjectID dev = currentDevice();
        if (dev != kAudioObjectUnknown) {
            AudioObjectPropertyAddress a{ kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain };
            Float64 r = 0.0;
            UInt32 sz = sizeof(r);
            if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &sz, &r) == noErr && r >= 8000.0)
                return { static_cast<uint32_t>(r + 0.5) };
        }
        return PlayerOutput::supportedRates();
    }

    void close() override {
        hbRunning_ = false;
        if (unit_) {
            AudioOutputUnitStop(unit_);
            AudioUnitUninitialize(unit_);
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
        }
        shared_.close();   // a hangszál már áll
        std::lock_guard<std::mutex> lk(renderMutex_);
        render_ = nullptr;
    }

    void setActive(bool active) override {
        active_.store(active);
    }

    void lock() override { renderMutex_.lock(); }
    void unlock() override { renderMutex_.unlock(); }

    void flush() override {
        consumed_ = 0;
        if (unit_) {
            AudioUnitReset(unit_, kAudioUnitScope_Global, 0);
        }
        shared_.flush();   // a lánc késleltető vonala is (a lejátszó a render zárja alatt hív ide)
    }

    uint64_t consumedFrames() const override { return consumed_.load(); }
    uint64_t dspLatencyFrames() const override { return shared_.latencyFrames(); }
    bool startDspPauseFade(uint32_t sampleRate) override { return active_.load() && shared_.startPauseFade(sampleRate); }
    bool dspPauseFadeDone() const override { return !active_.load() || shared_.pauseFadeDone(); }
    void clearDspPauseFade() override { shared_.clearPauseFade(); }
    /** Túlterhelés-figyelő (1m): csak azok a hívások számítanak, amelyekben a lejátszó lánca itt futott. */
    uint64_t lateAudioPeriods() const noexcept override { return meter_.latePeriods(); }
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept override { return meter_.cpu(); }

private:
    /** A célzott eszköz, vagy a rendszer alapértelmezett kimenete. */
    AudioObjectID currentDevice() const {
        AudioObjectID dev = targetDev_;
        if (dev == kAudioObjectUnknown) {
            AudioObjectPropertyAddress a{ kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain };
            UInt32 sz = sizeof(dev);
            if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &sz, &dev) != noErr) dev = kAudioObjectUnknown;
        }
        return dev;
    }

    static OSStatus onRender(void* inRefCon, AudioUnitRenderActionFlags* /*ioActionFlags*/,
                             const AudioTimeStamp* /*inTimeStamp*/, UInt32 /*inBusNumber*/,
                             UInt32 inNumberFrames, AudioBufferList* ioData) {
        auto* self = static_cast<CoreAudioPlayerOutput*>(inRefCon);
        self->hb_.beat();   // őrszem: csak atomikus időbélyeg
        if (!ioData || ioData->mNumberBuffers == 0) return noErr;

        float* outData = static_cast<float*>(ioData->mBuffers[0].mData);
        const UInt32 channels = ioData->mBuffers[0].mNumberChannels;
        const RenderMeter::Start t0 = RenderMeter::now();
        bool chainRan = false;

        if (channels == 2 && outData) {
            // Normál eset: 1 sztereó interleaved puffer
            std::unique_lock<std::mutex> lk(self->renderMutex_, std::try_to_lock);
            if (lk.owns_lock() && self->active_.load() && self->render_) {
                chainRan = self->shared_.render(outData, inNumberFrames, self->render_);
                self->consumed_ += inNumberFrames;
            } else if (lk.owns_lock()) {
                self->consumed_ += self->shared_.renderIdle(outData, inNumberFrames);
            } else {
                std::memset(outData, 0, inNumberFrames * 2 * sizeof(float));
            }
        } else if (ioData->mNumberBuffers >= 2 && outData) {
            // Non-interleaved eset: külön L és R puffer
            float* outR = static_cast<float*>(ioData->mBuffers[1].mData);
            std::unique_lock<std::mutex> lk(self->renderMutex_, std::try_to_lock);
            if (lk.owns_lock() && outR && !self->interleaved_.empty()) {
                const bool play = self->active_.load() && self->render_;
                float* buf = self->interleaved_.data();
                const UInt32 room = static_cast<UInt32>(self->interleaved_.size() / 2);
                for (UInt32 done = 0; done < inNumberFrames;) {
                    const UInt32 m = std::min(room, inNumberFrames - done);
                    if (play) {
                        chainRan = self->shared_.render(buf, m, self->render_);
                        self->consumed_ += m;
                    } else {
                        self->consumed_ += self->shared_.renderIdle(buf, m);
                    }
                    for (UInt32 i = 0; i < m; ++i) {
                        outData[done + i] = buf[2 * i];
                        outR[done + i] = buf[2 * i + 1];
                    }
                    done += m;
                }
            } else {
                std::memset(outData, 0, inNumberFrames * sizeof(float));
                if (outR) std::memset(outR, 0, inNumberFrames * sizeof(float));
            }
        } else {
            // Egyéb formátum esetén tiszta csend
            for (UInt32 b = 0; b < ioData->mNumberBuffers; ++b) {
                if (ioData->mBuffers[b].mData) {
                    std::memset(ioData->mBuffers[b].mData, 0, ioData->mBuffers[b].mDataByteSize);
                }
            }
        }
        if (chainRan) self->meter_.note(t0, inNumberFrames);
        return noErr;
    }

    AudioObjectID targetDev_ = kAudioObjectUnknown;
    AudioComponentInstance unit_ = nullptr;
    uint32_t rate_ = 44100;
    std::atomic<bool> active_{false};
    std::atomic<uint64_t> consumed_{0};
    std::mutex renderMutex_;
    RenderFn render_;
    std::vector<float> interleaved_;   // a megnyitáskor foglalva
    SharedPlayerDsp shared_;           // a lejátszó saját lánca, ha a motor kéri
    RenderMeter meter_;
    // Őrszem (beépített hibajelentés): a Core Audio a render-visszahívást a kimenet futása alatt folyamatosan hívja
    // (szünetben csendet ad), így csak a megnyitott, elindított kimenettől várunk jelzést
    std::atomic<bool> hbRunning_{false};
    aq::wd::Heartbeat hb_{ "player-coreaudio", &hbRunning_ };
};

} // namespace ee_analyzer::player
