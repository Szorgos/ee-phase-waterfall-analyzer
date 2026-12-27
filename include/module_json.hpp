#pragma once
/**
 * @file module_json.hpp
 * @brief Közös segédek egy hangmodul beállításainak JSON-olvasásához és -írásához (set_<modul>, state.<modul>, profil "chain").
 *
 * Olvasás: egy hiányzó mező a mostani értéket hagyja. Szigorú mód (üzenet): egy meglévő, de hibás alakú mező megjegyzi a
 * nevét (bad), és a hívó az egész üzenetet elveti. Laza mód (profil): a hibás mező kimarad. A tartományt a sanitizeParams
 * vágja; itt csak az int32-ben és floatban ábrázolható határ véd.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "mini_json.hpp"

namespace ee_analyzer::modjson {

class Reader {
public:
    /** obj: a mezőket tartalmazó objektum (lehet nullptr: minden mező hiányzik). */
    Reader(const json::Value* obj, std::string& bad) : obj_(obj), bad_(bad) {}

    void real(const char* key, float& out) const { if (const auto* v = find(key)) take(*v, key, out); }
    void integer(const char* key, int32_t& out) const {
        float f = 0.0f;
        if (const auto* v = find(key); v && take(*v, key, f)) out = static_cast<int32_t>(std::lround(f));
    }
    void toggle(const char* key, int32_t& out) const {
        float f = 0.0f;
        if (const auto* v = find(key); v && take(*v, key, f)) out = f != 0.0f ? 1 : 0;
    }
    /** Pontosan n számból álló tömb; hibásnál egyik elem sem változik. */
    void reals(const char* key, float* out, size_t n) const { if (const auto* v = find(key)) row(*v, key, out, n); }
    /** rows × n-es táblázat. */
    template <size_t N>
    void table(const char* key, float (*out)[N], size_t rows) const {
        const auto* v = find(key);
        if (!v) return;
        if (v->type != json::Value::Type::Array || v->arr.size() != rows) { fail(key); return; }
        std::vector<float> all(rows * N);
        for (size_t r = 0; r < rows; ++r) if (!row(v->arr[r], key, &all[r * N], N)) return;
        for (size_t r = 0; r < rows; ++r) std::copy(&all[r * N], &all[r * N] + N, out[r]);
    }
    /** n kapcsoló egy bitmaszkba (az első elem a legalsó bit). */
    void bits(const char* key, int32_t& out, size_t n) const {
        const auto* v = find(key);
        float f[32] = {};
        if (!v || n > 32 || !row(*v, key, f, n)) return;
        out = 0;
        for (size_t i = 0; i < n; ++i) if (f[i] != 0.0f) out |= 1 << i;
    }
    /** Beágyazott objektum; hibás típusnál üres olvasó. */
    Reader section(const char* key) const {
        const auto* v = find(key);
        if (v && v->type != json::Value::Type::Object) { fail(key); v = nullptr; }
        return Reader(v, bad_);
    }

private:
    const json::Value* find(const char* key) const { return obj_ ? obj_->get(key) : nullptr; }
    void fail(const char* key) const { if (bad_.empty()) bad_ = key; }
    bool take(const json::Value& v, const char* key, float& out) const {
        const bool isBool = v.type == json::Value::Type::Bool;
        if (!isBool && (v.type != json::Value::Type::Number || !std::isfinite(v.num))) { fail(key); return false; }
        out = isBool ? (v.b ? 1.0f : 0.0f) : static_cast<float>(std::clamp(v.num, -1e6, 1e6));
        return true;
    }
    bool row(const json::Value& v, const char* key, float* out, size_t n) const {
        if (v.type != json::Value::Type::Array || v.arr.size() != n) { fail(key); return false; }
        std::vector<float> t(n);
        for (size_t i = 0; i < n; ++i) if (!take(v.arr[i], key, t[i])) return false;
        std::copy(t.begin(), t.end(), out);
        return true;
    }
    const json::Value* obj_;
    std::string& bad_;
};

/** Objektum írása mezőnként; a lebegőpontos szám legfeljebb `digits` tizedessel, a végső nullák nélkül. */
class Writer {
public:
    Writer& real(const char* key, double v, int digits = 2) { name(key); num(v, digits); return *this; }
    Writer& integer(const char* key, int64_t v) { name(key); s_ += std::to_string(v); return *this; }
    template <class T>
    Writer& reals(const char* key, const T* v, size_t n, int digits = 2) { name(key); list(v, n, digits); return *this; }
    template <class T, size_t N>
    Writer& table(const char* key, const T (*v)[N], size_t rows, int digits = 2) {
        name(key);
        s_ += '[';
        for (size_t r = 0; r < rows; ++r) { if (r) s_ += ','; list(v[r], N, digits); }
        s_ += ']';
        return *this;
    }
    Writer& bits(const char* key, int32_t mask, size_t n) {
        name(key);
        s_ += '[';
        for (size_t i = 0; i < n; ++i) { if (i) s_ += ','; s_ += mask >> i & 1 ? '1' : '0'; }
        s_ += ']';
        return *this;
    }
    /** Kész JSON-érték (beágyazott objektum, null, szöveg idézőjelekkel). */
    Writer& raw(const char* key, const std::string& json) { name(key); s_ += json; return *this; }
    std::string done() const { return s_ + '}'; }

    static std::string number(double v, int digits) {
        if (!std::isfinite(v)) return "null";
        char t[48];
        std::snprintf(t, sizeof t, "%.*f", digits, v);
        std::string r = t;
        if (r.find('.') != std::string::npos) {
            while (r.back() == '0') r.pop_back();
            if (r.back() == '.') r.pop_back();
        }
        return r == "-0" ? "0" : r;
    }

private:
    void name(const char* key) { s_ += s_.size() > 1 ? ",\"" : "\""; s_ += key; s_ += "\":"; }
    void num(double v, int digits) { s_ += number(v, digits); }
    template <class T>
    void list(const T* v, size_t n, int digits) {
        s_ += '[';
        for (size_t i = 0; i < n; ++i) { if (i) s_ += ','; num(static_cast<double>(v[i]), digits); }
        s_ += ']';
    }
    std::string s_ = "{";
};

} // namespace ee_analyzer::modjson
