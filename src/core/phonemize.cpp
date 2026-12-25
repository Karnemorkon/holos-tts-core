#include "phonemize.h"

#include "core/accentor.h"
#include "core/ipa_uk.h"
#include "core/lilstressor.h"
#include "core/text_prep.h"

#include <cstdlib>
#include <filesystem>
#include <unordered_set>

namespace holos {
namespace {

// Розмір UTF-8 codepoint, що починається з байта `c` (1..4).
size_t cp_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    return 4;
}

// Декодує codepoint, що починається в s[i]; зсуває i на його кінець.
uint32_t decode_cp(std::string_view s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp; size_t n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
    else { cp = c & 0x07; n = 4; }
    for (size_t k = 1; k < n && i + k < s.size(); k++)
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += n;
    return cp;
}

// Слово: українські кириличні літери + апострофи (ʼ, ’, ') + комбінуючий
// наголос U+0301 (ручний '+' у тексті — слово з наголосом не розривається).
bool is_word_cp(uint32_t cp) {
    return (cp >= 0x0400 && cp <= 0x04FF) || cp == 0x02BC || cp == 0x2019 ||
           cp == '\'' || cp == 0x0301;
}

// Голосний звук, на який взагалі може впасти наголос: а е є и і ї о у ю я
// (верхній і нижній регістр).
bool is_vowel_cp(uint32_t cp) {
    switch (cp) {
        case 0x0430: case 0x0435: case 0x0454: case 0x0438: case 0x0456:
        case 0x0457: case 0x043E: case 0x0443: case 0x044E: case 0x044F:
        case 0x0410: case 0x0415: case 0x0404: case 0x0418: case 0x0406:
        case 0x0407: case 0x041E: case 0x0423: case 0x042E: case 0x042F:
            return true;
        default:
            return false;
    }
}

bool has_vowel(std::string_view word) {
    size_t i = 0;
    while (i < word.size()) {
        size_t j = i;
        if (is_vowel_cp(decode_cp(word, j))) return true;
        i = j;
    }
    return false;
}

// Авторський accentor приймає токен лише якщо його ПЕРШИЙ символ входить у
// WORD_MATCH_RULES: [а-яА-ЯіїІЇ'’`]. Через це слова, що починаються з є/ґ
// (Європа, ґанок), у Python взагалі не отримують neural-наголосу. Повторюємо,
// щоб не гіршати за автора: для таких слів лишається тільки словник.
bool accentor_accepts(std::string_view word) {
    if (word.empty() || !has_vowel(word)) return false;
    size_t i = 0;
    uint32_t cp = decode_cp(word, i);
    if (cp >= 0x0430 && cp <= 0x044F) return true;      // а-я
    if (cp >= 0x0410 && cp <= 0x042F) return true;      // А-Я
    return cp == 0x0456 || cp == 0x0406 ||             // і І
           cp == 0x0457 || cp == 0x0407 ||             // ї Ї
           cp == '\'' || cp == 0x2019 || cp == 0x02BC; // апострофи
}

// Codepoint-позиція першого U+0301 у слові; -1 якщо наголосу немає.
int acute_position(std::string_view s) {
    size_t i = 0;
    int cp_index = 0;
    while (i < s.size()) {
        if (decode_cp(s, i) == 0x0301) return cp_index;
        ++cp_index;
    }
    return -1;
}

} // namespace

// Шлях до словника користувача: HOLOS_STRESS_USER (явно) або stress_user.txt
// поряд зі stress.trie (каталог моделей). Файл опційний — якщо його немає,
// використовується лише основний словник.
std::string default_user_stress_path(const std::string& trie_path) {
    if (const char* v = std::getenv("HOLOS_STRESS_USER"); v && *v) return v;
    size_t pos = trie_path.find_last_of("/\\");
    std::string dir = (pos == std::string::npos) ? std::string(".") : trie_path.substr(0, pos);
    return dir + "/stress_user.txt";
}

