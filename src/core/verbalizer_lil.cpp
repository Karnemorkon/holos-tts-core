#include "verbalizer_lil.h"

#include "ort_path.h"
#include "pcre2_util.h"
#include "utf8.h"

#include <onnxruntime_cxx_api.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace holos {
namespace {

constexpr int kCrfStates = 5;

// ---------------------------------------------------------------------------
// UTF-8 / Unicode helpers (вузький набір, потрібний обгортці)
// ---------------------------------------------------------------------------

struct DecodedCp {
    uint32_t cp = 0xFFFD;
    size_t len = 1;
};

DecodedCp decode_cp(const char* p, size_t n) {
    if (n == 0) return {0xFFFD, 0};
    const unsigned char c = static_cast<unsigned char>(p[0]);
    if (c < 0x80) return {c, 1};
    auto cont = [&](size_t i) {
        return i < n && (static_cast<unsigned char>(p[i]) & 0xC0) == 0x80;
    };
    if ((c & 0xE0) == 0xC0 && n >= 2 && cont(1)) {
        uint32_t cp = ((c & 0x1F) << 6) |
                      (static_cast<unsigned char>(p[1]) & 0x3F);
        if (cp >= 0x80) return {cp, 2};
    } else if ((c & 0xF0) == 0xE0 && n >= 3 && cont(1) && cont(2)) {
        uint32_t cp = ((c & 0x0F) << 12) |
                      ((static_cast<unsigned char>(p[1]) & 0x3F) << 6) |
                      (static_cast<unsigned char>(p[2]) & 0x3F);
        if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF))
            return {cp, 3};
    } else if ((c & 0xF8) == 0xF0 && n >= 4 && cont(1) && cont(2) &&
               cont(3)) {
        uint32_t cp = ((c & 0x07) << 18) |
                      ((static_cast<unsigned char>(p[1]) & 0x3F) << 12) |
                      ((static_cast<unsigned char>(p[2]) & 0x3F) << 6) |
                      (static_cast<unsigned char>(p[3]) & 0x3F);
        if (cp >= 0x10000 && cp <= 0x10FFFF) return {cp, 4};
    }
    return {0xFFFD, 1};
}

std::string encode_cp(uint32_t cp) {
    std::string o;
    if (cp < 0x80) {
        o += static_cast<char>(cp);
    } else if (cp < 0x800) {
        o += static_cast<char>(0xC0 | (cp >> 6));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        o += static_cast<char>(0xE0 | (cp >> 12));
        o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        o += static_cast<char>(0xF0 | (cp >> 18));
        o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return o;
}

struct CpText {
    std::string text;
    std::vector<uint32_t> cps;
    std::vector<size_t> bpos;  // bpos[i] = byte start of cp i; bpos[n] = size
};

CpText decode_text(const std::string& s) {
    CpText ct;
    ct.text = s;
    size_t i = 0;
    while (i < s.size()) {
        ct.bpos.push_back(i);
        DecodedCp d = decode_cp(s.data() + i, s.size() - i);
        ct.cps.push_back(d.cp);
        i += d.len;
    }
    ct.bpos.push_back(s.size());
    return ct;
}

// Python str.isspace() / re \s (основні Unicode-пробіли).
bool is_uws(uint32_t cp) {
    if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\v' ||
        cp == '\f')
        return true;
    return cp == 0x0085 || cp == 0x00A0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

bool is_ascii_digit(unsigned char c) { return c >= '0' && c <= '9'; }

bool has_ascii_digits(const std::string& s) {
    for (unsigned char c : s)
        if (is_ascii_digit(c)) return true;
    return false;
}

bool has_sub_or_super(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        DecodedCp d = decode_cp(s.data() + i, s.size() - i);
        if ((d.cp >= 0x2070 && d.cp <= 0x209F) || d.cp == 0x00B2 ||
            d.cp == 0x00B3 || d.cp == 0x00B9) {
            return true;
        }
        i += d.len;
    }
    return false;
}

// Швидкий гейт для HolosTTS-режиму: суто кирилична проза без цифр, символів,
// індексів (CO₂) та емодзі проходить за 0 мс, не торкаючись ONNX.
bool needs_normalization(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        DecodedCp d = decode_cp(s.data() + i, s.size() - i);
        const uint32_t cp = d.cp;
        if ((cp >= '0' && cp <= '9') || cp == '/' || cp == '&' || cp == '%' ||
            cp == '+' || cp == '=' || cp == '#' || cp == '@' || cp == '$' ||
            cp == 0x00B0 || cp == 0x00A9 || cp == 0x00AE || cp == 0x00B2 ||
            cp == 0x00B3 || cp == 0x00B9 || cp == 0x00D7 || cp == 0x00F7 ||
            cp == 0x00A3 || cp == 0x00A5 || cp == 0x20AC || cp == 0x2116 ||
            cp == 0x2122 || (cp >= 0x2070 && cp <= 0x209F) || cp >= 0x2600) {
            return true;
        }
        i += d.len;
    }
    return false;
}

bool is_cyr_lower(uint32_t cp) {
    return (cp >= 0x0430 && cp <= 0x044F) || (cp >= 0x0450 && cp <= 0x045F) ||
           cp == 0x0491;
}

uint32_t lower_cp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 0x20;
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;
    if (cp >= 0x0400 && cp <= 0x040F) return cp + 0x50;
    if (cp == 0x0490) return 0x0491;
    return cp;
}

uint32_t upper_cp(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 0x20;
    if (cp >= 0x0430 && cp <= 0x044F) return cp - 0x20;
    if (cp >= 0x0450 && cp <= 0x045F) return cp - 0x50;
    if (cp == 0x0491) return 0x0490;
    return cp;
}

bool cp_is_alpha(uint32_t cp) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return true;
    if (cp >= 0x0400 && cp <= 0x04FF) return true;
    if (cp == 0x00E9 || cp == 0x00C9) return true;  // é / É
    return false;
}

bool cp_is_lower(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return true;
    return is_cyr_lower(cp);
}

bool cp_is_alnum(uint32_t cp) {
    return cp_is_alpha(cp) || (cp >= '0' && cp <= '9');
}

std::string lower_utf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        DecodedCp d = decode_cp(s.data() + i, s.size() - i);
        out += encode_cp(lower_cp(d.cp));
        i += d.len;
    }
    return out;
}

std::string upper_first_utf8(const std::string& s) {
    if (s.empty()) return s;
    DecodedCp d = decode_cp(s.data(), s.size());
    uint32_t up = upper_cp(d.cp);
    if (up == d.cp) return s;
    return encode_cp(up) + s.substr(d.len);
}

size_t prev_cp_start(const std::string& s, size_t pos) {
    if (pos == 0) return 0;
    size_t i = pos - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}

std::string strip_unicode_ws(const std::string& s) {
    CpText ct = decode_text(s);
    size_t b = 0, e = ct.cps.size();
    while (b < e && is_uws(ct.cps[b])) ++b;
    while (e > b && is_uws(ct.cps[e - 1])) --e;
    return s.substr(ct.bpos[b], ct.bpos[e] - ct.bpos[b]);
}

