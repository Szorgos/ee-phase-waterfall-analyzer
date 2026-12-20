#pragma once
/**
 * @file mic_cal_parse.hpp
 * @brief Mikrofon-kalibrációs fájl (.txt, .cal, .frd, .csv) beolvasása a motorban (K2, 1. lépés).
 *
 * Az import_parser.js `parseMicCalibration` / `detectMicCalAngle` függvényeinek C++ átirata, ugyanazokkal a
 * szabályokkal és hibakódokkal (a tests/test_import.js kalibrációs eseteivel azonos tesztvektorokat a
 * src/test_room.cpp futtatja). A JS-olvasó marad a 4.x és a gui5 előnézetéhez; a két olvasót a közös
 * tesztvektorok tartják össze.
 *
 * Szabályok (azonosak a JS-ével):
 *  - UTF-8 BOM levágva; sorok: \r?\n; a sor szélei levágva;
 *  - '"', '*' vagy '#' kezdetű sor: fejléc (Sens Factor, szög);
 *  - pontosvessző vagy tabulátor mellett a vessző tizedesjel, egyébként elválasztó;
 *  - az első adatpont előtti, nem szám sorok (legfeljebb 12) fejlécnek számítanak;
 *  - tartomány: 10 Hz – 30 kHz, |dB| <= 30; nem növekvő frekvencia rendezve, azonos frekvencia átlagolva;
 *  - legalább 3 egyedi pont.
 * Kiegészítés a JS-hez képest: `SERNO` (a fejlécből, csak figyelmeztetéshez; legfeljebb 64 bájt).
 *
 * Nem valós idejű kód: foglal, és a hívó (háttérszál) dolga, hogy a bemenet mérete korlátos legyen.
 */
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace aqulify::room {

struct MicCalPoint {
    double freq = 0.0;
    double db = 0.0;
    double phase = 0.0;
};

struct MicCalParsed {
    bool ok = false;
    std::string error;         // "", "empty", "unparsable", "outOfFreqRange", "outOfGainRange", "tooFewPoints"
    std::string errorDetail;   // nyelvfüggetlen: a hibás érték vagy sor (a mondatot a felület fordítja)
    bool hasSensitivity = false;
    double sensitivity = 0.0;  // dB, a "Sens Factor" értéke
    int calAngle = -1;         // 0 vagy 90; -1: ismeretlen
    std::string serial;        // SERNO a fejlécből; üres, ha nincs
    bool wasSorted = false;
    int mergedDuplicates = 0;
    std::vector<MicCalPoint> points;
    double minFreq = 0.0;
    double maxFreq = 0.0;
    double maxAbsDb = 0.0;
    double maxCorrectionDb = 0.0;
};

namespace miccal_detail {

inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isAlnum(char c) { return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }
inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

/** Kisbetűtől független egyezés a `s` p. pozícióján. */
inline bool matchCi(const std::string& s, size_t p, const char* lit) {
    for (size_t i = 0; lit[i]; ++i) {
        if (p + i >= s.size() || lower(s[p + i]) != lower(lit[i])) return false;
    }
    return true;
}

inline size_t skipSpaces(const std::string& s, size_t p) {
    while (p < s.size() && isSpace(s[p])) ++p;
    return p;
}

inline std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && isSpace(s[b])) ++b;
    while (e > b && isSpace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

/**
 * A szög egy szám szóközökkel megelőzve és "°" vagy "deg" követi: /(?:^|[^0-9])ANGLE\s*(?:°|deg)(?:[^a-z0-9]|$)/i.
 * Kézzel írt (nem std::regex), hogy hosszú bemeneten se legyen verem- vagy időgond.
 */
inline bool hasAngle(const std::string& s, const char* num) {
    const size_t n = std::char_traits<char>::length(num);
    for (size_t p = 0; p + n <= s.size(); ++p) {
        if (s.compare(p, n, num) != 0) continue;
        if (p > 0 && isDigit(s[p - 1])) continue;
        size_t q = skipSpaces(s, p + n);
        size_t after;
        if (q + 1 < s.size() && static_cast<unsigned char>(s[q]) == 0xC2 && static_cast<unsigned char>(s[q + 1]) == 0xB0)
            after = q + 2;                                  // "°" UTF-8-ban
        else if (matchCi(s, q, "deg"))
            after = q + 3;
        else
            continue;
        if (after >= s.size() || !isAlnum(s[after])) return true;
    }
    return false;
}

/** /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/ */
inline bool isNumberToken(const std::string& t) {
    size_t p = 0;
    if (p < t.size() && (t[p] == '+' || t[p] == '-')) ++p;
    size_t digitsBefore = 0;
    while (p < t.size() && isDigit(t[p])) { ++p; ++digitsBefore; }
    if (digitsBefore > 0) {
        if (p < t.size() && t[p] == '.') {
            ++p;
            while (p < t.size() && isDigit(t[p])) ++p;
        }
    } else {
        if (p >= t.size() || t[p] != '.') return false;
        ++p;
        size_t frac = 0;
        while (p < t.size() && isDigit(t[p])) { ++p; ++frac; }
        if (frac == 0) return false;
    }
    if (p < t.size() && (t[p] == 'e' || t[p] == 'E')) {
        ++p;
        if (p < t.size() && (t[p] == '+' || t[p] == '-')) ++p;
        size_t ed = 0;
        while (p < t.size() && isDigit(t[p])) { ++p; ++ed; }
        if (ed == 0) return false;
    }
    return p == t.size();
}

inline double toDouble(const std::string& t) { return std::strtod(t.c_str(), nullptr); }

/** /Sens\s*Factor\s*[:=]\s*([+-]?(?:\d+(?:\.\d*)?|\.\d+))\s*dB/i: az első találat értéke. */
inline bool findSensitivity(const std::string& line, double& out) {
    for (size_t p = 0; p + 4 <= line.size(); ++p) {
        if (!matchCi(line, p, "sens")) continue;
        size_t q = skipSpaces(line, p + 4);
        if (!matchCi(line, q, "factor")) continue;
        q = skipSpaces(line, q + 6);
        if (q >= line.size() || (line[q] != ':' && line[q] != '=')) continue;
        q = skipSpaces(line, q + 1);
        const size_t numStart = q;
        if (q < line.size() && (line[q] == '+' || line[q] == '-')) ++q;
        size_t d1 = 0;
        while (q < line.size() && isDigit(line[q])) { ++q; ++d1; }
        if (d1 > 0) {
            if (q < line.size() && line[q] == '.') {
                ++q;
                while (q < line.size() && isDigit(line[q])) ++q;
            }
        } else {
            if (q >= line.size() || line[q] != '.') continue;
            ++q;
            size_t d2 = 0;
            while (q < line.size() && isDigit(line[q])) { ++q; ++d2; }
            if (d2 == 0) continue;
        }
        const size_t numEnd = q;
        q = skipSpaces(line, q);
        if (!matchCi(line, q, "db")) continue;
        out = toDouble(line.substr(numStart, numEnd - numStart));
        return true;
    }
    return false;
}

/** SERNO[:=]? érték: [A-Za-z0-9._-]+, legfeljebb 64 bájt. Üres, ha nincs. */
inline std::string findSerial(const std::string& line) {
    for (size_t p = 0; p + 5 <= line.size(); ++p) {
        if (!matchCi(line, p, "serno")) continue;
        size_t q = skipSpaces(line, p + 5);
        if (q < line.size() && (line[q] == ':' || line[q] == '=')) q = skipSpaces(line, q + 1);
        std::string v;
        while (q < line.size() && v.size() < 64 &&
               (isAlnum(line[q]) || line[q] == '.' || line[q] == '_' || line[q] == '-'))
            v.push_back(line[q++]);
        if (!v.empty()) return v;
    }
    return {};
}

struct RawPoint {
    double freq = 0.0, db = 0.0, phase = 0.0;
    size_t lineNo = 0;
};

/** Szám a hibaüzenethez, mint a JS-ben: 5 → "5", 35.5 → "35.5". */
inline std::string fmtG(double v) {
    char b[40];
    std::snprintf(b, sizeof(b), "%.15g", v);
    return b;
}

inline MicCalParsed fail(const char* error, const std::string& detail) {
    MicCalParsed r;
    r.error = error;
    r.errorDetail = detail;
    return r;
}

}  // namespace miccal_detail

/** A szög a szövegből (fejlécsor vagy fájlnév): 90, 0, vagy -1. A 90° elsőbbséget élvez, mint a JS-ben. */
inline int detectMicCalAngle(const std::string& text) {
    if (text.empty()) return -1;
    if (miccal_detail::hasAngle(text, "90")) return 90;
    if (miccal_detail::hasAngle(text, "0")) return 0;
    return -1;
}

/**
 * A nyers pontok ellenőrzése, rendezése és összevonása (a JS-olvasó második fele; a telefonról vagy a gui5
 * `localStorage`-ából jövő, már pontokként érkező kalibráció is ezen megy át). A sorszám a hibaüzenethez kell.
 */
inline MicCalParsed finishMicCalPoints(std::vector<miccal_detail::RawPoint> raw, MicCalParsed base) {
    using miccal_detail::fail;
    for (const auto& p : raw) {
        if (p.freq < 10.0 || p.freq > 30000.0)
            return fail("outOfFreqRange", "L" + std::to_string(p.lineNo) + ": " + miccal_detail::fmtG(p.freq) + " Hz");
        if (std::fabs(p.db) > 30.0)
            return fail("outOfGainRange", "L" + std::to_string(p.lineNo) + ": " + miccal_detail::fmtG(p.db) + " dB");
    }
    bool wasSorted = false;
    for (size_t i = 1; i < raw.size(); ++i) {
        if (raw[i].freq < raw[i - 1].freq) { wasSorted = true; break; }
    }
    if (wasSorted)
        std::stable_sort(raw.begin(), raw.end(),
                         [](const miccal_detail::RawPoint& a, const miccal_detail::RawPoint& b) { return a.freq < b.freq; });

    std::vector<MicCalPoint> points;
    int merged = 0;
    for (size_t i = 0; i < raw.size();) {
        size_t j = i + 1;
        double sumDb = raw[i].db, sumPh = raw[i].phase;
        const double eps = std::max(1e-4, raw[i].freq * 1e-6);
        while (j < raw.size() && std::fabs(raw[j].freq - raw[i].freq) <= eps) {
            sumDb += raw[j].db;
            sumPh += raw[j].phase;
            ++j;
        }
        const size_t cnt = j - i;
        if (cnt > 1) merged += static_cast<int>(cnt - 1);
        points.push_back({ raw[i].freq, sumDb / static_cast<double>(cnt), sumPh / static_cast<double>(cnt) });
        i = j;
    }
    if (points.size() < 3) return fail("tooFewPoints", std::to_string(points.size()));

    base.ok = true;
    base.error.clear();
    base.errorDetail.clear();
    base.wasSorted = wasSorted;
    base.mergedDuplicates = merged;
    base.minFreq = base.maxFreq = points[0].freq;
    base.maxAbsDb = 0.0;
    base.maxCorrectionDb = 0.0;
    for (const auto& p : points) {
        if (p.freq < base.minFreq) base.minFreq = p.freq;
        if (p.freq > base.maxFreq) base.maxFreq = p.freq;
        if (std::fabs(p.db) >= base.maxAbsDb) {   // egyenlőségnél a későbbi pont, mint a JS-ben
            base.maxAbsDb = std::fabs(p.db);
            base.maxCorrectionDb = p.db;
        }
    }
    base.points = std::move(points);
    return base;
}

/** A kalibrációs fájl szövege (UTF-8) és a fájlnév (a szöghöz) alapján. */
inline MicCalParsed parseMicCalibration(const std::string& textIn, const std::string& fileName = std::string()) {
    using namespace miccal_detail;
    std::string text = textIn;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    if (trim(text).empty()) return fail("empty", "");

    MicCalParsed meta;
    std::vector<RawPoint> raw;
    int headerTextLines = 0;
    size_t lineNo = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string rawLine = text.substr(pos, (nl == std::string::npos ? text.size() : nl) - pos);
        pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
        ++lineNo;
        const std::string line = trim(rawLine);
        if (line.empty()) continue;

        auto readHeader = [&](const std::string& l) {
            double s = 0.0;
            if (findSensitivity(l, s)) { meta.hasSensitivity = true; meta.sensitivity = s; }
            if (meta.calAngle < 0) meta.calAngle = detectMicCalAngle(l);
            if (meta.serial.empty()) meta.serial = findSerial(l);
        };

        if (line[0] == '"' || line[0] == '*' || line[0] == '#') {
            readHeader(line);
            continue;
        }

        // Pontosvessző vagy tabulátor mellett a vessző tizedesjel, különben elválasztó
        const bool commaIsDecimal = line.find(';') != std::string::npos || line.find('\t') != std::string::npos;
        std::string clean = line;
        for (char& c : clean) {
            if (c == ';') c = ' ';
            else if (c == ',') c = commaIsDecimal ? '.' : ' ';
        }
        std::vector<std::string> tokens;
        {
            size_t i = 0;
            while (i < clean.size()) {
                while (i < clean.size() && isSpace(clean[i])) ++i;
                size_t j = i;
                while (j < clean.size() && !isSpace(clean[j])) ++j;
                if (j > i) tokens.push_back(clean.substr(i, j - i));
                i = j;
            }
        }

        if (tokens.size() >= 2 && isNumberToken(tokens[0]) && isNumberToken(tokens[1])) {
            const double f = toDouble(tokens[0]);
            const double db = toDouble(tokens[1]);
            double ph = (tokens.size() >= 3 && isNumberToken(tokens[2])) ? toDouble(tokens[2]) : 0.0;
            if (!std::isfinite(f) || !std::isfinite(db)) return fail("unparsable", "L" + std::to_string(lineNo) + ": " + line);
            raw.push_back({ f, db, std::isfinite(ph) ? ph : 0.0, lineNo });
        } else {
            // Az első adatpont előtti fejlécsorok (idézőjel nélkül, számokkal is)
            if (raw.empty() && headerTextLines < 12) {
                readHeader(line);
                ++headerTextLines;
                continue;
            }
            return fail("unparsable", "L" + std::to_string(lineNo) + ": " + line);
        }
    }

    if (meta.calAngle < 0 && !fileName.empty()) meta.calAngle = detectMicCalAngle(fileName);
    if (raw.empty()) return fail(headerTextLines > 0 ? "unparsable" : "empty", "");
    return finishMicCalPoints(std::move(raw), std::move(meta));
}

}  // namespace aqulify::room