// Словниковий + neural наголос. У контекстному режимі (lilstressor): ручний
// наголос > словник користувача > контекстна модель > legacy accentor > trie.
// У legacy-режимі зберігаємо стару поведінку dict.accent_positions (включно з
// «unconstrained» вибором для омонімів).
std::string stress_word(const StressDictionary& dict, const Accentor* accentor,
                        int context_cp, bool context_mode, std::string_view word) {
    // Наголос уже задано у тексті (ручний '+' -> U+0301) — слово не перестресовуємо.
    if (word.find("\u0301") != std::string_view::npos) return std::string(word);

    if (context_mode) {
        // Контекстна модель lilstressor точніша за статичний trie навіть для
        // «однозначних» записів (історичні/термінологічні варіанти залежать від
        // речення). Пріоритет: ручний наголос > stress_user.txt > lilstressor >
        // legacy accentor > статичний trie.
        if (auto u = dict.user_stress(word); u && !u->empty())
            return dict.stress_at(word, *u);
        if (context_cp >= 0) return dict.stress_at(word, {context_cp});
    } else {
        const std::vector<int> chosen = dict.accent_positions(word);
        if (!chosen.empty()) return dict.stress_at(word, chosen);
    }

    const auto variants = dict.accent_variants(word);

    // Слова без голосних (в, з, й, є) не мають наголосу: accentor у Python їх
    // пропускає (WORD_MATCH_RULES вимагає голосний), інакше він ставить
    // наголос у довільне місце ("в́"). accentor_accepts повторює й решту
    // обмежень авторського токенайзера (перший символ, є/ґ-ініціальні слова).
    std::string neural;
    int neural_pos = -1;
    if (accentor && accentor->loaded() && accentor_accepts(word)) {
        neural = accentor->stress(word);
        neural_pos = acute_position(neural);
    }
    if (variants.empty()) // OOV: довіряємо neural
        return neural_pos >= 0 ? neural : std::string(word);

    // Омонім: accentor часто вгадує потрібне читання, але іноді ставить
    // наголос на склад, якого немає в жодному словниковому записі. Приймаємо
    // його лише тоді, коли позиція валідна; інакше — перший запис словника.
    if (neural_pos >= 0) {
        for (const auto& v : variants)
            for (int a : v)
                if (a == neural_pos) return neural;
    }
    return dict.stress_at(word, variants.front());
}

std::string stress_word(const StressDictionary& dict, const Accentor* accentor,
                        std::string_view word) {
    return stress_word(dict, accentor, -1, false, word);
}

namespace {
// Збирає байтові зміщення голосних із контекстної моделі та відображає їх у
// codepoint-індекси всередині кожного слова вихідного тексту.
std::vector<int> context_stress_positions(const LilStressor* lil, std::string_view text) {
    // Модель навчена на «чистій» поверхні без U+0301, тому прибираємо ручні
    // наголоси перед інференсом і зберігаємо відображення байтів назад у text.
    std::string plain;
    std::vector<size_t> orig_to_plain(text.size(), static_cast<size_t>(-1));
    plain.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        size_t start = i;
        uint32_t cp = decode_cp(text, i);
        if (cp != 0x0301) {
            size_t plain_off = plain.size();
            plain.append(text, start, i - start);
            for (size_t k = start; k < i; ++k) orig_to_plain[k] = plain_off;
        }
    }
    std::unordered_set<size_t> predicted;
    for (size_t off : lil->stress_offsets(plain))
        if (off < plain.size()) predicted.insert(off);

    std::vector<int> positions; // -1 для слова без предикції моделі
    i = 0;
    while (i < text.size()) {
        size_t j = i;
        uint32_t cp = decode_cp(text, j);
        if (!is_word_cp(cp)) { i = j; continue; }
        size_t start = i;
        while (i < text.size()) {
            size_t k = i;
            if (!is_word_cp(decode_cp(text, k))) break;
            i = k;
        }
        int pred = -1;
        int cp_idx = 0;
        size_t k = start;
        while (k < i) {
            size_t byte_start = k;
            decode_cp(text, k);
            if (pred < 0 && orig_to_plain[byte_start] != static_cast<size_t>(-1) &&
                predicted.count(orig_to_plain[byte_start]))
                pred = cp_idx;
            ++cp_idx;
        }
        // Позиція вставки U+0301 (індекс codepoint ПІСЛЯ голосного), як у
        // stress.trie та acute_position(neural), а не індекс самого голосного.
        positions.push_back(pred < 0 ? -1 : pred + 1);
    }
    return positions;
}
} // namespace

