#include "core/lilstressor.h"
#include "core/ort_path.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace holos {

namespace {

constexpr const char* kAcute = "\u0301";
constexpr int kMaxWordChars = 32;
constexpr int kMaxNgramsPerWord = 48;
constexpr int kWordBuckets = 65536;
constexpr int kNgramBuckets = 65536;
constexpr int kMaxSeqWords = 180;
constexpr int kPadId = 0;
constexpr int kUnkId = 3;
constexpr int kByteOffset = 4;
constexpr int kCharOffset = 260;

// lilstressor/vocab.py: UK_LOWER + UK_UPPER + EXTRA_CHARS (166 унікальних символів).
constexpr const char* kCharList =
    "абвгґдеєжзиіїйклмнопрстуфхцчшщьюя"
    "АБВГҐДЕЄЖЗИІЇЙКЛМНОПРСТУФХЦЧШЩЬЮЯ"
    " 0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
    ".,!?;:—–-()«»\"'№%+/\\@#$&*=[]{}<>~^_|…";
constexpr const char* kUkLower = "абвгґдеєжзиіїйклмнопрстуфхцчшщьюя";
constexpr const char* kVowels = "аеєиіїоуюяАЕЄИІЇОУЮЯ";
constexpr const char* kApos = "'’ʼ`´‘ʹ′";

size_t cp_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    return 4;
}

uint32_t decode_cp(std::string_view s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp;
    size_t n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
    else { cp = c & 0x07; n = 4; }
    for (size_t k = 1; k < n && i + k < s.size(); ++k)
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += n;
    return cp;
}

void encode_cp(uint32_t cp, std::string& out) {
    if (cp < 0x80) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

template <typename Fn>
void for_each_cp(std::string_view s, Fn&& fn) {
    size_t i = 0;
    while (i < s.size()) {
        size_t start = i;
        uint32_t cp = decode_cp(s, i);
        fn(cp, start, i - start);
    }
}

std::unordered_set<uint32_t> cp_set(const char* s) {
    std::unordered_set<uint32_t> out;
    for_each_cp(s, [&](uint32_t cp, size_t, size_t) { out.insert(cp); });
    return out;
}

const std::unordered_set<uint32_t>& uk_letters() {
    static const auto s = cp_set(kUkLower);
    return s;
}
const std::unordered_set<uint32_t>& vowels() {
    static const auto s = cp_set(kVowels);
    return s;
}
const std::unordered_set<uint32_t>& apos_chars() {
    static const auto s = cp_set(kApos);
    return s;
}

const std::unordered_map<uint32_t, int>& char_to_id() {
    static const auto m = [] {
        std::unordered_map<uint32_t, int> out;
        int idx = 0;
        for_each_cp(kCharList, [&](uint32_t cp, size_t, size_t) {
            if (!out.count(cp)) out.emplace(cp, kCharOffset + idx++);
        });
        return out;
    }();
    return m;
}

uint32_t utf8_lower_cp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 0x20;
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;
    if (cp >= 0x0400 && cp <= 0x040F) return cp + 0x50;
    if (cp == 0x0490) return 0x0491;
    return cp;
}

bool is_upper_cp(uint32_t cp) {
    return (cp >= 'A' && cp <= 'Z') || (cp >= 0x0410 && cp <= 0x042F) ||
           (cp >= 0x0400 && cp <= 0x040F) || cp == 0x0490;
}

bool is_uk_letter_cp(uint32_t cp) {
    // uk_letters() містить нижній регістр; utf8_lower_cp зводить А-Я/Є/І/Ї/Ґ до нього.
    return uk_letters().count(utf8_lower_cp(cp)) > 0;
}

bool is_space_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v' ||
           cp == 0x00A0 || cp == 0x202F || cp == 0x3000 || cp == 0x2009;
}

bool is_alnum_cp(uint32_t cp) {
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z'))
        return true;
    if (cp >= 0x0400 && cp <= 0x04FF) return true; // кирилиця (включно з українською)
    return false;
}

int encode_char_cp(uint32_t cp) {
    if (apos_chars().count(cp)) cp = '\'';
    auto it = char_to_id().find(cp);
    if (it != char_to_id().end()) return it->second;
    std::string bytes;
    encode_cp(cp, bytes);
    return bytes.empty() ? kUnkId : kByteOffset + static_cast<unsigned char>(bytes[0]);
}

std::string canonical_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for_each_cp(s, [&](uint32_t cp, size_t, size_t) {
        if (apos_chars().count(cp)) cp = '\'';
        else cp = utf8_lower_cp(cp);
        encode_cp(cp, out);
    });
    return out;
}

