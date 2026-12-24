#include "text_prep.h"
#include "pcre2_util.h"
#include "english_translit.h"

#include <utf8proc.h>

#include <cstdlib>
#include <string>

namespace holos {

namespace {

using util::re_sub;

// NFKC-нормалізація (парність з Python unicodedata.normalize('NFKC', ...)).
std::string nfkc(const std::string& s) {
    utf8proc_uint8_t* out = nullptr;
    utf8proc_ssize_t n = utf8proc_map(
        reinterpret_cast<const utf8proc_uint8_t*>(s.data()),
        static_cast<utf8proc_ssize_t>(s.size()), &out,
        static_cast<utf8proc_option_t>(UTF8PROC_NULLTERM | UTF8PROC_STABLE |
                                       UTF8PROC_COMPAT | UTF8PROC_COMPOSE));
    if (n < 0 || !out) return s;
    std::string r(reinterpret_cast<char*>(out), static_cast<size_t>(n));
    std::free(out);
    return r;
}

// Останній codepoint рядка як UTF-8 (для перевірки термінальної пунктуації).
std::string last_cp(const std::string& s) {
    if (s.empty()) return "";
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return s.substr(i);
}

// Голосна української (великий/маленький регістр) + латиниця — для перевірки
// місця позначки '+' у apply_stress_markup.
bool is_vowel_cp(uint32_t cp) {
    switch (cp) {
        case 0x0430: case 0x0435: case 0x0454: case 0x0438: case 0x0456:
        case 0x0457: case 0x043E: case 0x0443: case 0x044E: case 0x044F:
        case 0x0410: case 0x0415: case 0x0404: case 0x0418: case 0x0406:
        case 0x0407: case 0x041E: case 0x0423: case 0x042E: case 0x042F:
        case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
        case 'A': case 'E': case 'I': case 'O': case 'U': case 'Y':
            return true;
        default:
            return false;
    }
}

} // namespace

std::string TextPrep::collapse_newlines(std::string_view text) {
    std::string s(text);
    s = re_sub("(\\w+[^.,!:\\-])\\n", "$1. ", s);
    size_t p = 0;
    while ((p = s.find('\n', p)) != std::string::npos) { s.replace(p, 1, " "); ++p; }
    return s;
}

std::vector<std::string> TextPrep::split_to_parts(std::string_view text, bool group) {
    std::string t = collapse_newlines(text);
    std::vector<std::string> parts;
    // Розкладаємо на codepoints (Python лічить символи, не байти).
    std::vector<std::string> cps;
    for (size_t i = 0; i < t.size(); ) {
        unsigned char c = static_cast<unsigned char>(t[i]);
        size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        cps.push_back(t.substr(i, n));
        i += n;
    }
    std::string tail;
    int tail_cp = 0;
    size_t last = cps.empty() ? 0 : cps.size() - 1;
    for (size_t pos = 0; pos < cps.size(); ++pos) {
        const std::string& ch = cps[pos];
        tail += ch; ++tail_cp;
        bool is_break = (ch == "." || ch == "!" || ch == "?" || ch == ":");
        if (is_break && pos < last && cps[pos + 1] == " ") {
            if (group && tail_cp <= 100) continue;
            parts.push_back(tail);
            tail.clear(); tail_cp = 0;
        }
    }
    parts.push_back(tail);
    return parts;
}

std::string TextPrep::strip_wrappers(std::string_view text) {
    std::string s(text);
    s = re_sub("^\\s+", "", s);
    s = re_sub("\\s+$", "", s);
    s = re_sub("\"", "", s);
    return s;
}

std::string TextPrep::apply_stress_markup(std::string_view text) {
    std::string s(text);
    size_t p = 0;
    while ((p = s.find('+', p)) != std::string::npos) {
        // '+' після голосної (зам+ок) — ставимо наголос як є.
        size_t prev = p;
        if (prev > 0) {
            --prev;
            while (prev > 0 && (static_cast<unsigned char>(s[prev]) & 0xC0) == 0x80) --prev;
        }
        bool after_vowel = false;
        if (prev < p) {
            utf8proc_int32_t prev_cp = 0;
            utf8proc_ssize_t n = utf8proc_iterate(
                reinterpret_cast<const utf8proc_uint8_t*>(s.data()) + prev,
                static_cast<utf8proc_ssize_t>(p - prev), &prev_cp);
            after_vowel = n > 0 && is_vowel_cp(static_cast<uint32_t>(prev_cp));
        }
        if (after_vowel) {
            s.replace(p, 1, "\u0301");
            p += 2; // U+0301 = 2 байти
            continue;
        }
        // '+' перед голосною (к+ава) — переносимо наголос на наступну голосну;
        // якщо голосної немає — просто прибираємо '+' (раніше він ставив наголос
        // на приголосну, напр. «к+ава» -> «ќава»).
        s.erase(p, 1);
        size_t q = p, acute_at = std::string::npos;
        while (q < s.size()) {
            utf8proc_int32_t cp = 0;
            utf8proc_ssize_t n = utf8proc_iterate(
                reinterpret_cast<const utf8proc_uint8_t*>(s.data()) + q,
                static_cast<utf8proc_ssize_t>(s.size() - q), &cp);
            if (n <= 0) { ++q; continue; }
            if (is_vowel_cp(static_cast<uint32_t>(cp))) { acute_at = q + n; break; }
            q += n;
        }
        if (acute_at != std::string::npos) {
            s.insert(acute_at, "\u0301");
            p = acute_at + 2;
        }
    }
    return nfkc(s);
}

std::string TextPrep::standardize_dashes(std::string_view text) {
    const std::string dash_class =
        "[\u1806\u2010\u2011\u2012\u2013\u2014\u2015\u207B\u208B\u2212\u2E3A\u2E3B]";
    return re_sub(dash_class, "-", std::string(text));
}

std::string TextPrep::ensure_terminal_punct(std::string text) {
    if (text.empty()) return text;
    std::string last = last_cp(text);
    if (last != "." && last != "!" && last != "?" && last != ":" && last != "-")
        text += ".";
    return text;
}

std::string TextPrep::normalize_part(std::string_view part) {
    std::string s = strip_wrappers(part);
    s = transliterate_english(s);
    if (s.empty()) return "";
    s = apply_stress_markup(s);
    s = standardize_dashes(s);
    s = ensure_terminal_punct(s);
    size_t p = 0;
    while ((p = s.find(" - ", p)) != std::string::npos) { s.replace(p, 3, ": "); p += 2; }
    return s;
}


std::string TextPrep::transliterate_english(std::string_view text) {
    return transliterate_english_text(text);
}

} // namespace holos