// Наголос у тексті: ручний > stress_user.txt > контекстна модель lilstressor >
// legacy accentor + trie (або лише trie + accentor без lilstressor).
// Той самий шлях для Phonemizer::phonemize, CLI stress та stress-dump.
std::string stress_text(const StressDictionary& dict, const Accentor* accentor,
                        const LilStressor* lil, std::string_view text) {
    const bool context_mode = lil && lil->loaded() && !text.empty();
    std::vector<int> context;
    if (context_mode)
        context = context_stress_positions(lil, text);

    std::string out; out.reserve(text.size() + 16);
    size_t i = 0, n = text.size(), word_idx = 0;
    while (i < n) {
        size_t j = i;
        uint32_t cp = decode_cp(text, j); // j = кінець цього codepoint
        if (is_word_cp(cp)) {
            size_t start = i;
            while (i < n) {
                size_t k = i;
                uint32_t c2 = decode_cp(text, k);
                if (!is_word_cp(c2)) break;
                i = k;
            }
            int pred = (word_idx < context.size()) ? context[word_idx] : -1;
            ++word_idx;
            out += stress_word(dict, accentor, pred, context_mode,
                               text.substr(start, i - start));
        } else {
            out.append(text, i, j - i);
            i = j;
        }
    }
    return out;
}

std::string stress_text(const StressDictionary& dict, const Accentor* accentor,
                        std::string_view text) {
    return stress_text(dict, accentor, nullptr, text);
}

Phonemizer::Phonemizer(const std::string& stress_trie_path, const std::string& accentor_onnx,
                       const std::string& lilstressor_onnx)
    : dict_(stress_trie_path, default_user_stress_path(stress_trie_path)) {
    if (!accentor_onnx.empty()) {
        try {
            accentor_ = std::make_unique<Accentor>(accentor_onnx);
        } catch (...) {
            // accentor опційний — працюємо без нього
            accentor_.reset();
        }
    }
    std::string lil_path = lilstressor_onnx;
    if (lil_path == "off" || lil_path == "legacy") {
        lil_path.clear();
    } else if (lil_path.empty()) {
        size_t slash = stress_trie_path.find_last_of("/\\");
        std::string dir = (slash == std::string::npos) ? std::string(".") : stress_trie_path.substr(0, slash);
        lil_path = resolve_lilstressor(dir);
    } else {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(lil_path, ec)) lil_path.clear();
    }
    if (!lil_path.empty()) {
        try {
            lil_ = std::make_unique<LilStressor>(lil_path);
        } catch (...) {
            // lilstressor опційний — працюємо зі словником + legacy accentor
            lil_.reset();
        }
    }
}

Phonemizer::~Phonemizer() = default;

bool Phonemizer::lilstressor_loaded() const { return lil_ && lil_->loaded(); }

size_t Phonemizer::user_stress_size() const { return dict_.user_size(); }

void Phonemizer::reload_user_stress() { dict_.reload_user(); }

const std::string& Phonemizer::user_stress_path() const { return dict_.user_path(); }

std::vector<std::string> Phonemizer::phonemize(const std::string& text, bool raw_stress) const {
    std::vector<std::string> result;
    // Розбиття ПО РЕЧЕННЯХ (group=false): частина = одне речення, між частинами
    // сервер додає паузу — речення не злипаються, пунктуація не ріжеться посеред тексту.
    for (const std::string& part : TextPrep::split_to_parts(text, false)) {
        std::string norm = TextPrep::normalize_part(part);
        if (norm.empty()) continue;
        std::string stressed = raw_stress ? norm : stress_text(dict_, accentor_.get(), lil_.get(), norm);
        std::string ph = ipa::transcribe(stressed);
        if (!ph.empty()) result.push_back(std::move(ph));
    }
    return result;
}

} // namespace holos
