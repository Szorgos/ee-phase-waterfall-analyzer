// aqulify-dec: parancssori dekóder-mérőeszköz a Hydrogen Audio Test Suite méréseihez.
// A csomagokba nem kerül be; kizárólag a beépített lejátszó saját openDecoder() kódútját hívja,
// ReplayGain, dither, DSP és csatorna-átkeverés nélkül.
//
// A kimenet az, amit a lejátszó átlátszó lánccal az eszköznek ad: 32 bites lebegőpontos WAV, széles forrásnál (AudioDecoder::wide)
// pedig a közvetlen kimenet pontos útja, ugyanazzal az egyeztetéssel (pcm_convert.hpp): 32 bites egész forrásnál 32 bites egész
// (ALSA, WASAPI, ASIO), a 32 bitnél többnél 64 bites lebegőpontos (ASIO Float64). Kettőnél több csatornánál a lejátszó float-ban
// kever sztereóra, pontos út nincs: ott a széles forrás kimenete is float.
//
// Használat:
//   aqulify-dec [beállítások] --dir <bemeneti mappa> <kimeneti mappa>
//   aqulify-dec [beállítások] [--single] <bemeneti fájl> <kimenet.wav>
//
// Beállítások:
//   --timeout N            fájlonkénti időkorlát másodpercben --dir módban (alap: 60)
//   --max-frames N         maximális kiírható mintakeret fájlonként (alap: 100000000)
//   --dsd-rate N           DSD forrás célmintavétele Hz-ben (alap: 96000; 0 = nincs átalakítás)
//   --dsd-engine fft64|fftdd  DSD átmintavételező motor (alap: fft64)
//   --dsd-edge none|odd|lpc   DSD szélkezelés átmintavételezéshez (alap: lpc)
//   --wide auto|int32|float32  széles forrás kimenete (alap: auto; int32: a 64 bites forrás is 32 bites egészen; float32: kerekítve)
//   --keep-ext             kimeneti név <fájlnév>.wav a <fájlnév_kit_nélkül>.wav helyett
//   --all-files            nem csak isAudioFile() kiterjesztésekre próbálja meg az openDecoder()-t
//   --report <fájl.tsv>    fájlonkénti mérési táblázat (TSV) kiírása --dir módban
//   --meta-out <fájl>      belső opció: a gyermekfolyamat egyetlen TSV sort ír ide

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "audio_decoder.hpp"
#include "audio_options.hpp"
#include "audio_types.hpp"
#include "pcm_convert.hpp"
#include "self_path.hpp"
#include "src_convert.hpp"

namespace fs = std::filesystem;
using namespace ee_analyzer;

namespace {

constexpr size_t kReadChunkFrames = 4096;
constexpr uint64_t kMaxWavDataBytes = 0xFFFFFF00ull;

enum class WideOut { Auto, Int32, Float32 };

struct Options {
    bool dirMode = false;
    bool singleMode = false;
    bool keepExt = false;
    bool allFiles = false;
    int timeoutSec = 60;
    uint64_t memLimitMb = 1024;
    uint64_t maxFrames = 100000000ull;
    uint32_t dsdTargetRate = 96000;
    srcconv::FileEngine dsdEngine = srcconv::FileEngine::Fft64;
    srcconv::EdgeMode dsdEdge = srcconv::EdgeMode::Lpc;
    WideOut wide = WideOut::Auto;
    std::string reportPath;
    std::string metaOutPath;
};

struct FileResult {
    std::string relPath;
    std::string status = "UNKNOWN";
    int exitCode = 0;
    int signalNum = 0;
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint32_t srcBits = 0;
    uint32_t dsdRate = 0;
    uint64_t declaredFrames = 0;
    uint64_t decodedFrames = 0;
    uint32_t outRate = 0;
    uint64_t nonFinite = 0;
    double peakAbs = 0.0;
    int64_t elapsedMs = 0;
    std::string error;
};

std::string sanitizeField(std::string s) {
    for (char& c : s) {
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    }
    return s;
}

std::string formatTsvRow(const FileResult& r) {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "%s\t%s\t%d\t%d\t%u\t%u\t%u\t%u\t%llu\t%llu\t%u\t%llu\t%.6g\t%lld\t%s",
                  sanitizeField(r.relPath).c_str(),
                  sanitizeField(r.status).c_str(),
                  r.exitCode,
                  r.signalNum,
                  r.sampleRate,
                  r.channels,
                  r.srcBits,
                  r.dsdRate,
                  static_cast<unsigned long long>(r.declaredFrames),
                  static_cast<unsigned long long>(r.decodedFrames),
                  r.outRate,
                  static_cast<unsigned long long>(r.nonFinite),
                  r.peakAbs,
                  static_cast<long long>(r.elapsedMs),
                  sanitizeField(r.error).c_str());
    return std::string(buf);
}