std::string sanitize_utf8(const std::string& bytes) {
    std::string out;
    for (size_t i = 0; i < bytes.size();) {
        DecodedCp d = decode_cp(bytes.data() + i, bytes.size() - i);
        if (d.cp == 0xFFFD && d.len == 1) {
            out += "\xEF\xBF\xBD";
            ++i;
        } else {
            out.append(bytes, i, d.len);
            i += d.len;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Українські числівники / ординали (порт proto_lil3.py)
// ---------------------------------------------------------------------------

const char* const kHundreds[10] = {"",          "сто",      "двісті",
                                    "триста",    "чотириста", "п'ятсот",
                                    "шістсот",   "сімсот",   "вісімсот",
                                    "дев'ятсот"};
const char* const kTens[10] = {"",         "",         "двадцять",
                               "тридцять", "сорок",    "п'ятдесят",
                               "шістдесят", "сімдесят", "вісімдесят",
                               "дев'яносто"};
const char* const kMonthsGen[12] = {
    "січня",   "лютого", "березня", "квітня",   "травня",  "червня",
    "липня",   "серпня", "вересня", "жовтня",   "листопада", "грудня"};
const char* const kDigitNames[10] = {"нуль",  "один", "два",   "три",
                                     "чотири", "п'ять", "шість", "сім",
                                     "вісім", "дев'ять"};

const std::unordered_map<int, std::array<std::string, 3>>& ord_map() {
    static const std::unordered_map<int, std::array<std::string, 3>> m = {
        {0, {"нульовий", "нульового", "нульовому"}},
        {1, {"перший", "першого", "першому"}},
        {2, {"другий", "другого", "другому"}},
        {3, {"третій", "третього", "третьому"}},
        {4, {"четвертий", "четвертого", "четвертому"}},
        {5, {"п'ятий", "п'ятого", "п'ятому"}},
        {6, {"шостий", "шостого", "шостому"}},
        {7, {"сьомий", "сьомого", "сьомому"}},
        {8, {"восьмий", "восьмого", "восьмому"}},
        {9, {"дев'ятий", "дев'ятого", "дев'ятому"}},
        {10, {"десятий", "десятого", "десятому"}},
        {11, {"одинадцятий", "одинадцятого", "одинадцятому"}},
        {12, {"дванадцятий", "дванадцятого", "дванадцятому"}},
        {13, {"тринадцятий", "тринадцятого", "тринадцятому"}},
        {14, {"чотирнадцятий", "чотирнадцятого", "чотирнадцятому"}},
        {15, {"п'ятнадцятий", "п'ятнадцятого", "п'ятнадцятому"}},
        {16, {"шістнадцятий", "шістнадцятого", "шістнадцятому"}},
        {17, {"сімнадцятий", "сімнадцятого", "сімнадцятому"}},
        {18, {"вісімнадцятий", "вісімнадцятого", "вісімнадцятому"}},
        {19, {"дев'ятнадцятий", "дев'ятнадцятого", "дев'ятнадцятому"}},
        {20, {"двадцятий", "двадцятого", "двадцятому"}},
        {30, {"тридцятий", "тридцятого", "тридцятому"}},
        {40, {"сороковий", "сорокового", "сороковому"}},
        {50, {"п'ятдесятий", "п'ятдесятого", "п'ятдесятому"}},
        {60, {"шістдесятий", "шістдесятого", "шістдесятому"}},
        {70, {"сімдесятий", "сімдесятого", "сімдесятому"}},
        {80, {"вісімдесятий", "вісімдесятого", "вісімдесятому"}},
        {90, {"дев'яностий", "дев'яностого", "дев'яностому"}},
        {100, {"сотий", "сотого", "сотому"}},
        {200, {"двохсотий", "двохсотого", "двохсотому"}},
        {300, {"трьохсотий", "трьохсотого", "трьохсотому"}},
        {400, {"чотирьохсотий", "чотирьохсотого", "чотирьохсотому"}},
        {500, {"п'ятисотий", "п'ятисотого", "п'ятисотому"}},
        {600, {"шестисотий", "шестисотого", "шестисотому"}},
        {700, {"семисотий", "семисотого", "семисотому"}},
        {800, {"восьмисотий", "восьмисотого", "восьмисотому"}},
        {900, {"дев'ятисотий", "дев'ятисотого", "дев'ятисотому"}},
    };
    return m;
}

const std::unordered_map<int, std::string>& ord_neuter_map() {
    static const std::unordered_map<int, std::string> m = {
        {1, "перше"},       {2, "друге"},        {3, "третє"},
        {4, "четверте"},    {5, "п'яте"},        {6, "шосте"},
        {7, "сьоме"},       {8, "восьме"},       {9, "дев'яте"},
        {10, "десяте"},     {11, "одинадцяте"},  {12, "дванадцяте"},
        {13, "тринадцяте"}, {14, "чотирнадцяте"}, {15, "п'ятнадцяте"},
        {16, "шістнадцяте"}, {17, "сімнадцяте"}, {18, "вісімнадцяте"},
        {19, "дев'ятнадцяте"}, {20, "двадцяте"}, {30, "тридцяте"},
    };
    return m;
}

std::string ordinal(int n, int case_idx) {
    const auto& m = ord_map();
    auto it = m.find(n);
    if (it != m.end()) return it->second[static_cast<size_t>(case_idx)];
    int h = n / 100;
    int r = n % 100;
    if (r == 0) {
        auto i2 = m.find(h * 100);
        return i2 != m.end() ? i2->second[static_cast<size_t>(case_idx)] : "";
    }
    std::string tail;
    auto i3 = m.find(r);
    if (i3 != m.end()) {
        tail = i3->second[static_cast<size_t>(case_idx)];
    } else if (r >= 20 && r % 10) {
        auto i4 = m.find(r % 10);
        tail = std::string(kTens[r / 10]) + " " +
               (i4 != m.end() ? i4->second[static_cast<size_t>(case_idx)]
                              : std::string());
    } else {
        auto i5 = m.find(r);
        if (i5 != m.end())
            tail = i5->second[static_cast<size_t>(case_idx)];
    }
    if (h) {
        auto ih = m.find(h * 100);
        if (ih != m.end())
            return std::string(kHundreds[h]) + " " + tail;
    }
    return tail;
}

std::string ordinal_neuter(int n) {
    const auto& m = ord_neuter_map();
    auto it = m.find(n);
    if (it != m.end()) return it->second;
    if (n < 100) {
        auto i2 = m.find(n % 10);
        return std::string(kTens[n / 10]) + " " +
               (i2 != m.end() ? i2->second : std::string());
    }
    if (n < 1000) {
        return std::string(kHundreds[n / 100]) + " " + ordinal_neuter(n % 100);
    }
    return "";
}

std::string year_words(int year, int case_idx) {
    if (year == 1000) {
        static const char* const w[3] = {"тисячний", "тисячного", "тисячному"};
        return w[case_idx];
    }
    if (year == 2000) {
        static const char* const w[3] = {"двохтисячний", "двохтисячного",
                                         "двохтисячному"};
        return w[case_idx];
    }
    if (year < 2000) return "тисяча " + ordinal(year - 1000, case_idx);
    return "дві тисячі " + ordinal(year - 2000, case_idx);
}

bool spell_bare_digits(const std::string& text, std::string* out) {
    std::string t = strip_unicode_ws(text);
    if (t.empty()) return false;
    for (unsigned char c : t)
        if (!is_ascii_digit(c)) return false;
    if (t.size() >= 7 || (t.size() >= 2 && t[0] == '0')) {
        std::string r;
        for (char c : t) {
            if (!r.empty()) r += ' ';
            r += kDigitNames[c - '0'];
        }
        if (out) *out = r;
        return true;
    }
    return false;
}

std::string postfix(std::string s) {
    // Зберігаємо провідні й кінцеві пробіли (напр., SYMBOL norm " слеш " для
    // "чорний/білий" -> "чорний слеш білий").
    size_t lead_end = 0;
    while (lead_end < s.size() && s[lead_end] == ' ') ++lead_end;
    size_t trail_start = s.size();
    while (trail_start > lead_end && s[trail_start - 1] == ' ') --trail_start;
    std::string lead = s.substr(0, lead_end);
    std::string tail = s.substr(trail_start);
    std::string core = s.substr(lead_end, trail_start - lead_end);
    if (core.empty()) return s;

    static const std::unordered_set<std::string> kNumWords = {
        "двадцять", "тридцять", "сорок", "п'ятдесят", "шістдесят",
        "сімдесят", "вісімдесят", "дев'яносто", "сто", "двісті", "триста",
        "чотириста", "п'ятсот", "шістсот", "сімсот", "вісімсот",
        "дев'ятсот", "дві", "три", "чотири"};
    std::vector<std::string> toks;
    size_t start = 0;
    for (size_t i = 0; i <= core.size(); ++i) {
        if (i == core.size() || core[i] == ' ') {
            toks.push_back(core.substr(start, i - start));
            start = i + 1;
        }
    }
    for (size_t i = 0; i + 1 < toks.size(); ++i) {
        if (lower_utf8(toks[i]) != "одна") continue;
        std::string nxt = toks[i + 1];
        size_t trimmed = nxt.size();
        while (trimmed > 0 &&
               (nxt[trimmed - 1] == '.' || nxt[trimmed - 1] == ',' ||
                nxt[trimmed - 1] == ';' || nxt[trimmed - 1] == ':' ||
                nxt[trimmed - 1] == '!' || nxt[trimmed - 1] == '?')) {
            --trimmed;
        }
        if (lower_utf8(nxt.substr(0, trimmed)) != "тисяча") continue;
        if (i == 0 || kNumWords.find(lower_utf8(toks[i - 1])) == kNumWords.end()) {
            // Зберігаємо пунктуацію після «тисяча» (коми/крапки тощо).
            toks[i] = "тисяча" + nxt.substr(trimmed);
            toks[i + 1].clear();
        }
    }
    std::string out;
    for (const auto& t : toks) {
        if (t.empty()) continue;
        if (!out.empty()) out += ' ';
        out += t;
    }
    return lead + out + tail;
}

// ---------------------------------------------------------------------------
// Регекси / детерміновані правила (byte offsets у UTF-8)
// ---------------------------------------------------------------------------

struct RawPatch {
    size_t start = 0;
    size_t end = 0;
    std::string norm;
};

std::string group_str(const std::string& subject, const PCRE2_SIZE* ov, int g) {
    if (ov[2 * g] == PCRE2_UNSET || ov[2 * g + 1] == PCRE2_UNSET) return "";
    return subject.substr(ov[2 * g], ov[2 * g + 1] - ov[2 * g]);
}

bool parse_uint(const std::string& s, int* out) {
    if (s.empty() || s.size() > 9) return false;
    int v = 0;
    for (unsigned char c : s) {
        if (!is_ascii_digit(c)) return false;
        v = v * 10 + (c - '0');
    }
    if (out) *out = v;
    return true;
}

const util::Pcre2Ptr& re_card() {
    // Забороняємо сусідні групи цифр, щоб не різати 28-значні IBAN-и
    // (UA01 7972 3405 6460 7321 3414 7768).
    static const util::Pcre2Ptr r = util::compile(
        R"((?<![0-9])(?<![0-9][ -])([0-9]{4})([ -])([0-9]{4})\2([0-9]{4})\2([0-9]{4})(?![0-9])(?![ -][0-9]))");
    return r;
}
const util::Pcre2Ptr& re_date() {
    static const util::Pcre2Ptr r = util::compile(
        R"((?<![0-9])([0-9]{1,2})\.([0-9]{1,2})\.([0-9]{4})(?![0-9]))");
    return r;
}
const util::Pcre2Ptr& re_month_year() {
    static const util::Pcre2Ptr r = util::compile(
        R"((?<![0-9])(0?[1-9]|1[0-2])\.([0-9]{4})(?![0-9]))");
    return r;
}
const util::Pcre2Ptr& re_text_date() {
    static const util::Pcre2Ptr r = util::compile(
        R"((?<![0-9])([0-9]{1,2})(?=\s+(січня|лютого|березня|квітня|травня|червня|липня|серпня|вересня|жовтня|листопада|грудня)\b))");
    return r;
}
const util::Pcre2Ptr& re_year_roku() {
    static const util::Pcre2Ptr r =
        util::compile(R"((?<![0-9])([0-9]{4})(?=\s+року\b))");
    return r;
}
const util::Pcre2Ptr& re_year_rotsi() {
    static const util::Pcre2Ptr r =
        util::compile(R"((?<![0-9])([0-9]{4})(?=\s+році\b))");
    return r;
}
const util::Pcre2Ptr& re_year_rik() {
    static const util::Pcre2Ptr r =
        util::compile(R"((?<![0-9])([0-9]{4})(?=\s+рік\b))");
    return r;
}
const util::Pcre2Ptr& re_roku_suffix() {
    static const util::Pcre2Ptr r = util::compile(R"(\s+року\b)");
    return r;
}
const util::Pcre2Ptr& re_email_url() {
    static const util::Pcre2Ptr r = util::compile(
        R"([A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+|[A-Za-z][A-Za-z0-9+.\-]*://|www\.)");
    return r;
}
const util::Pcre2Ptr& re_initials() {
    static const util::Pcre2Ptr r = util::compile(R"(^(?:[А-ЯЇІЄҐ]\.\s*){2,}$)");
    return r;
}
const util::Pcre2Ptr& re_sent_end() {
    static const util::Pcre2Ptr r = util::compile(R"([.!?…]+["»)\]]*\s+)");
    return r;
}