uint32_t fnv1a_32(std::string_view s) {
    uint32_t h = 0x811C9DC5u;
    for (unsigned char b : s) {
        h ^= b;
        h *= 0x01000193u;
    }
    return h;
}

int hash_word_id(std::string_view surface, int buckets) {
    std::string s = "<" + canonical_lower(surface) + ">";
    if (s.size() == 2) return 0;
    return 1 + static_cast<int>(fnv1a_32(s) % static_cast<uint32_t>(buckets - 1));
}

std::vector<int> hash_ngram_ids(std::string_view surface, int buckets) {
    std::string norm = "<" + canonical_lower(surface) + ">";
    // Python ріже n-грами за КОДПОІНТАМИ (str), не за байтами UTF-8.
    std::vector<size_t> offs;
    offs.reserve(norm.size() / 2 + 2);
    size_t i = 0;
    while (i < norm.size()) {
        offs.push_back(i);
        i += cp_len(static_cast<unsigned char>(norm[i]));
    }
    offs.push_back(norm.size());
    const int L = static_cast<int>(offs.size()) - 1;
    std::vector<int> ids;
    for (int n = 3; n <= 5 && ids.size() < kMaxNgramsPerWord; ++n) {
        if (L < n) continue;
        for (int k = 0; k + n <= L && ids.size() < kMaxNgramsPerWord; ++k) {
            std::string_view gram(norm.data() + offs[k], offs[k + n] - offs[k]);
            ids.push_back(1 + static_cast<int>(
                fnv1a_32(gram) % static_cast<uint32_t>(buckets - 1)));
        }
    }
    if (ids.empty())
        ids.push_back(1 + static_cast<int>(fnv1a_32(norm) % static_cast<uint32_t>(buckets - 1)));
    return ids;
}

struct Token {
    size_t start = 0, end = 0; // байтові зміщення у вихідному text
    std::string surface;
    bool is_uk = false;
    std::vector<int> vowel_indices; // codepoint-індекси всередині surface
    bool hyphen_adjacent = false;
};

std::vector<Token> tokenize_text(std::string_view text) {
    std::vector<Token> tokens;
    size_t i = 0, n = text.size();
    while (i < n) {
        size_t start = i;
        uint32_t cp = decode_cp(text, i);
        if (is_space_cp(cp)) continue;
        if (is_uk_letter_cp(cp)) {
            while (i < n) {
                size_t k = i;
                uint32_t c = decode_cp(text, k);
                if (is_uk_letter_cp(c)) { i = k; continue; }
                if (apos_chars().count(c) && k < n) {
                    size_t m = k;
                    uint32_t next = decode_cp(text, m);
                    if (is_uk_letter_cp(next)) { i = m; continue; }
                }
                break;
            }
            std::string surf(text.substr(start, i - start));
            std::vector<int> vi;
            int cp_idx = 0;
            for_each_cp(surf, [&](uint32_t c, size_t, size_t) {
                if (vowels().count(c)) vi.push_back(cp_idx);
                ++cp_idx;
            });
            tokens.push_back(Token{start, i, std::move(surf), true, std::move(vi), false});
        } else {
            if (is_alnum_cp(cp)) {
                while (i < n) {
                    size_t k = i;
                    uint32_t c = decode_cp(text, k);
                    if (k < n && is_alnum_cp(c) && !is_uk_letter_cp(c)) i = k;
                    else break;
                }
            } else {
                i = start + cp_len(static_cast<unsigned char>(text[start]));
            }
            tokens.push_back(Token{start, i, std::string(text.substr(start, i - start)), false, {}, false});
        }
    }
    for (size_t idx = 0; idx < tokens.size(); ++idx) {
        if (!tokens[idx].is_uk) continue;
        bool left = idx > 0 && !tokens[idx - 1].is_uk && tokens[idx - 1].surface == "-" &&
                    tokens[idx - 1].end == tokens[idx].start;
        bool right = idx + 1 < tokens.size() && !tokens[idx + 1].is_uk &&
                     tokens[idx + 1].surface == "-" && tokens[idx].end == tokens[idx + 1].start;
        tokens[idx].hyphen_adjacent = left || right;
    }
    return tokens;
}