const char* kTsvHeader =
    "file\tstatus\texit_code\tsignal\tsrc_rate\tchannels\tsrc_bits\tdsd_rate\t"
    "declared_frames\tdecoded_frames\tout_rate\tnonfinite_samples\tpeak_abs\telapsed_ms\terror";

bool writeMetaFile(const std::string& path, const FileResult& r) {
    if (path.empty()) return true;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << formatTsvRow(r) << "\n";
    return static_cast<bool>(f);
}

bool parseMetaLine(const std::string& line, FileResult& out) {
    std::vector<std::string> cols;
    size_t start = 0;
    while (true) {
        const size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    if (cols.size() < 15) return false;
    out.status = cols[1];
    out.exitCode = std::atoi(cols[2].c_str());
    out.signalNum = std::atoi(cols[3].c_str());
    out.sampleRate = static_cast<uint32_t>(std::strtoul(cols[4].c_str(), nullptr, 10));
    out.channels = static_cast<uint32_t>(std::strtoul(cols[5].c_str(), nullptr, 10));
    out.srcBits = static_cast<uint32_t>(std::strtoul(cols[6].c_str(), nullptr, 10));
    out.dsdRate = static_cast<uint32_t>(std::strtoul(cols[7].c_str(), nullptr, 10));
    out.declaredFrames = std::strtoull(cols[8].c_str(), nullptr, 10);
    out.decodedFrames = std::strtoull(cols[9].c_str(), nullptr, 10);
    out.outRate = static_cast<uint32_t>(std::strtoul(cols[10].c_str(), nullptr, 10));
    out.nonFinite = std::strtoull(cols[11].c_str(), nullptr, 10);
    out.peakAbs = std::strtod(cols[12].c_str(), nullptr);
    out.elapsedMs = std::strtoll(cols[13].c_str(), nullptr, 10);
    out.error = cols[14];
    return true;
}

void writeU16Le(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void writeU32Le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

// 58 bájtos WAV fejléc (RIFF + fmt(18) + fact(4) + data); tag: 1 egész, 3 IEEE lebegőpontos
void buildWavHeader(uint8_t hdr[58], uint16_t tag, uint32_t bits, uint32_t channels, uint32_t rate, uint32_t frames, uint32_t dataBytes) {
    std::memcpy(hdr + 0, "RIFF", 4);
    writeU32Le(hdr + 4, 4u + (8u + 18u) + (8u + 4u) + (8u + dataBytes));
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    writeU32Le(hdr + 16, 18u);
    writeU16Le(hdr + 20, tag);
    writeU16Le(hdr + 22, static_cast<uint16_t>(channels));
    writeU32Le(hdr + 24, rate);
    writeU32Le(hdr + 28, rate * channels * (bits / 8u));
    writeU16Le(hdr + 32, static_cast<uint16_t>(channels * (bits / 8u)));
    writeU16Le(hdr + 34, static_cast<uint16_t>(bits));
    writeU16Le(hdr + 36, 0u);                                  // cbSize = 0
    std::memcpy(hdr + 38, "fact", 4);
    writeU32Le(hdr + 42, 4u);
    writeU32Le(hdr + 46, frames);
    std::memcpy(hdr + 50, "data", 4);
    writeU32Le(hdr + 54, dataBytes);
}

bool isMetadataHelperExt(const fs::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".wvc" || e == ".txt" || e == ".md" || e == ".json" || e == ".csv" ||
           e == ".tsv" || e == ".m" || e == ".py" || e == ".sh" || e == ".log" || e == ".zip";
}

int usage() {
    std::fprintf(stderr,
                 "Használat:\n"
                 "  aqulify-dec [beállítások] --dir <bemeneti mappa> <kimeneti mappa>\n"
                 "  aqulify-dec [beállítások] [--single] <bemeneti fájl> <kimenet.wav>\n"
                 "Beállítások:\n"
                 "  --timeout N               fájlonkénti időkorlát mp-ben (alap: 60)\n"
                 "  --mem-limit-mb N          gyermekfolyamat memóriakorlátja MB-ban Linuxon (alap: 1024; 0 = nincs)\n"
                 "  --max-frames N            max mintakeret fájlonként (alap: 100000000)\n"
                 "  --dsd-rate N              DSD célmintavétel Hz (alap: 96000; 0 = változatlan)\n"
                 "  --dsd-engine fft64|fftdd  DSD átalakító motor (alap: fft64)\n"
                 "  --dsd-edge none|odd|lpc   DSD szélkezelés (alap: lpc)\n"
                 "  --wide auto|int32|float32 32 és 64 bites forrás kimenete (alap: auto)\n"
                 "  --keep-ext                kimeneti név <fájlnév>.wav\n"
                 "  --all-files               minden nem segédfájlon próbálja az openDecoder()-t\n"
                 "  --report <fájl.tsv>       TSV eredménytábla írása\n");
    return 64;
}

int decodeSingle(const std::string& inPath, const std::string& outPath, const Options& opt) {
    const auto t0 = std::chrono::steady_clock::now();
    FileResult res;
    res.relPath = fs::path(inPath).filename().string();

    auto finish = [&](int code) {
        const auto t1 = std::chrono::steady_clock::now();
        res.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        res.exitCode = code;
        writeMetaFile(opt.metaOutPath, res);
        return code;
    };

    std::string openErr;
    std::unique_ptr<player::AudioDecoder> dec = player::openDecoder(inPath, &openErr, false);
    if (!dec) {
        res.status = "OPEN_FAIL";
        res.error = openErr.empty() ? "openDecoder nullptr-t adott" : openErr;
        return finish(2);
    }

    const uint32_t sr = dec->sampleRate();
    const uint32_t ch = dec->channels();
    res.sampleRate = sr;
    res.channels = ch;
    res.srcBits = dec->bitsPerSample();
    res.dsdRate = dec->dsdSampleRate();
    res.declaredFrames = dec->totalFrames();
    res.outRate = sr;

    if (sr == 0 || ch == 0 || ch > 64) {
        res.status = "INVALID_FMT";
        res.error = "érvénytelen mintavétel vagy csatornaszám";
        return finish(2);
    }

    const fs::path finalPath(outPath);
    const fs::path tmpPath(outPath + ".tmp");
    std::error_code ec;
    if (finalPath.has_parent_path()) fs::create_directories(finalPath.parent_path(), ec);
    fs::remove(tmpPath, ec);

    // DSD → PCM + átmintavételezés a kért célrátára (alap: 96 kHz, késleltetés nélkül, 32 bit float)
    if (res.dsdRate > 0 && opt.dsdTargetRate > 0 && sr != opt.dsdTargetRate) {
        srcconv::WavDoubleData pcm64;
        pcm64.channels = ch;
        pcm64.sampleRate = sr;
        pcm64.srcBits = 32;
        pcm64.srcFmtTag = 3;

        std::vector<float> buf(kReadChunkFrames * ch);
        uint64_t totalIn = 0;
        for (;;) {
            const size_t got = player::readFinite(*dec, buf.data(), kReadChunkFrames);
            if (got == 0) break;
            if (totalIn + got > opt.maxFrames) {
                res.status = "FRAME_LIMIT";
                res.decodedFrames = totalIn;
                res.error = "túllépte a max-frames korlátot DSD olvasás közben";
                return finish(4);
            }
            const size_t base = pcm64.samples.size();
            pcm64.samples.resize(base + got * ch);
            for (size_t i = 0; i < got * ch; ++i) {
                pcm64.samples[base + i] = static_cast<double>(buf[i]);
            }
            totalIn += got;
        }

        audioopt::AudioOptions aopts;
        audioopt::applyUpsamplePreset(aopts, audioopt::kUpsamplePresetReference);
        aopts.upsampleHeadroomDb = 0.0f;
        audioopt::sanitize(aopts);

        srcconv::FileOptions fopts;
        fopts.engine = opt.dsdEngine;
        fopts.edge = opt.dsdEdge;

        std::vector<double> out64;
        srcconv::Result sres;
        std::string serr;
        const bool ok = (opt.dsdEngine == srcconv::FileEngine::FftDD)
                            ? srcconv::detail::convertFile64FftDD(pcm64, opt.dsdTargetRate, aopts, fopts, out64, sres, &serr)
                            : srcconv::detail::convertFile64Fft(pcm64, opt.dsdTargetRate, aopts, fopts, out64, sres, &serr);
        if (!ok) {
            res.status = "DSD_SRC_FAIL";
            res.error = serr.empty() ? "DSD átmintavételezési hiba" : serr;
            return finish(3);
        }

        const uint64_t dataBytes64 = static_cast<uint64_t>(out64.size()) * 4ull;
        if (dataBytes64 > kMaxWavDataBytes) {
            res.status = "FRAME_LIMIT";
            res.error = "túl nagy kimeneti WAV (>4 GB)";
            return finish(4);
        }

        std::vector<float> out32(out64.size());
        for (size_t i = 0; i < out64.size(); ++i) {
            const float v = static_cast<float>(out64[i]);
            out32[i] = v;
            if (!std::isfinite(v)) {
                ++res.nonFinite;
            } else {
                const double a = std::abs(static_cast<double>(v));
                if (a > res.peakAbs) res.peakAbs = a;
            }
        }

        std::string werr;
        if (!srcconv::writeFloatWav(tmpPath.string(), out32, ch, opt.dsdTargetRate, &werr)) {
            fs::remove(tmpPath, ec);
            res.status = "WRITE_FAIL";
            res.error = werr;
            return finish(3);
        }
        fs::rename(tmpPath, finalPath, ec);
        if (ec) {
            fs::remove(tmpPath, ec);
            res.status = "WRITE_FAIL";
            res.error = "nem nevezhető át: " + ec.message();
            return finish(3);
        }
        res.outRate = opt.dsdTargetRate;
        res.decodedFrames = out32.size() / ch;
        res.status = "OK";
        return finish(0);
    }

    // Széles forrás a lejátszó pontos útján; különben 32 bites lebegőpontos (lásd a fájl elejét)
    const bool wide = dec->wide() && ch <= 2 && opt.wide != WideOut::Float32;
    const bool asInt = wide && (opt.wide == WideOut::Int32 || dec->bitsPerSample() <= 32);
    const uint32_t outBits = wide && !asInt ? 64u : 32u;
    const uint16_t outTag = asInt ? 1u : 3u;
    // A lejátszó lánca 384 kHz-ig ±1,0-nál vág; széles forrásnál itt is
    const float limit = sr <= audioopt::kMaxDspRate ? 1.0f : HUGE_VALF;

    // Streamelt WAV írása (nincs memória-túlfutás nagy/sérült fájloknál)
    FILE* f = std::fopen(tmpPath.string().c_str(), "wb");
    if (!f) {
        res.status = "WRITE_FAIL";
        res.error = "nem nyitható írásra: " + tmpPath.string();
        return finish(3);
    }

    uint8_t hdr[58] = {};
    buildWavHeader(hdr, outTag, outBits, ch, sr, 0, 0);
    if (std::fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        std::fclose(f);
        fs::remove(tmpPath, ec);
        res.status = "WRITE_FAIL";
        res.error = "WAV fejléc írási hiba";
        return finish(3);
    }

    std::vector<float> buf(kReadChunkFrames * ch);
    std::vector<double> exact(wide ? kReadChunkFrames * ch : 0);
    std::vector<uint8_t> packed(wide ? kReadChunkFrames * ch * (outBits / 8) : 0);
    uint64_t totalDecoded = 0;
    uint64_t dataBytes = 0;

    for (;;) {
        const size_t got = wide ? player::readFiniteWide(*dec, exact.data(), buf.data(), kReadChunkFrames) : player::readFinite(*dec, buf.data(), kReadChunkFrames);
        if (got == 0) break;
        const uint64_t chunkSamples = static_cast<uint64_t>(got) * ch;
        const uint64_t chunkBytes = chunkSamples * (outBits / 8u);
        if (wide) {
            for (size_t i = 0; i < static_cast<size_t>(chunkSamples); ++i) buf[i] = std::clamp(buf[i], -limit, limit);
            if (asInt) {
                pcm::exactToInt32(buf.data(), exact.data(), packed.data(), static_cast<size_t>(chunkSamples));
            } else {
                for (size_t i = 0; i < static_cast<size_t>(chunkSamples); ++i) {
                    const double v = pcm::pickExact(buf[i], exact[i]);
                    std::memcpy(packed.data() + i * 8, &v, 8);
                }
            }
        }
        if (totalDecoded + got > opt.maxFrames || dataBytes + chunkBytes > kMaxWavDataBytes) {
            std::fclose(f);
            fs::remove(tmpPath, ec);
            res.status = "FRAME_LIMIT";
            res.decodedFrames = totalDecoded;
            res.error = "túllépte a max-frames vagy 4 GB WAV korlátot";
            return finish(4);
        }

        for (size_t i = 0; i < static_cast<size_t>(chunkSamples); ++i) {
            const float v = buf[i];
            if (!std::isfinite(v)) {
                ++res.nonFinite;
            } else {
                const double a = std::abs(static_cast<double>(v));
                if (a > res.peakAbs) res.peakAbs = a;
            }
        }

        const void* bytes = wide ? static_cast<const void*>(packed.data()) : static_cast<const void*>(buf.data());
        if (std::fwrite(bytes, outBits / 8u, static_cast<size_t>(chunkSamples), f) != static_cast<size_t>(chunkSamples)) {
            std::fclose(f);
            fs::remove(tmpPath, ec);
            res.status = "WRITE_FAIL";
            res.error = "WAV mintaadat írási hiba";
            return finish(3);
        }

        totalDecoded += got;
        dataBytes += chunkBytes;
    }

    buildWavHeader(hdr, outTag, outBits, ch, sr, static_cast<uint32_t>(totalDecoded), static_cast<uint32_t>(dataBytes));
    const bool seekOk = std::fseek(f, 0, SEEK_SET) == 0;
    const bool hdrOk = seekOk && (std::fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
    const bool closeOk = std::fclose(f) == 0;
    if (!hdrOk || !closeOk) {
        fs::remove(tmpPath, ec);
        res.status = "WRITE_FAIL";
        res.error = "WAV fejléc véglegesítési hiba";
        return finish(3);
    }

    fs::rename(tmpPath, finalPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
        res.status = "WRITE_FAIL";
        res.error = "nem nevezhető át: " + ec.message();
        return finish(3);
    }

    res.decodedFrames = totalDecoded;
    res.status = "OK";
    return finish(0);
}

FileResult runIsolatedChild(const std::string& exePath,
                            const fs::path& inFile,
                            const fs::path& outFile,
                            const std::string& relStr,
                            const Options& opt) {
    FileResult res;
    res.relPath = relStr;
    const auto t0 = std::chrono::steady_clock::now();

    std::error_code ec;
    const fs::path tmpWav(outFile.string() + ".tmp");
    const fs::path metaFile(outFile.string() + ".meta.tmp");
    fs::remove(outFile, ec);
    fs::remove(tmpWav, ec);
    fs::remove(metaFile, ec);
    if (outFile.has_parent_path()) fs::create_directories(outFile.parent_path(), ec);

    std::vector<std::string> args = {
        exePath,
        "--single",
        "--max-frames", std::to_string(opt.maxFrames),
        "--dsd-rate", std::to_string(opt.dsdTargetRate),
        "--dsd-engine", (opt.dsdEngine == srcconv::FileEngine::FftDD ? "fftdd" : "fft64"),
        "--dsd-edge", (opt.dsdEdge == srcconv::EdgeMode::None ? "none" : (opt.dsdEdge == srcconv::EdgeMode::Odd ? "odd" : "lpc")),
        "--wide", (opt.wide == WideOut::Int32 ? "int32" : (opt.wide == WideOut::Float32 ? "float32" : "auto")),
        "--meta-out", metaFile.string(),
        inFile.string(),
        outFile.string()
    };

#ifndef _WIN32
    const pid_t pid = fork();
    if (pid < 0) {
        res.status = "FORK_FAIL";
        res.error = "fork() sikertelen";
        return res;
    }
    if (pid == 0) {
        if (opt.memLimitMb > 0) {
            struct rlimit rl{};
            const rlim_t lim = static_cast<rlim_t>(opt.memLimitMb) * 1024ull * 1024ull;
            rl.rlim_cur = lim;
            rl.rlim_max = lim;
            setrlimit(RLIMIT_AS, &rl);
        }
        std::vector<char*> cargs;
        cargs.reserve(args.size() + 1);
        for (auto& s : args) cargs.push_back(s.data());
        cargs.push_back(nullptr);
        execv(exePath.c_str(), cargs.data());
        execvp(exePath.c_str(), cargs.data());
        _exit(127);
    }

    int status = 0;
    bool timedOut = false;
    const auto deadline = t0 + std::chrono::seconds(std::max(1, opt.timeoutSec));
    for (;;) {
        const pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w < 0) break;
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true;
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            break;
        }
        usleep(10000);  // 10 ms
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    if (timedOut) {
        fs::remove(tmpWav, ec);
        fs::remove(outFile, ec);
        fs::remove(metaFile, ec);
        res.status = "TIMEOUT";
        res.error = "időtúllépés (" + std::to_string(opt.timeoutSec) + " s)";
        return res;
    }

    if (WIFSIGNALED(status)) {
        const int sig = WTERMSIG(status);
        fs::remove(tmpWav, ec);
        fs::remove(outFile, ec);
        fs::remove(metaFile, ec);
        res.status = "CRASH_SIG" + std::to_string(sig);
        res.signalNum = sig;
        res.error = "összeomlás jelzéssel: " + std::to_string(sig);
        return res;
    }

    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 126;
    res.exitCode = code;
#else
    auto quoteWin = [](const std::string& s) {
        std::string q = "\"";
        for (char c : s) {
            if (c == '"') q += "\\\"";
            else q += c;
        }
        q += "\"";
        return q;
    };
    std::string cmdLine;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) cmdLine += ' ';
        cmdLine += quoteWin(args[i]);
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmdLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        res.status = "SPAWN_FAIL";
        res.error = "CreateProcessA sikertelen";
        return res;
    }
    const DWORD waitRc = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(std::max(1, opt.timeoutSec)) * 1000u);
    const auto t1 = std::chrono::steady_clock::now();
    res.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    if (waitRc == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 137);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        fs::remove(tmpWav, ec);
        fs::remove(outFile, ec);
        fs::remove(metaFile, ec);
        res.status = "TIMEOUT";
        res.error = "időtúllépés (" + std::to_string(opt.timeoutSec) + " s)";
        return res;
    }
    DWORD exitDword = 1;
    GetExitCodeProcess(pi.hProcess, &exitDword);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (exitDword >= 0xC0000000u) {
        fs::remove(tmpWav, ec);
        fs::remove(outFile, ec);
        fs::remove(metaFile, ec);
        res.status = "CRASH_WIN";
        res.exitCode = static_cast<int>(exitDword);
        res.error = "Windows kivétel";
        return res;
    }
    res.exitCode = static_cast<int>(exitDword);