bool re_search(const util::Pcre2Ptr& re, const std::string& subject) {
    pcre2_match_data* md = pcre2_match_data_create_from_pattern(re.get(), nullptr);
    int rc = pcre2_match(re.get(),
                         reinterpret_cast<PCRE2_SPTR>(subject.data()),
                         subject.size(), 0, 0, md, nullptr);
    pcre2_match_data_free(md);
    return rc >= 0;
}

bool re_match_at(const util::Pcre2Ptr& re, const std::string& subject, size_t pos) {
    if (pos > subject.size()) return false;
    pcre2_match_data* md = pcre2_match_data_create_from_pattern(re.get(), nullptr);
    int rc = pcre2_match(re.get(),
                         reinterpret_cast<PCRE2_SPTR>(subject.data()),
                         subject.size(), pos, 0, md, nullptr);
    bool ok = rc >= 0;
    if (ok) {
        PCRE2_SIZE* ov = pcre2_get_ovector_pointer(md);
        ok = ov[0] == pos;
    }
    pcre2_match_data_free(md);
    return ok;
}

template <typename Fn>
void apply_regex(std::vector<RawPatch>& patches, std::string& work,
                 const std::string& plain, const util::Pcre2Ptr& re, Fn&& fn) {
    pcre2_match_data* md = pcre2_match_data_create_from_pattern(re.get(), nullptr);
    std::string out;
    out.reserve(work.size());
    PCRE2_SIZE last = 0;
    PCRE2_SIZE off = 0;
    const PCRE2_SIZE len = work.size();
    while (off <= len) {
        int rc = pcre2_match(re.get(),
                             reinterpret_cast<PCRE2_SPTR>(work.data()), len, off,
                             0, md, nullptr);
        if (rc < 0) break;
        PCRE2_SIZE* ov = pcre2_get_ovector_pointer(md);
        const size_t ms = ov[0], me = ov[1];
        auto rep = fn(plain, ov);
        if (rep.has_value()) {
            out.append(work, last, ms - last);
            out.append(me - ms, 'x');
            patches.push_back({ms, me, *rep});
            last = me;
        }
        if (me == ms) {
            if (me >= len) break;
            DecodedCp d = decode_cp(work.data() + me, len - me);
            off = me + d.len;
        } else {
            off = me;
        }
    }
    if (last < len) out.append(work, last, len - last);
    work.swap(out);
    pcre2_match_data_free(md);
}

std::string lower_utf8_str(const std::string& s) { return lower_utf8(s); }

std::string prev_word(const std::string& text, size_t pos);

bool at_sentence_start(const std::string& text, size_t pos) {
    static const std::unordered_set<std::string> kAbbrBeforeDot = {
        "п",    "р",    "ст",   "ч",    "буд",  "кв",   "вул",
        "просп", "див", "рис",  "табл", "тис",  "млн",  "млрд",
        "м",    "с",    "смт",  "обл",  "р-н",  "гол",  "ім"};
    size_t i = pos;
    while (i > 0) {
        size_t p = prev_cp_start(text, i);
        DecodedCp d = decode_cp(text.data() + p, text.size() - p);
        uint32_t cp = d.cp;
        if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '"' || cp == '\'' ||
            cp == 0x00AB || cp == 0x00BB || cp == '(' || cp == ')') {
            i = p;
            continue;
        }
        if (cp == '!' || cp == '?' || cp == 0x2026) return true;
        if (cp == '.') {
            std::string pw = prev_word(text, p);
            if (pw.empty()) return true;
            if (kAbbrBeforeDot.find(pw) != kAbbrBeforeDot.end()) return false;
            // Ініціали на кшталт «Т. Г.» (одна літера перед крапкою).
            if (utf8::len(pw) == 1) return false;
            return true;
        }
        return false;
    }
    return true;
}

bool is_accusative_date_prep(const std::string& w) {
    return w == "по" || w == "на" || w == "за" || w == "про" || w == "через";
}

std::string prev_word(const std::string& text, size_t pos) {
    size_t i = pos;
    while (i > 0) {
        size_t p = prev_cp_start(text, i);
        DecodedCp d = decode_cp(text.data() + p, text.size() - p);
        if (d.cp == ' ' || d.cp == '\t' || d.cp == '\n')
            i = p;
        else
            break;
    }
    size_t end = i;
    while (i > 0) {
        size_t p = prev_cp_start(text, i);
        DecodedCp d = decode_cp(text.data() + p, text.size() - p);
        if (cp_is_alnum(d.cp) || d.cp == '\'' || d.cp == 0x2019 || d.cp == 0x02BC)
            i = p;
        else
            break;
    }
    return lower_utf8_str(text.substr(i, end - i));
}

std::string cap_if_start(const std::string& plain, size_t pos,
                         const std::string& words) {
    if (!words.empty() && at_sentence_start(plain, pos))
        return upper_first_utf8(words);
    return words;
}

std::vector<RawPatch> deterministic_spans(const std::string& plain) {
    std::vector<RawPatch> spans;
    std::string work = plain;

    apply_regex(spans, work, plain, re_card(),
                [&](const std::string& orig, const PCRE2_SIZE* ov)
                    -> std::optional<std::string> {
                    int gidx[4] = {1, 3, 4, 5};
                    std::string words;
                    for (size_t g = 0; g < 4; ++g) {
                        std::string grp = group_str(orig, ov, gidx[g]);
                        if (g) words += ", ";
                        for (size_t k = 0; k < grp.size(); ++k) {
                            if (k) words += ' ';
                            words += kDigitNames[grp[k] - '0'];
                        }
                    }
                    return cap_if_start(orig, ov[0], words);
                });

    apply_regex(spans, work, plain, re_date(),
                [&](const std::string& orig, const PCRE2_SIZE* ov)
                    -> std::optional<std::string> {
                    int d = 0, mo = 0, y = 0;
                    if (!parse_uint(group_str(orig, ov, 1), &d) ||
                        !parse_uint(group_str(orig, ov, 2), &mo) ||
                        !parse_uint(group_str(orig, ov, 3), &y))
                        return std::nullopt;
                    if (!(d >= 1 && d <= 31 && mo >= 1 && mo <= 12 && y >= 1000 &&
                          y <= 2999))
                        return std::nullopt;
                    std::string day =
                        is_accusative_date_prep(prev_word(orig, ov[0]))
                            ? ordinal_neuter(d)
                            : ordinal(d, 1);
                    std::string words = day + " " + kMonthsGen[mo - 1] + " " +
                                        year_words(y, 1) + " року";
                    return cap_if_start(orig, ov[0], words);
                });

    apply_regex(spans, work, plain, re_month_year(),
                [&](const std::string& orig, const PCRE2_SIZE* ov)
                    -> std::optional<std::string> {
                    int mo = 0, y = 0;
                    if (!parse_uint(group_str(orig, ov, 1), &mo) ||
                        !parse_uint(group_str(orig, ov, 2), &y))
                        return std::nullopt;
                    if (!(mo >= 1 && mo <= 12 && y >= 1000 && y <= 2999))
                        return std::nullopt;
                    bool has_roku =
                        re_match_at(re_roku_suffix(), orig, static_cast<size_t>(ov[1]));
                    std::string words = std::string(kMonthsGen[mo - 1]) + " " +
                                        year_words(y, 1) + (has_roku ? "" : " року");
                    return cap_if_start(orig, ov[0], words);
                });

    apply_regex(spans, work, plain, re_text_date(),
                [&](const std::string& orig, const PCRE2_SIZE* ov)
                    -> std::optional<std::string> {
                    int d = 0;
                    if (!parse_uint(group_str(orig, ov, 1), &d)) return std::nullopt;
                    if (!(d >= 1 && d <= 31)) return std::nullopt;
                    std::string day =
                        is_accusative_date_prep(prev_word(orig, ov[0]))
                            ? ordinal_neuter(d)
                            : ordinal(d, 1);
                    return cap_if_start(orig, ov[0], day);
                });

    auto year_pass = [&](const util::Pcre2Ptr& re, int case_idx) {
        apply_regex(spans, work, plain, re,
                    [&](const std::string& orig, const PCRE2_SIZE* ov)
                        -> std::optional<std::string> {
                        int y = 0;
                        if (!parse_uint(group_str(orig, ov, 1), &y))
                            return std::nullopt;
                        if (!(y >= 1000 && y <= 2999)) return std::nullopt;
                        return cap_if_start(orig, ov[0], year_words(y, case_idx));
                    });
    };
    year_pass(re_year_roku(), 1);
    year_pass(re_year_rotsi(), 2);
    year_pass(re_year_rik(), 0);

    return spans;
}