std::vector<std::pair<size_t, size_t>> chunk_tokens(const std::vector<Token>& tokens) {
    std::vector<std::pair<size_t, size_t>> chunks;
    size_t start = 0, n = tokens.size();
    while (start < n) {
        size_t end = std::min(start + static_cast<size_t>(kMaxSeqWords), n);
        if (end < n) {
            size_t split = start;
            for (size_t j = end; j > start + kMaxSeqWords / 2; --j) {
                if (!tokens[j - 1].is_uk &&
                    (tokens[j - 1].surface == "." || tokens[j - 1].surface == "!" ||
                     tokens[j - 1].surface == "?" || tokens[j - 1].surface == ";")) {
                    split = j;
                    break;
                }
            }
            if (split > start) end = split;
        }
        chunks.emplace_back(start, end);
        start = end;
    }
    return chunks;
}

static_assert(sizeof(bool) == 1, "ONNX bool tensor requires 1-byte bool");

} // namespace

struct LilStressor::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "lilstressor"};
    Ort::SessionOptions opts;
    std::unique_ptr<Ort::Session> session;
    Ort::AllocatorWithDefaultOptions alloc;

    explicit Impl(const std::string& path) {
        opts.SetIntraOpNumThreads(1);
        opts.SetInterOpNumThreads(1);
        session = std::make_unique<Ort::Session>(env, holos::ort_path(path).c_str(), opts);
    }

    // Повертає байтові зміщення голосних, після яких ставимо U+0301.
    std::vector<size_t> run(std::string_view text) const {
        std::vector<Token> tokens = tokenize_text(text);
        std::vector<size_t> offsets;
        if (tokens.empty()) return offsets;

        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const char* in_names[] = {"char_ids", "char_mask", "vowel_mask", "upper_mask",
                                  "word_mask", "uk_word_mask", "word_hash_ids", "ngram_ids"};
        const char* out_names[] = {"stress_logits"};

        for (auto [lo, hi] : chunk_tokens(tokens)) {
            const size_t W = hi - lo;
            size_t C = 1, G = 1;
            for (size_t i = lo; i < hi; ++i) {
                size_t chars = 0;
                for_each_cp(tokens[i].surface.substr(0, kMaxWordChars),
                            [&](uint32_t, size_t, size_t) { ++chars; });
                C = std::max(C, chars);
                if (tokens[i].is_uk) {
                    size_t ng = hash_ngram_ids(tokens[i].surface, kNgramBuckets).size();
                    G = std::max(G, ng);
                }
            }

            std::vector<int64_t> char_ids(W * C, kPadId);
            std::vector<uint8_t> char_mask(W * C, 0), vowel_mask(W * C, 0), upper_mask(W * C, 0);
            std::vector<uint8_t> word_mask(W, 0), uk_word_mask(W, 0);
            std::vector<int64_t> word_hash_ids(W, 0), ngram_ids(W * G, 0);

            for (size_t i = lo; i < hi; ++i) {
                const Token& t = tokens[i];
                const size_t w = i - lo;
                word_mask[w] = 1;
                uk_word_mask[w] = t.is_uk ? 1 : 0;
                if (t.is_uk) word_hash_ids[w] = hash_word_id(t.surface, kWordBuckets);
                int cp_idx = 0;
                for_each_cp(t.surface.substr(0, kMaxWordChars), [&](uint32_t cp, size_t, size_t) {
                    if (cp_idx >= static_cast<int>(C)) return;
                    const size_t pos = w * C + cp_idx;
                    char_ids[pos] = encode_char_cp(cp);
                    char_mask[pos] = 1;
                    vowel_mask[pos] = vowels().count(cp) ? 1 : 0;
                    upper_mask[pos] = is_upper_cp(cp) ? 1 : 0;
                    ++cp_idx;
                });
                if (t.is_uk) {
                    auto ng = hash_ngram_ids(t.surface, kNgramBuckets);
                    for (size_t g = 0; g < ng.size(); ++g)
                        ngram_ids[w * G + g] = ng[g];
                }
            }

            const std::array<int64_t, 3> shp3{1, static_cast<int64_t>(W), static_cast<int64_t>(C)};
            const std::array<int64_t, 2> shp2{1, static_cast<int64_t>(W)};
            const std::array<int64_t, 3> shp_ng{1, static_cast<int64_t>(W), static_cast<int64_t>(G)};
            std::array<Ort::Value, 8> inputs{
                Ort::Value::CreateTensor<int64_t>(mem, char_ids.data(), char_ids.size(), shp3.data(), 3),
                Ort::Value::CreateTensor<bool>(mem, reinterpret_cast<bool*>(char_mask.data()), char_mask.size(), shp3.data(), 3),
                Ort::Value::CreateTensor<bool>(mem, reinterpret_cast<bool*>(vowel_mask.data()), vowel_mask.size(), shp3.data(), 3),
                Ort::Value::CreateTensor<bool>(mem, reinterpret_cast<bool*>(upper_mask.data()), upper_mask.size(), shp3.data(), 3),
                Ort::Value::CreateTensor<bool>(mem, reinterpret_cast<bool*>(word_mask.data()), word_mask.size(), shp2.data(), 2),
                Ort::Value::CreateTensor<bool>(mem, reinterpret_cast<bool*>(uk_word_mask.data()), uk_word_mask.size(), shp2.data(), 2),
                Ort::Value::CreateTensor<int64_t>(mem, word_hash_ids.data(), word_hash_ids.size(), shp2.data(), 2),
                Ort::Value::CreateTensor<int64_t>(mem, ngram_ids.data(), ngram_ids.size(), shp_ng.data(), 3),
            };
            auto outputs = session->Run(Ort::RunOptions{nullptr}, in_names, inputs.data(), 8,
                                        out_names, 1);
            const float* logits = outputs[0].GetTensorMutableData<float>();
            const size_t cols = C + 1; // останній стовпець = NO_STRESS

            for (size_t i = lo; i < hi; ++i) {
                const Token& t = tokens[i];
                if (!t.is_uk || t.vowel_indices.empty()) continue;
                const size_t w = i - lo;
                const float* row = logits + w * cols;
                std::vector<int> vi;
                for (int v : t.vowel_indices) if (v < static_cast<int>(C)) vi.push_back(v);
                if (vi.empty()) continue;
                const bool allow_no_stress = t.hyphen_adjacent || vi.size() == 1;
                std::vector<int> cand = vi;
                if (allow_no_stress) cand.push_back(static_cast<int>(C));
                int best_col = cand[0];
                float best_v = row[best_col];
                for (size_t k = 1; k < cand.size(); ++k) {
                    if (row[cand[k]] > best_v) { best_v = row[cand[k]]; best_col = cand[k]; }
                }
                const int pred_idx = (best_col == static_cast<int>(C)) ? -1 : best_col;
                if (pred_idx < 0) continue;
                if (vi.size() < 2 && !t.hyphen_adjacent) continue; // односкладові не маркуємо
                // Байтове зміщення голосного з кодпоінт-індексом pred_idx у t.surface.
                size_t byte_in_surf = 0;
                int cp_idx = 0;
                while (byte_in_surf < t.surface.size() && cp_idx < pred_idx) {
                    byte_in_surf += cp_len(static_cast<unsigned char>(t.surface[byte_in_surf]));
                    ++cp_idx;
                }
                offsets.push_back(t.start + byte_in_surf);
            }
        }
        std::sort(offsets.begin(), offsets.end());
        offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
        return offsets;
    }
};