#endif

    // Metaadat beolvasása, ha a gyermek megírta
    std::ifstream mf(metaFile);
    std::string line;
    if (mf && std::getline(mf, line)) {
        FileResult parsed;
        if (parseMetaLine(line, parsed)) {
            parsed.relPath = relStr;
            if (parsed.elapsedMs == 0) parsed.elapsedMs = res.elapsedMs;
            res = std::move(parsed);
        }
    } else if (res.exitCode != 0) {
        res.status = "EXIT_" + std::to_string(res.exitCode);
        res.error = "váratlan kilépési kód: " + std::to_string(res.exitCode);
    }

    fs::remove(tmpWav, ec);
    fs::remove(metaFile, ec);
    if (res.status != "OK") fs::remove(outFile, ec);
    return res;
}

int runDirMode(const std::string& exePath, const std::string& inDirStr, const std::string& outDirStr, const Options& opt) {
    const fs::path inDir(inDirStr);
    const fs::path outDir(outDirStr);
    std::error_code ec;
    if (!fs::is_directory(inDir, ec)) {
        std::fprintf(stderr, "HIBA: nem létező bemeneti mappa: %s\n", inDirStr.c_str());
        return 1;
    }
    fs::create_directories(outDir, ec);

    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(inDir, ec)) {
        if (entry.is_regular_file(ec)) files.push_back(entry.path());
    }
    if (ec) {
        std::fprintf(stderr, "HIBA: mappa olvasási hiba: %s\n", ec.message().c_str());
        return 1;
    }
    std::sort(files.begin(), files.end());

    std::ofstream report;
    if (!opt.reportPath.empty()) {
        const fs::path rp(opt.reportPath);
        if (rp.has_parent_path()) fs::create_directories(rp.parent_path(), ec);
        report.open(opt.reportPath, std::ios::binary | std::ios::trunc);
        if (!report) {
            std::fprintf(stderr, "HIBA: a jelentésfájl nem nyitható meg írásra: %s\n", opt.reportPath.c_str());
            return 1;
        }
        report << kTsvHeader << "\n";
    }

    size_t nTotal = 0, nOk = 0, nOpenFail = 0, nCrash = 0, nTimeout = 0, nLimit = 0, nSkip = 0, nOtherErr = 0;
    size_t nInt32Src = 0, nNonFiniteFiles = 0;

    for (const auto& f : files) {
        const fs::path rel = fs::relative(f, inDir, ec);
        const std::string relStr = rel.generic_string();
        ++nTotal;

        const bool supported = opt.allFiles ? !isMetadataHelperExt(f) : player::isAudioFile(f.string());
        if (!supported) {
            ++nSkip;
            FileResult skip;
            skip.relPath = relStr;
            skip.status = "SKIP_UNSUPPORTED";
            skip.error = "nem támogatott kiterjesztés";
            if (report) report << formatTsvRow(skip) << "\n";
            continue;
        }

        fs::path outRel = rel;
        if (opt.keepExt) {
            outRel = fs::path(rel.string() + ".wav");
        } else {
            outRel.replace_extension(".wav");
        }
        const fs::path outFile = outDir / outRel;

        const FileResult r = runIsolatedChild(exePath, f, outFile, relStr, opt);
        if (report) {
            report << formatTsvRow(r) << "\n";
            report.flush();
        }

        if (r.status == "OK") {
            ++nOk;
            if (r.srcBits == 32 && r.dsdRate == 0) ++nInt32Src;
            if (r.nonFinite > 0) ++nNonFiniteFiles;
        } else if (r.status == "OPEN_FAIL" || r.status == "INVALID_FMT") {
            ++nOpenFail;
        } else if (r.status.rfind("CRASH", 0) == 0) {
            ++nCrash;
            std::fprintf(stderr, "OSSZEOMLAS [%s]: %s (%s)\n", r.status.c_str(), relStr.c_str(), r.error.c_str());
        } else if (r.status == "TIMEOUT") {
            ++nTimeout;
            std::fprintf(stderr, "IDOTULLEPES: %s (%s)\n", relStr.c_str(), r.error.c_str());
        } else if (r.status == "FRAME_LIMIT") {
            ++nLimit;
            std::fprintf(stderr, "KERETKORLAT: %s (%s)\n", relStr.c_str(), r.error.c_str());
        } else {
            ++nOtherErr;
            std::fprintf(stderr, "HIBA [%s]: %s (%s)\n", r.status.c_str(), relStr.c_str(), r.error.c_str());
        }
    }

    std::printf("Összesítés (%s): összes=%zu, OK=%zu, OPEN_FAIL=%zu, CRASH=%zu, TIMEOUT=%zu, LIMIT=%zu, SKIP=%zu, EGYÉB=%zu, 32bit_forrás=%zu, NaN/Inf_fájl=%zu\n",
                inDirStr.c_str(), nTotal, nOk, nOpenFail, nCrash, nTimeout, nLimit, nSkip, nOtherErr, nInt32Src, nNonFiniteFiles);
    return (nCrash > 0 || nTimeout > 0) ? 2 : 0;
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == "--dir") opt.dirMode = true;
        else if (a == "--single") opt.singleMode = true;
        else if (a == "--keep-ext") opt.keepExt = true;
        else if (a == "--all-files") opt.allFiles = true;
        else if (a == "--timeout") {
            const char* v = next();
            if (!v) return usage();
            opt.timeoutSec = std::atoi(v);
        } else if (a == "--mem-limit-mb") {
            const char* v = next();
            if (!v) return usage();
            opt.memLimitMb = std::strtoull(v, nullptr, 10);
        } else if (a == "--max-frames") {
            const char* v = next();
            if (!v) return usage();
            opt.maxFrames = std::strtoull(v, nullptr, 10);
        } else if (a == "--dsd-rate") {
            const char* v = next();
            if (!v) return usage();
            opt.dsdTargetRate = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
        } else if (a == "--dsd-engine") {
            const char* v = next();
            if (!v) return usage();
            if (std::string(v) == "fft64") opt.dsdEngine = srcconv::FileEngine::Fft64;
            else if (std::string(v) == "fftdd") opt.dsdEngine = srcconv::FileEngine::FftDD;
            else return usage();
        } else if (a == "--dsd-edge") {
            const char* v = next();
            if (!v) return usage();
            if (std::string(v) == "none") opt.dsdEdge = srcconv::EdgeMode::None;
            else if (std::string(v) == "odd") opt.dsdEdge = srcconv::EdgeMode::Odd;
            else if (std::string(v) == "lpc") opt.dsdEdge = srcconv::EdgeMode::Lpc;
            else return usage();
        } else if (a == "--wide") {
            const char* v = next();
            if (!v) return usage();
            if (std::string(v) == "auto") opt.wide = WideOut::Auto;
            else if (std::string(v) == "int32") opt.wide = WideOut::Int32;
            else if (std::string(v) == "float32") opt.wide = WideOut::Float32;
            else return usage();
        } else if (a == "--report") {
            const char* v = next();
            if (!v) return usage();
            opt.reportPath = v;
        } else if (a == "--meta-out") {
            const char* v = next();
            if (!v) return usage();
            opt.metaOutPath = v;
        } else if (a == "-h" || a == "--help") {
            return usage();
        } else {
            pos.push_back(a);
        }
    }

    if (pos.size() != 2 || (opt.dirMode && opt.singleMode)) return usage();
    if (opt.dirMode) {
        std::string exe = selfExePath();
        if (exe.empty() && argc > 0 && argv[0]) exe = argv[0];
        return runDirMode(exe, pos[0], pos[1], opt);
    }
    return decodeSingle(pos[0], pos[1], opt);
}