void strip_stress_with_map(const std::string& text, std::string* plain,
                           std::vector<size_t>* omap) {
    plain->clear();
    plain->reserve(text.size());
    omap->clear();
    omap->reserve(text.size() + 1);
    for (size_t i = 0; i < text.size();) {
        if (i + 1 < text.size() &&
            static_cast<unsigned char>(text[i]) == 0xCC &&
            static_cast<unsigned char>(text[i + 1]) == 0x81) {
            i += 2;
            continue;
        }
        omap->push_back(i);
        plain->push_back(text[i]);
        ++i;
    }
    omap->push_back(text.size());
}

// ---------------------------------------------------------------------------
// Вікна / структури аналізу
// ---------------------------------------------------------------------------

struct Window {
    size_t start = 0, end = 0, core_lo = 0, core_hi = 0;
};

struct ModelSpan {
    size_t start = 0;  // byte offsets у тексті analyze()
    size_t end = 0;
    std::string norm;
    int cls_id = -1;
    int mode_id = -1;
};

struct AnalyzeResult {
    std::string output;
    std::vector<ModelSpan> spans;
};

struct Encoded {
    std::vector<int64_t> ids;
    std::vector<int> offs;  // per token -> codepoint index in chunk
    std::vector<size_t> bpos;  // cp byte starts in chunk
};

struct SpansOut {
    std::vector<int> cls_ids;
    std::vector<int> mode_ids;
    std::vector<float> prefix;
    std::vector<uint8_t> mem_mask;
    std::vector<float> cross_k;
    std::vector<float> cross_v;
    size_t N = 0;
    size_t W = 0;
};

struct DecOut {
    std::vector<float> logits;
    std::vector<float> step_k;
    std::vector<float> step_v;
    std::vector<int64_t> step_k_shape;
    std::vector<int64_t> step_v_shape;
};

}  // namespace

// ===========================================================================
// Impl
// ===========================================================================

struct LilNormalizerVerbalizer::Impl {
    Ort::Env env_{ORT_LOGGING_LEVEL_WARNING, "holos-verbalizer-lil"};
    Ort::SessionOptions sess_opts_;
    Ort::MemoryInfo mem_info_ =
        Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Session enc_{nullptr};
    Ort::Session sp_{nullptr};
    Ort::Session dec_{nullptr};

    std::string last_error;
    bool ok = false;

    int64_t vocab_size = 0;
    int64_t d_model = 0;
    int64_t dec_layers = 0;
    int64_t heads = 0;
    int64_t dh = 0;
    int64_t ctx = 48;
    int64_t max_decode = 256;
    int64_t pad_id = 0, bos_id = 1, eos_id = 2, mask_id = 3;
    int64_t byte0 = 4, first_char = 260;
    size_t max_len = 320;
    size_t overlap = 64;

    int cls_latin_id = -1;
    int cls_url_id = -1;
    int cls_email_id = -1;
    int cls_emoji_id = -1;
    int cls_abbr_id = -1;
    int cls_roman_id = -1;
    int mode_drop_delete_id = -1;

    std::vector<uint32_t> vocab_chars;
    std::unordered_map<uint32_t, int64_t> char_to_id;
    float crf_trans[kCrfStates][kCrfStates]{};
    float crf_start[kCrfStates]{};
    float crf_end[kCrfStates]{};

    static std::string path_join(const std::string& dir, const std::string& f) {
        if (dir.empty()) return f;
        if (dir.back() == '/') return dir + f;
        return dir + "/" + f;
    }

    static bool file_exists(const std::string& p) {
        std::ifstream f(p, std::ios::binary);
        return f.good();
    }

    bool init(const std::string& dir) {
        try {
            const std::string cfg_path = path_join(dir, "config.json");
            const std::string enc_path = path_join(dir, "encoder.onnx");
            const std::string sp_path = path_join(dir, "spans.onnx");
            const std::string dec_path = path_join(dir, "decoder_step.onnx");
            for (const auto& p : {cfg_path, enc_path, sp_path, dec_path}) {
                if (!file_exists(p)) {
                    last_error = "missing " + p;
                    return false;
                }
            }
            std::ifstream f(cfg_path, std::ios::binary);
            nlohmann::json cfg;
            f >> cfg;

            if (cfg.contains("specials")) {
                const auto& sp = cfg["specials"];
                pad_id = sp.value("PAD", pad_id);
                bos_id = sp.value("BOS", bos_id);
                eos_id = sp.value("EOS", eos_id);
                mask_id = sp.value("MASK", mask_id);
                byte0 = sp.value("BYTE0", byte0);
                first_char = sp.value("FIRST_CHAR", first_char);
            }
            d_model = cfg.value("d", d_model);
            dec_layers = cfg.value("dec_layers", dec_layers);
            heads = cfg.value("heads", heads);
            dh = cfg.value("dh", dh);
            ctx = cfg.value("ctx", ctx);
            max_decode = cfg.value("max_decode", max_decode);
            max_len = static_cast<size_t>(cfg.value("max_len", 320));
            overlap = static_cast<size_t>(cfg.value("overlap", 64));
            vocab_size = cfg.value("vocab_size", vocab_size);

            const std::string chars = cfg.value("vocab_chars", std::string());
            CpText ct = decode_text(chars);
            vocab_chars = ct.cps;
            char_to_id.reserve(vocab_chars.size() * 2);
            for (size_t i = 0; i < vocab_chars.size(); ++i)
                char_to_id.emplace(vocab_chars[i], first_char + static_cast<int64_t>(i));
            if (vocab_size == 0)
                vocab_size = first_char + static_cast<int64_t>(vocab_chars.size());
            if (d_model <= 0 || dec_layers <= 0 || heads <= 0 || dh <= 0)
                throw std::runtime_error("invalid model dimensions in config.json");

            const auto& crf = cfg.at("crf");
            const auto& tr = crf.at("trans");
            for (int i = 0; i < kCrfStates; ++i)
                for (int j = 0; j < kCrfStates; ++j)
                    crf_trans[i][j] = tr.at(i).at(j).get<float>();
            const auto& st = crf.at("start");
            const auto& en = crf.at("end");
            for (int i = 0; i < kCrfStates; ++i) {
                crf_start[i] = st.at(i).get<float>();
                crf_end[i] = en.at(i).get<float>();
            }

            if (cfg.contains("taxonomy")) {
                const auto& tx = cfg["taxonomy"];
                if (tx.contains("classes") && tx["classes"].is_array()) {
                    const auto& cls = tx["classes"];
                    for (size_t i = 0; i < cls.size(); ++i) {
                        const std::string name = cls[i].get<std::string>();
                        if (name == "LATIN") cls_latin_id = static_cast<int>(i);
                        else if (name == "URL") cls_url_id = static_cast<int>(i);
                        else if (name == "EMAIL") cls_email_id = static_cast<int>(i);
                        else if (name == "EMOJI") cls_emoji_id = static_cast<int>(i);
                        else if (name == "ABBR") cls_abbr_id = static_cast<int>(i);
                        else if (name == "ROMAN") cls_roman_id = static_cast<int>(i);
                    }
                }
                if (tx.contains("attr_names") && tx.contains("attr_values") &&
                    tx["attr_names"].is_array() && tx["attr_values"].is_array()) {
                    const auto& names = tx["attr_names"];
                    const auto& vals = tx["attr_values"];
                    for (size_t i = 0; i < names.size() && i < vals.size(); ++i) {
                        if (names[i].get<std::string>() == "reading_mode" &&
                            vals[i].is_array()) {
                            for (size_t j = 0; j < vals[i].size(); ++j) {
                                if (vals[i][j].get<std::string>() == "DROP_DELETE") {
                                    mode_drop_delete_id = static_cast<int>(j);
                                    break;
                                }
                            }
                            break;
                        }
                    }
                }
            }

            sess_opts_.SetIntraOpNumThreads(4);
            sess_opts_.SetInterOpNumThreads(1);
            sess_opts_.SetGraphOptimizationLevel(
                GraphOptimizationLevel::ORT_ENABLE_ALL);

            enc_ = Ort::Session(env_, holos::ort_path(enc_path).c_str(), sess_opts_);
            sp_ = Ort::Session(env_, holos::ort_path(sp_path).c_str(), sess_opts_);
            dec_ = Ort::Session(env_, holos::ort_path(dec_path).c_str(), sess_opts_);

            ok = true;
            return true;
        } catch (const std::exception& e) {
            last_error = e.what();
            return false;
        }
    }

