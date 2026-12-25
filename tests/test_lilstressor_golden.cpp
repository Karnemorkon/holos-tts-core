// Golden-тест контекстної моделі наголосів lilstressor-uk (INT8):
// C++ ORT vs Python ORT (tests/lilstressor_golden.tsv, 500 речень uk-stressbench dev500).
// Без моделі -> skip (return 77, як test_voice_encoder).
#include "core/lilstressor.h"
#include "core/phonemize.h"
#include "core/stress_dictionary.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

bool file_exists(const std::string& p) {
    std::error_code ec;
    return !p.empty() && std::filesystem::is_regular_file(p, ec);
}

int failures = 0;

void check(bool cond, const std::string& what) {
    if (!cond) {
        std::cout << "FAIL: " << what << "\n";
        ++failures;
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::string golden_path = argc > 1 ? argv[1] : "tests/lilstressor_golden.tsv";
    std::string model = argc > 2 ? argv[2] : "";
    if (model.empty()) {
        if (const char* v = std::getenv("HOLOS_TEST_LILSTRESSOR")) model = v;
    }
    std::string trie = argc > 3 ? argv[3] : "";
    if (trie.empty()) {
        if (const char* v = std::getenv("HOLOS_TEST_TRIE")) trie = v;
    }

    if (!file_exists(model)) {
        std::printf("SKIP: HOLOS_TEST_LILSTRESSOR не задано або модель відсутня\n");
        return 77;
    }
    std::ifstream g(golden_path);
    if (!g) {
        std::printf("FAIL: немає golden-файлу %s\n", golden_path.c_str());
        return 1;
    }

    try {
        holos::LilStressor lil(model);
        check(lil.loaded(), "lilstressor завантажився");

        std::string line;
        int total = 0, mismatches = 0;
        while (std::getline(g, line)) {
            if (line.empty()) continue;
            const size_t tab = line.find('\t');
            if (tab == std::string::npos) continue;
            const std::string src = line.substr(0, tab);
            const std::string expected = line.substr(tab + 1);
            const std::string got = lil.stress(src);
            ++total;
            if (got != expected) {
                ++mismatches;
                if (mismatches <= 3)
                    std::cout << "MISMATCH: " << src << "\n  expected: " << expected
                              << "\n  got:      " << got << "\n";
            }
        }
        std::printf("lilstressor golden: %d/%d збігів з Python ORT\n", total - mismatches, total);
        check(total >= 500, "golden має >= 500 речень");
        check(mismatches == 0, "C++ ORT збігається з Python ORT на всіх реченнях");

        // Пріоритет ручного наголосу та stress_user.txt у гібридному режимі.
        if (file_exists(trie)) {
            auto tmp = std::filesystem::temp_directory_path() /
                       ("holos_lil_user_" + std::to_string(::getpid()) + ".txt");
            {
                std::ofstream f(tmp);
                f << "само+\n"; // слово+ : наголос на 'о', конвенція stress_user.txt
            }
            holos::StressDictionary dict(trie, tmp.string());
            check(dict.user_stress("само").has_value(), "stress_user.txt завантажено");
            const std::string text = "Підприємство само відповідає.";
            const std::string user_forced = holos::stress_text(dict, nullptr, &lil, text);
            check(user_forced.find("само\u0301 ") != std::string::npos,
                  "stress_user.txt перевищує lilstressor");
            const std::string manual = "Підприємство само\u0301 відповідає.";
            const std::string manual_out = holos::stress_text(dict, nullptr, &lil, manual);
            check(manual_out.find("само\u0301 ") != std::string::npos &&
                  manual_out.find("\u0301\u0301") == std::string::npos,
                  "ручний U+0301 не перестресовується");
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
        }
    } catch (const std::exception& e) {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }

    if (failures) {
        std::printf("lilstressor golden тест провалено (%d помилок)\n", failures);
        return 1;
    }
    std::printf("lilstressor golden тест пройдено\n");
    return 0;
}
