#pragma once
#include <cstddef>
#include <string>
#include <string_view>

#include "core/utf8.h"

// Ліміти тексту рахуються в Unicode code points (не в байтах UTF-8):
// кирилиця — 2 байти/символ, тому старий std::string::size() давав ~25k
// замість 50k. max_chars == 0 означає «без ліміту».
namespace holos::text_limits {

inline constexpr size_t kMinTextChars = 10;

inline std::string_view trim_view(std::string_view s) {
    const size_t b = s.find_first_not_of(" \t\n\r\f\v");
    if (b == std::string_view::npos) return {};
    const size_t e = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(b, e - b + 1);
}

// Валідація одиночного тексту (WS, /v1/audio/speech, /api/synthesize).
inline bool validate_text(std::string_view t, size_t max_chars, std::string& err) {
    const std::string_view s = trim_view(t);
    const size_t chars = utf8::len(s);
    if (chars < kMinTextChars) {
        err = "Текст закороткий (мінімум 10 символів)";
        return false;
    }
    if (max_chars > 0 && chars > max_chars) {
        err = "Текст задовгий: " + std::to_string(chars) +
              " символів (максимум " + std::to_string(max_chars) + ")";
        return false;
    }
    return true;
}

// Сумарний ліміт для діалогу: додає code points кожного сегмента (після trim)
// до total_chars і перевіряє max_chars. Використовується і HTTP, і WS.
inline bool validate_dialogue_total(std::string_view segment_text, size_t& total_chars,
                                    size_t max_chars, std::string& err) {
    total_chars += utf8::len(trim_view(segment_text));
    if (max_chars > 0 && total_chars > max_chars) {
        err = "сумарний текст сегментів: " + std::to_string(total_chars) +
              " символів (максимум " + std::to_string(max_chars) + ")";
        return false;
    }
    return true;
}

} // namespace holos::text_limits