    Encoded encode_text(const std::string& s) const {
        Encoded e;
        size_t i = 0;
        int cp_index = 0;
        while (i < s.size()) {
            e.bpos.push_back(i);
            DecodedCp d = decode_cp(s.data() + i, s.size() - i);
            auto it = char_to_id.find(d.cp);
            if (it != char_to_id.end()) {
                e.ids.push_back(it->second);
                e.offs.push_back(cp_index);
            } else {
                for (size_t j = 0; j < d.len; ++j) {
                    e.ids.push_back(byte0 +
                                    static_cast<unsigned char>(s[i + j]));
                    e.offs.push_back(cp_index);
                }
            }
            ++cp_index;
            i += d.len;
        }
        e.bpos.push_back(s.size());
        return e;
    }

    std::string decode_ids(const std::vector<int64_t>& ids) const {
        std::string out, buf;
        auto flush = [&]() {
            if (!buf.empty()) {
                out += sanitize_utf8(buf);
                buf.clear();
            }
        };
        for (int64_t id : ids) {
            if (id == eos_id) break;
            if (id >= byte0 && id < first_char) {
                int64_t b = id - byte0;
                if (b >= 0 && b < 256) buf.push_back(static_cast<char>(b));
                continue;
            }
            flush();
            if (id >= first_char) {
                int64_t idx = id - first_char;
                if (idx >= 0 && static_cast<size_t>(idx) < vocab_chars.size())
                    out += encode_cp(vocab_chars[static_cast<size_t>(idx)]);
            }
        }
        flush();
        return out;
    }

    std::vector<int> viterbi(const float* em, size_t len) const {
        static_assert(kCrfStates == 5, "CRF has 5 BIOES tags");
        std::array<float, kCrfStates> score{};
        for (int j = 0; j < kCrfStates; ++j) score[j] = crf_start[j] + em[j];
        std::vector<std::array<int, kCrfStates>> bps(len);
        for (size_t t = 1; t < len; ++t) {
            std::array<float, kCrfStates> next{};
            for (int j = 0; j < kCrfStates; ++j) {
                float best = -std::numeric_limits<float>::infinity();
                int bi = 0;
                for (int i = 0; i < kCrfStates; ++i) {
                    float v = score[static_cast<size_t>(i)] + crf_trans[i][j];
                    if (v > best) {
                        best = v;
                        bi = i;
                    }
                }
                bps[t][static_cast<size_t>(j)] = bi;
                next[static_cast<size_t>(j)] = best + em[t * kCrfStates + j];
            }
            score = next;
        }
        float best = -std::numeric_limits<float>::infinity();
        int bi = 0;
        for (int j = 0; j < kCrfStates; ++j) {
            float v = score[static_cast<size_t>(j)] + crf_end[j];
            if (v > best) {
                best = v;
                bi = j;
            }
        }
        std::vector<int> path(len);
        if (len == 0) return path;
        path[len - 1] = bi;
        for (size_t t = len - 1; t > 0; --t) {
            path[t - 1] = bps[t][static_cast<size_t>(path[t])];
        }
        return path;
    }

    static std::vector<std::pair<size_t, size_t>> spans_from_tags(
        const std::vector<int>& tags) {
        std::vector<std::pair<size_t, size_t>> spans;
        long long start = -1;
        for (size_t k = 0; k < tags.size(); ++k) {
            int t = tags[k];
            if (t == 4) {  // S
                spans.push_back({k, k + 1});
                start = -1;
            } else if (t == 1) {  // B
                start = static_cast<long long>(k);
            } else if (t == 3 && start >= 0) {  // E
                spans.push_back({static_cast<size_t>(start), k + 1});
                start = -1;
            } else if (t == 0) {  // O
                start = -1;
            }
        }
        return spans;
    }

    std::vector<Window> plan_windows(const CpText& ct) const {
        const size_t n = ct.cps.size();
        if (n <= max_len) return {{0, n, 0, n}};
        std::vector<size_t> cuts = {0, n};
        const auto& re = re_sent_end();
        pcre2_match_data* md = pcre2_match_data_create_from_pattern(re.get(), nullptr);
        PCRE2_SIZE off = 0, len = ct.text.size();
        while (off <= len) {
            int rc = pcre2_match(re.get(),
                                 reinterpret_cast<PCRE2_SPTR>(ct.text.data()), len,
                                 off, 0, md, nullptr);
            if (rc < 0) break;
            PCRE2_SIZE* ov = pcre2_get_ovector_pointer(md);
            size_t me = ov[1];
            auto it = std::lower_bound(ct.bpos.begin(), ct.bpos.end(), me);
            if (it != ct.bpos.end())
                cuts.push_back(static_cast<size_t>(it - ct.bpos.begin()));
            if (ov[1] == ov[0]) {
                if (me >= len) break;
                DecodedCp d = decode_cp(ct.text.data() + me, len - me);
                off = me + d.len;
            } else {
                off = me;
            }
        }
        pcre2_match_data_free(md);
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

        std::vector<Window> wins;
        const size_t half = overlap / 2;
        size_t a = 0;
        const size_t limit_delta = max_len >= overlap ? max_len - overlap : 0;
        while (a < n) {
            size_t limit = a + limit_delta;
            auto it = std::upper_bound(cuts.begin(), cuts.end(), limit);
            bool has_fit = false;
            size_t b = 0;
            if (it != cuts.begin()) {
                auto jt = it;
                --jt;
                if (*jt > a) {
                    b = *jt;
                    has_fit = true;
                }
            }
            if (has_fit) {
                wins.push_back({a >= half ? a - half : 0,
                                std::min(n, b + half), a, b});
                a = b;
                continue;
            }
            b = n;
            for (size_t c : cuts)
                if (c > a) {
                    b = c;
                    break;
                }
            size_t pos = a, lo = a;
            while (true) {
                size_t end = std::min(pos + max_len, b);
                size_t hi = (end == b) ? b : end - half;
                wins.push_back({pos, end, lo, hi});
                if (end == b) break;
                size_t nxt = end - overlap;
                size_t stop = std::min(nxt + half, hi);
                for (size_t k = nxt; k < stop; ++k) {
                    if (is_uws(ct.cps[k])) {
                        nxt = k + 1;
                        break;
                    }
                }
                pos = nxt;
                lo = hi;
            }
            a = b;
        }
        return wins;
    }