LilStressor::LilStressor(const std::string& onnx_path) : impl_(new Impl(onnx_path)) {}
LilStressor::~LilStressor() { delete impl_; }

bool LilStressor::loaded() const { return impl_ && impl_->session; }

std::vector<size_t> LilStressor::stress_offsets(std::string_view text) const {
    if (!impl_ || !impl_->session || text.empty()) return {};
    try {
        return impl_->run(text);
    } catch (...) {
        return {}; // модель опційна: повертаємо текст без змін
    }
}

std::string LilStressor::stress(std::string_view text) const {
    auto offsets = stress_offsets(text);
    if (offsets.empty()) return std::string(text);
    std::string out;
    out.reserve(text.size() + offsets.size() * 3);
    size_t prev = 0;
    for (size_t p : offsets) {
        if (p < prev || p >= text.size()) continue;
        const size_t after = p + cp_len(static_cast<unsigned char>(text[p]));
        out.append(text.substr(prev, after - prev));
        out += kAcute;
        prev = after;
    }
    out.append(text.substr(prev));
    return out;
}

std::string resolve_lilstressor(const std::string& models_dir) {
    if (const char* b = std::getenv("HOLOS_STRESS_BACKEND"); b &&
        (std::string(b) == "off" || std::string(b) == "legacy"))
        return "";
    if (const char* v = std::getenv("HOLOS_LILSTRESSOR"); v && *v) {
        std::error_code ec;
        std::string p(v);
        if (std::filesystem::is_regular_file(p, ec)) return p;
        std::string nested = p + "/model.onnx";
        if (std::filesystem::is_regular_file(nested, ec)) return nested;
        return "";
    }
    if (models_dir.empty()) return "";
    for (const char* rel : {"stress/lilstressor-int8/model.onnx",
                            "stress/lilstressor/model.onnx"}) {
        std::string p = models_dir + "/" + rel;
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) return p;
    }
    return "";
}

} // namespace holos