    void run_encoder(const std::vector<int64_t>& ids,
                     std::vector<float>* hidden,
                     std::vector<float>* emissions) {
        const size_t L = ids.size();
        std::vector<uint8_t> mask(L, 1);
        std::vector<int64_t> shape_ids{1, static_cast<int64_t>(L)};
        std::vector<int64_t> shape_mask{1, static_cast<int64_t>(L)};
        std::vector<Ort::Value> feed;
        feed.reserve(2);
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, const_cast<int64_t*>(ids.data()), ids.size(),
            shape_ids.data(), shape_ids.size()));
        feed.push_back(Ort::Value::CreateTensor<bool>(
            mem_info_, reinterpret_cast<bool*>(mask.data()), mask.size(),
            shape_mask.data(), shape_mask.size()));
        static const char* const kIn[] = {"ids", "mask"};
        static const char* const kOut[] = {"hidden", "emissions"};
        std::vector<const char*> in_names = {kIn[0], kIn[1]};
        std::vector<const char*> out_names = {kOut[0], kOut[1]};
        auto res = enc_.Run(Ort::RunOptions{nullptr}, in_names.data(), feed.data(),
                            feed.size(), out_names.data(), out_names.size());
        auto copy_f32 = [&](const Ort::Value& v, std::vector<float>* dst) {
            auto info = v.GetTensorTypeAndShapeInfo();
            size_t n = info.GetElementCount();
            const float* p = v.GetTensorData<float>();
            dst->assign(p, p + n);
        };
        copy_f32(res[0], hidden);
        copy_f32(res[1], emissions);
    }

    SpansOut run_spans(const std::vector<float>& hidden, size_t L,
                       const std::vector<int64_t>& sb,
                       const std::vector<int64_t>& ss,
                       const std::vector<int64_t>& se, size_t win_w) {
        const size_t N = sb.size();
        std::vector<uint8_t> mask(L, 1);
        std::vector<int64_t> shape_h{1, static_cast<int64_t>(L), d_model};
        std::vector<int64_t> shape_mask{1, static_cast<int64_t>(L)};
        std::vector<int64_t> shape_sb{static_cast<int64_t>(N)};
        std::vector<int64_t> shape_ss{static_cast<int64_t>(N)};
        std::vector<int64_t> shape_se{static_cast<int64_t>(N)};
        std::vector<int64_t> shape_winw{1};
        int64_t win_w_val = static_cast<int64_t>(win_w);

        std::vector<Ort::Value> feed;
        feed.reserve(6);
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(hidden.data()), hidden.size(),
            shape_h.data(), shape_h.size()));
        feed.push_back(Ort::Value::CreateTensor<bool>(
            mem_info_, reinterpret_cast<bool*>(mask.data()), mask.size(),
            shape_mask.data(), shape_mask.size()));
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, const_cast<int64_t*>(sb.data()), sb.size(),
            shape_sb.data(), shape_sb.size()));
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, const_cast<int64_t*>(ss.data()), ss.size(),
            shape_ss.data(), shape_ss.size()));
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, const_cast<int64_t*>(se.data()), se.size(),
            shape_se.data(), shape_se.size()));
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, &win_w_val, 1, shape_winw.data(), shape_winw.size()));

        std::vector<const char*> in_names = {"hidden", "mask", "sb", "ss", "se",
                                             "win_w"};
        std::vector<const char*> out_names = {"cls", "mode", "prefix",
                                              "mem_mask", "cross_k", "cross_v"};
        auto res = sp_.Run(Ort::RunOptions{nullptr}, in_names.data(), feed.data(),
                           feed.size(), out_names.data(), out_names.size());

        SpansOut out;
        out.N = N;

        auto argmax_rows = [&](const Ort::Value& v, std::vector<int>* dst) {
            auto info = v.GetTensorTypeAndShapeInfo();
            auto sh = info.GetShape();
            if (sh.size() != 2 || static_cast<size_t>(sh[0]) != N || sh[1] <= 0)
                throw std::runtime_error("unexpected spans logits shape");
            const size_t cols = static_cast<size_t>(sh[1]);
            const float* p = v.GetTensorData<float>();
            dst->resize(N);
            for (size_t i = 0; i < N; ++i) {
                const float* row = p + i * cols;
                int best = 0;
                float best_v = -std::numeric_limits<float>::infinity();
                for (size_t c = 0; c < cols; ++c) {
                    if (row[c] > best_v) {
                        best_v = row[c];
                        best = static_cast<int>(c);
                    }
                }
                (*dst)[i] = best;
            }
        };
        argmax_rows(res[0], &out.cls_ids);
        argmax_rows(res[1], &out.mode_ids);

        auto prefix_info = res[2].GetTensorTypeAndShapeInfo();
        auto pshape = prefix_info.GetShape();
        if (pshape.size() != 3 || static_cast<size_t>(pshape[0]) != N ||
            pshape[1] != 2 || pshape[2] != d_model) {
            throw std::runtime_error("unexpected prefix shape");
        }
        const float* pp = res[2].GetTensorData<float>();
        out.prefix.assign(pp, pp + prefix_info.GetElementCount());

        auto mask_info = res[3].GetTensorTypeAndShapeInfo();
        auto mshape = mask_info.GetShape();
        if (mshape.size() != 2 || static_cast<size_t>(mshape[0]) != N)
            throw std::runtime_error("unexpected mem_mask shape");
        out.W = static_cast<size_t>(mshape[1]);
        const bool* mp = res[3].GetTensorData<bool>();
        size_t mcount = mask_info.GetElementCount();
        out.mem_mask.resize(mcount);
        for (size_t i = 0; i < mcount; ++i) out.mem_mask[i] = mp[i] ? 1 : 0;

        auto ck_info = res[4].GetTensorTypeAndShapeInfo();
        auto ckshape = ck_info.GetShape();
        if (ckshape.size() != 5 || ckshape[0] != dec_layers ||
            static_cast<size_t>(ckshape[1]) != N || ckshape[2] != heads ||
            static_cast<size_t>(ckshape[3]) != out.W || ckshape[4] != dh) {
            throw std::runtime_error("unexpected cross_k shape");
        }
        const float* ckp = res[4].GetTensorData<float>();
        out.cross_k.assign(ckp, ckp + ck_info.GetElementCount());
        auto cv_info = res[5].GetTensorTypeAndShapeInfo();
        const float* cvp = res[5].GetTensorData<float>();
        out.cross_v.assign(cvp, cvp + cv_info.GetElementCount());
        return out;
    }

    DecOut decoder_step(const std::vector<int64_t>& tok_id,
                        const std::vector<float>& prefix_vec, bool use_prefix,
                        int64_t pos, const std::vector<float>& past_k,
                        const std::vector<float>& past_v, int64_t P_past,
                        const std::vector<uint8_t>& past_valid,
                        const std::vector<float>& cross_k,
                        const std::vector<float>& cross_v,
                        const std::vector<uint8_t>& mem_mask, size_t N,
                        size_t W) {
        const int64_t n = static_cast<int64_t>(N);
        std::vector<int64_t> shape_tok{n};
        std::vector<int64_t> shape_pv{n, d_model};
        std::vector<int64_t> shape_one{1};
        std::vector<int64_t> shape_valid{static_cast<int64_t>(past_valid.size())};
        std::vector<int64_t> shape_past{dec_layers, n, heads, P_past, dh};
        std::vector<int64_t> shape_cross{dec_layers, n, heads,
                                         static_cast<int64_t>(W), dh};
        std::vector<int64_t> shape_mask{n, static_cast<int64_t>(W)};
        bool use_prefix_val = use_prefix;
        int64_t pos_val = pos;

        std::vector<Ort::Value> feed;
        feed.reserve(10);
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, const_cast<int64_t*>(tok_id.data()), tok_id.size(),
            shape_tok.data(), shape_tok.size()));
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(prefix_vec.data()), prefix_vec.size(),
            shape_pv.data(), shape_pv.size()));
        feed.push_back(Ort::Value::CreateTensor<bool>(
            mem_info_, &use_prefix_val, 1, shape_one.data(), shape_one.size()));
        feed.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info_, &pos_val, 1, shape_one.data(), shape_one.size()));
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(past_k.data()), past_k.size(),
            shape_past.data(), shape_past.size()));
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(past_v.data()), past_v.size(),
            shape_past.data(), shape_past.size()));
        feed.push_back(Ort::Value::CreateTensor<bool>(
            mem_info_, reinterpret_cast<bool*>(
                          const_cast<uint8_t*>(past_valid.data())),
            past_valid.size(), shape_valid.data(), shape_valid.size()));
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(cross_k.data()), cross_k.size(),
            shape_cross.data(), shape_cross.size()));
        feed.push_back(Ort::Value::CreateTensor<float>(
            mem_info_, const_cast<float*>(cross_v.data()), cross_v.size(),
            shape_cross.data(), shape_cross.size()));
        feed.push_back(Ort::Value::CreateTensor<bool>(
            mem_info_, reinterpret_cast<bool*>(
                          const_cast<uint8_t*>(mem_mask.data())),
            mem_mask.size(), shape_mask.data(), shape_mask.size()));

        std::vector<const char*> in_names = {
            "tok_id", "prefix_vec", "use_prefix", "pos", "past_k", "past_v",
            "past_valid", "cross_k", "cross_v", "mem_mask"};
        std::vector<const char*> out_names = {"logits", "step_k", "step_v"};
        auto res = dec_.Run(Ort::RunOptions{nullptr}, in_names.data(), feed.data(),
                            feed.size(), out_names.data(), out_names.size());

        DecOut out;
        auto lshape = res[0].GetTensorTypeAndShapeInfo().GetShape();
        const float* lp = res[0].GetTensorData<float>();
        size_t lcount = res[0].GetTensorTypeAndShapeInfo().GetElementCount();
        out.logits.assign(lp, lp + lcount);
        auto kshape = res[1].GetTensorTypeAndShapeInfo().GetShape();
        out.step_k_shape = kshape;
        const float* kp = res[1].GetTensorData<float>();
        size_t kcount = res[1].GetTensorTypeAndShapeInfo().GetElementCount();
        out.step_k.assign(kp, kp + kcount);
        auto vshape = res[2].GetTensorTypeAndShapeInfo().GetShape();
        out.step_v_shape = vshape;
        const float* vp = res[2].GetTensorData<float>();
        size_t vcount = res[2].GetTensorTypeAndShapeInfo().GetElementCount();
        out.step_v.assign(vp, vp + vcount);
        (void)lshape;
        return out;
    }

    static std::vector<float> concat_kv(const std::vector<float>& a,
                                        const std::vector<float>& b,
                                        size_t L_dec, size_t N, size_t H,
                                        size_t Pa, size_t Pb, size_t D) {
        std::vector<float> out(L_dec * N * H * (Pa + Pb) * D);
        const size_t block_a = Pa * D;
        const size_t block_b = Pb * D;
        const size_t block_o = (Pa + Pb) * D;
        for (size_t l = 0; l < L_dec; ++l)
            for (size_t n = 0; n < N; ++n)
                for (size_t h = 0; h < H; ++h) {
                    size_t idx = (l * N + n) * H + h;
                    std::memcpy(out.data() + idx * block_o,
                                a.data() + idx * block_a, block_a * sizeof(float));
                    std::memcpy(out.data() + idx * block_o + block_a,
                                b.data() + idx * block_b, block_b * sizeof(float));
                }
        return out;
    }

    static std::vector<float> filter_kv(const std::vector<float>& a,
                                        size_t L_dec, size_t N, size_t H,
                                        size_t P, size_t D,
                                        const std::vector<size_t>& keep,
                                        size_t newN) {
        std::vector<float> out(L_dec * newN * H * P * D);
        const size_t block = P * D;
        for (size_t l = 0; l < L_dec; ++l)
            for (size_t j = 0; j < newN; ++j) {
                size_t src_n = keep[j];
                for (size_t h = 0; h < H; ++h) {
                    size_t src = ((l * N + src_n) * H + h) * block;
                    size_t dst = ((l * newN + j) * H + h) * block;
                    std::memcpy(out.data() + dst, a.data() + src,
                                block * sizeof(float));
                }
            }
        return out;
    }

    static std::vector<uint8_t> filter_mask(const std::vector<uint8_t>& m,
                                            size_t N, size_t W,
                                            const std::vector<size_t>& keep,
                                            size_t newN) {
        std::vector<uint8_t> out(newN * W);
        for (size_t j = 0; j < newN; ++j)
            std::memcpy(out.data() + j * W, m.data() + keep[j] * W, W);
        return out;
    }

    std::vector<std::string> decode_window(const SpansOut& so,
                                           const std::vector<int64_t>& ss,
                                           const std::vector<int64_t>& se) {
        const size_t N = so.N;
        const size_t W = so.W;
        std::vector<std::string> norms(N);
        const size_t L_dec = static_cast<size_t>(dec_layers);
        const size_t H = static_cast<size_t>(heads);
        const size_t D = static_cast<size_t>(dh);
        const size_t DM = static_cast<size_t>(d_model);

        std::vector<int64_t> zeros_tok(N, 0);
        std::vector<int64_t> bos_tok(N, bos_id);
        std::vector<float> zeros_pref(N * DM, 0.0f);
        std::vector<float> prefix0(N * DM), prefix1(N * DM);
        for (size_t i = 0; i < N; ++i) {
            const size_t base = i * 2 * DM;
            std::copy(so.prefix.begin() + base,
                      so.prefix.begin() + base + DM, prefix0.begin() + i * DM);
            std::copy(so.prefix.begin() + base + DM,
                      so.prefix.begin() + base + 2 * DM,
                      prefix1.begin() + i * DM);
        }

        // pos=0: dummy past [P=1], past_valid=false
        std::vector<float> zero_past(L_dec * N * H * 1 * D, 0.0f);
        std::vector<uint8_t> valid0 = {0};
        std::vector<uint8_t> valid1 = {1};
        DecOut r0 = decoder_step(zeros_tok, prefix0, true, 0, zero_past,
                                 zero_past, 1, valid0, so.cross_k, so.cross_v,
                                 so.mem_mask, N, W);
        size_t P0 = static_cast<size_t>(r0.step_k_shape.at(3));
        size_t P1a = static_cast<size_t>(r0.step_v_shape.at(3));
        if (P0 != 1 || P1a != 1)
            throw std::runtime_error("unexpected step_k/step_v shape at pos=0");

        // pos=1: past = k0/v0, past_valid=true
        DecOut r1 = decoder_step(zeros_tok, prefix1, true, 1, r0.step_k,
                                 r0.step_v, static_cast<int64_t>(P0), valid1,
                                 so.cross_k, so.cross_v, so.mem_mask, N, W);
        size_t P1 = static_cast<size_t>(r1.step_k_shape.at(3));
        if (P1 != 1) throw std::runtime_error("unexpected step_k shape at pos=1");
        std::vector<float> pk = concat_kv(r0.step_k, r1.step_k, L_dec, N, H, P0,
                                          P1, D);
        std::vector<float> pv = concat_kv(r0.step_v, r1.step_v, L_dec, N, H, P0,
                                          P1, D);
        size_t Pcur = P0 + P1;

        // pos=2: BOS token, no prefix, past_valid = [true, true]
        std::vector<uint8_t> valid2(Pcur, 1);
        DecOut r2 = decoder_step(bos_tok, zeros_pref, false, 2, pk, pv,
                                 static_cast<int64_t>(Pcur), valid2, so.cross_k,
                                 so.cross_v, so.mem_mask, N, W);
        size_t P2 = static_cast<size_t>(r2.step_k_shape.at(3));
        pk = concat_kv(pk, r2.step_k, L_dec, N, H, Pcur, P2, D);
        pv = concat_kv(pv, r2.step_v, L_dec, N, H, Pcur, P2, D);
        Pcur += P2;
        std::vector<float> logits = std::move(r2.logits);

        std::vector<size_t> active(N);
        for (size_t i = 0; i < N; ++i) active[i] = i;
        std::vector<std::vector<int64_t>> outs(N);
        std::vector<int> max_lens(N);
        for (size_t i = 0; i < N; ++i) {
            long long span_tokens = se[i] - ss[i];
            long long ml = std::min<long long>(16LL * span_tokens + 32LL,
                                               max_decode);
            max_lens[i] = static_cast<int>(std::max<long long>(0, ml));
        }
        int64_t pos = 3;
        int t = 0;
        const size_t vocab = static_cast<size_t>(vocab_size);
        std::vector<float> cross_k = so.cross_k;
        std::vector<float> cross_v = so.cross_v;
        std::vector<uint8_t> mem_mask = so.mem_mask;

        while (!active.empty()) {
            const size_t curN = active.size();
            std::vector<size_t> keep;
            std::vector<int64_t> next_toks;
            if (logits.size() < curN * vocab)
                throw std::runtime_error("logits too small during decode");
            for (size_t j = 0; j < curN; ++j) {
                size_t n_idx = active[j];
                int64_t tk = eos_id;
                if (t < max_lens[n_idx]) {
                    const float* row = logits.data() + j * vocab;
                    int64_t best = 0;
                    float best_v = -std::numeric_limits<float>::infinity();
                    for (size_t v = 0; v < vocab; ++v) {
                        if (row[v] > best_v) {
                            best_v = row[v];
                            best = static_cast<int64_t>(v);
                        }
                    }
                    tk = best;
                }
                if (tk == eos_id) continue;
                outs[n_idx].push_back(tk);
                keep.push_back(j);
                next_toks.push_back(tk);
            }
            if (keep.empty()) break;

            if (keep.size() < curN) {
                size_t newN = keep.size();
                pk = filter_kv(pk, L_dec, curN, H, Pcur, D, keep, newN);
                pv = filter_kv(pv, L_dec, curN, H, Pcur, D, keep, newN);
                cross_k = filter_kv(cross_k, L_dec, curN, H, W, D, keep, newN);
                cross_v = filter_kv(cross_v, L_dec, curN, H, W, D, keep, newN);
                mem_mask = filter_mask(mem_mask, curN, W, keep, newN);
                std::vector<size_t> new_active;
                new_active.reserve(newN);
                for (size_t j : keep) new_active.push_back(active[j]);
                active.swap(new_active);
            }
            const size_t newN = active.size();
            std::vector<float> zpref(newN * DM, 0.0f);
            std::vector<uint8_t> pvalid(Pcur, 1);
            DecOut rn = decoder_step(next_toks, zpref, false, pos, pk, pv,
                                     static_cast<int64_t>(Pcur), pvalid,
                                     cross_k, cross_v, mem_mask, newN, W);
            size_t Pn = static_cast<size_t>(rn.step_k_shape.at(3));
            size_t Pvn = static_cast<size_t>(rn.step_v_shape.at(3));
            if (Pn != Pvn)
                throw std::runtime_error("step_k/step_v length differs");
            pk = concat_kv(pk, rn.step_k, L_dec, newN, H, Pcur, Pn, D);
            pv = concat_kv(pv, rn.step_v, L_dec, newN, H, Pcur, Pvn, D);
            Pcur += Pn;
            logits = std::move(rn.logits);
            ++pos;
            ++t;
        }

        for (size_t i = 0; i < N; ++i) norms[i] = decode_ids(outs[i]);
        return norms;
    }

    AnalyzeResult analyze(const std::string& text) {
        AnalyzeResult result;
        if (text.empty()) {
            result.output.clear();
            return result;
        }
        CpText ct = decode_text(text);
        std::vector<Window> wins = plan_windows(ct);
        std::vector<ModelSpan> found;

        for (const auto& w : wins) {
            const size_t wb = ct.bpos[w.start], we = ct.bpos[w.end];
            std::string chunk = text.substr(wb, we - wb);
            Encoded enc = encode_text(chunk);
            if (enc.ids.empty()) continue;
            const size_t L = enc.ids.size();
            std::vector<float> hidden, emissions;
            run_encoder(enc.ids, &hidden, &emissions);
            if (emissions.size() < L * kCrfStates)
                throw std::runtime_error("encoder returned short emissions");
            std::vector<int> path = viterbi(emissions.data(), L);
            auto spans_tok = spans_from_tags(path);
            if (spans_tok.empty()) continue;

            const size_t chunk_cps = enc.bpos.size() - 1;
            std::vector<int64_t> sb, ss, se;
            struct Meta {
                size_t start_byte, end_byte;
            };
            std::vector<Meta> meta;
            for (auto [ts, te] : spans_tok) {
                if (ts >= enc.offs.size() || te == 0 || te > enc.offs.size())
                    continue;
                size_t cs_cp = static_cast<size_t>(enc.offs[ts]);
                size_t ce_cp =
                    std::min(static_cast<size_t>(enc.offs[te - 1]) + 1, chunk_cps);
                size_t global_cs_cp = w.start + cs_cp;
                if (global_cs_cp < w.core_lo || global_cs_cp >= w.core_hi)
                    continue;
                size_t global_ce_cp = w.start + ce_cp;
                if (global_ce_cp > ct.bpos.size() - 1) global_ce_cp = ct.cps.size();
                size_t cs_byte = ct.bpos[global_cs_cp];
                size_t ce_byte = ct.bpos[global_ce_cp];
                sb.push_back(0);
                ss.push_back(static_cast<int64_t>(ts));
                se.push_back(static_cast<int64_t>(te));
                meta.push_back({cs_byte, ce_byte});
            }
            if (sb.empty()) continue;
            const size_t N = sb.size();
            size_t win_w = 0;
            for (size_t i = 0; i < N; ++i) {
                size_t s = static_cast<size_t>(ss[i]);
                size_t e = static_cast<size_t>(se[i]);
                size_t lo = s > static_cast<size_t>(ctx) ? s - static_cast<size_t>(ctx) : 0;
                size_t hi = std::min(L, e + static_cast<size_t>(ctx));
                if (hi > lo) win_w = std::max(win_w, hi - lo);
            }
            SpansOut so = run_spans(hidden, L, sb, ss, se, win_w);
            std::vector<std::string> norms = decode_window(so, ss, se);
            for (size_t i = 0; i < N; ++i)
                found.push_back({meta[i].start_byte, meta[i].end_byte,
                                 std::move(norms[i]), so.cls_ids[i],
                                 so.mode_ids[i]});
        }

        std::sort(found.begin(), found.end(), [](const ModelSpan& a, const ModelSpan& b) {
            if (a.start != b.start) return a.start < b.start;
            return a.end < b.end;
        });
        std::vector<ModelSpan> merged;
        for (auto& s : found) {
            if (!merged.empty() && s.start < merged.back().end) continue;
            merged.push_back(std::move(s));
        }
        std::string out;
        out.reserve(text.size());
        size_t pos = 0;
        for (const auto& s : merged) {
            if (s.start > pos) out.append(text, pos, s.start - pos);
            out += s.norm;
            pos = s.end;
        }
        if (pos < text.size()) out.append(text, pos, text.size() - pos);
        result.output = std::move(out);
        result.spans = std::move(merged);
        return result;
    }

    std::string verbalize_raw_text(const std::string& text) {
        if (text.empty()) return text;
        std::string plain;
        std::vector<size_t> omap;
        strip_stress_with_map(text, &plain, &omap);

        AnalyzeResult ar = analyze(plain);
        std::string out = text;
        for (size_t i = ar.spans.size(); i-- > 0;) {
            const auto& sp = ar.spans[i];
            if (sp.start >= sp.end) continue;
            size_t os = omap[sp.start];
            size_t oe = omap[sp.end];
            out.replace(os, oe - os, sp.norm);
        }
        return out;
    }

    std::string verbalize_text(const std::string& text) {
        if (!needs_normalization(text)) return text;
        std::string bare;
        if (spell_bare_digits(text, &bare)) return bare;

        // Прибрати U+0301 перед моделлю; запам'ятати відповідність байтових
        // зсувів plain -> original.
        std::string plain;
        std::vector<size_t> omap;
        strip_stress_with_map(text, &plain, &omap);

        std::vector<RawPatch> det_patches = deterministic_spans(plain);

        // Проганяємо ВЕСЬ рядок через модель (без розрізання на gaps), щоб
        // зберегти повний контекст ctx=48 для сусідніх спанів (-10 °C,
        // CO₂ вдень 🌱., IBAN, картки тощо). Захист LATIN/EMAIL/URL для
        // downstream english_translit виконується за класом `cls` із spans.onnx.
        AnalyzeResult ar;
        try {
            ar = analyze(plain);
        } catch (const std::exception& e) {
            std::fprintf(stderr,
                         "[verbalizer-lil] analyze failed: %s; keeping original\n",
                         e.what());
        }

        std::vector<RawPatch> patches = det_patches;
        for (auto& sp : ar.spans) {
            if (sp.start >= sp.end) continue;

            // Детерміновані патчі (дати/роки/16-значні картки) мають пріоритет.
            bool overlaps_det = false;
            for (const auto& dp : det_patches) {
                if (sp.start < dp.end && dp.start < sp.end) {
                    overlaps_det = true;
                    break;
                }
            }
            if (overlaps_det) continue;

            const std::string raw = plain.substr(sp.start, sp.end - sp.start);
            bool skip_protected = false;
            if (cls_email_id >= 0 && sp.cls_id == cls_email_id) {
                skip_protected = true;
            } else if (cls_url_id >= 0 && sp.cls_id == cls_url_id) {
                skip_protected = !has_ascii_digits(raw) && !has_sub_or_super(raw);
            } else if (cls_latin_id >= 0 && sp.cls_id == cls_latin_id) {
                skip_protected =
                    !has_sub_or_super(raw) &&
                    (!has_ascii_digits(raw) || re_search(re_email_url(), raw));
            } else if (cls_roman_id >= 0 && sp.cls_id == cls_roman_id) {
                skip_protected = true;
            } else if (cls_abbr_id >= 0 && sp.cls_id == cls_abbr_id &&
                       re_search(re_initials(), raw)) {
                skip_protected = true;
            }
            if (skip_protected) continue;

            const bool is_drop_delete =
                (mode_drop_delete_id >= 0 && sp.mode_id == mode_drop_delete_id) ||
                (cls_emoji_id >= 0 && sp.cls_id == cls_emoji_id);

            if (sp.norm.empty()) {
                if (!is_drop_delete) continue;
                patches.push_back({sp.start, sp.end, ""});
                continue;
            }

            std::string norm = postfix(sp.norm);
            if (norm.empty()) {
                if (!is_drop_delete) continue;
                patches.push_back({sp.start, sp.end, ""});
                continue;
            }

            if (at_sentence_start(plain, sp.start)) {
                DecodedCp fd = decode_cp(norm.data(), norm.size());
                if (cp_is_alpha(fd.cp) && cp_is_lower(fd.cp))
                    norm = upper_first_utf8(norm);
            }
            patches.push_back({sp.start, sp.end, std::move(norm)});
        }

        // Відсортуємо й застосуємо справа наліво (як splice у Python).
        std::sort(patches.begin(), patches.end(), [](const RawPatch& a, const RawPatch& b) {
            if (a.start != b.start) return a.start < b.start;
            return a.end < b.end;
        });
        std::vector<RawPatch> clean;
        for (auto& p : patches) {
            if (!clean.empty() && p.start < clean.back().end) continue;
            if (p.start >= p.end) continue;
            clean.push_back(std::move(p));
        }
        std::string out = text;
        for (size_t i = clean.size(); i-- > 0;) {
            const auto& p = clean[i];
            size_t os = omap[p.start];
            size_t oe = omap[p.end];
            out.replace(os, oe - os, p.norm);
        }
        return out;
    }
};

LilNormalizerVerbalizer::LilNormalizerVerbalizer(const std::string& model_dir)
    : impl_(new Impl()) {
    if (!impl_->init(model_dir)) {
        std::fprintf(stderr, "[verbalizer-lil] init failed: %s\n",
                     impl_->last_error.c_str());
    }
}

LilNormalizerVerbalizer::~LilNormalizerVerbalizer() = default;

bool LilNormalizerVerbalizer::ready() const { return impl_ && impl_->ok; }

std::string LilNormalizerVerbalizer::verbalize(const std::string& text) {
    if (!ready()) return text;
    try {
        return impl_->verbalize_text(text);
    } catch (const std::exception& e) {
        std::fprintf(stderr,
                     "[verbalizer-lil] verbalize failed: %s; keeping original\n",
                     e.what());
        return text;
    }
}

std::string LilNormalizerVerbalizer::verbalize_raw(const std::string& text) {
    if (!ready()) return text;
    try {
        return impl_->verbalize_raw_text(text);
    } catch (const std::exception& e) {
        std::fprintf(stderr,
                     "[verbalizer-lil] verbalize_raw failed: %s; keeping original\n",
                     e.what());
        return text;
    }
}

std::unique_ptr<LilNormalizerVerbalizer> make_lil_verbalizer(
    const std::string& model_dir) {
    if (model_dir.empty()) return nullptr;
    auto v = std::make_unique<LilNormalizerVerbalizer>(model_dir);
    if (!v->ready()) return nullptr;
    return v;
}

}  // namespace holos
