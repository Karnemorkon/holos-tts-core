// Golden-тест lilnormalizer-uk (C++ ONNX-порт + guardrails) і перевірка, що
// фабрика make_neural_verbalizer обирає новий backend для цього каталогу.
// Повертає 77 (CTest SKIP), якщо моделі недоступні.
#include "core/verbalizer_neural.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

std::string normalize_quotes(const std::string& s) {
    // ʼ (CB BC), ʻ (CB BB), ’ (E2 80 99) -> '
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xCB && i + 1 < s.size() &&
            (static_cast<unsigned char>(s[i + 1]) == 0xBC ||
             static_cast<unsigned char>(s[i + 1]) == 0xBB)) {
            out += '\'';
            ++i;
            continue;
        }
        if (c == 0xE2 && i + 2 < s.size() &&
            static_cast<unsigned char>(s[i + 1]) == 0x80 &&
            static_cast<unsigned char>(s[i + 2]) == 0x99) {
            out += '\'';
            i += 2;
            continue;
        }
        out += s[i];
    }
    return out;
}

bool has_ascii_digits(const std::string& s) {
    for (char c : s)
        if (c >= '0' && c <= '9') return true;
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: test_verbalizer_lil <golden.tsv> <models_dir>\n");
        return 2;
    }
    const std::string golden_path = argv[1];
    const std::string models_dir = argv[2];

    if (models_dir.empty()) {
        std::fprintf(stderr, "SKIP: HOLOS_TEST_VERBALIZER_LIL_DIR not set\n");
        return 77;
    }

    auto v = holos::make_neural_verbalizer(models_dir);
    if (!v || !v->ready()) {
        std::fprintf(stderr, "SKIP: models not available at %s\n", models_dir.c_str());
        return 77;
    }

    std::ifstream f(golden_path);
    if (!f) {
        std::fprintf(stderr, "cannot open golden: %s\n", golden_path.c_str());
        return 2;
    }

    int total = 0, match = 0, broken = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::string input = line.substr(0, tab);
        std::string expected = line.substr(tab + 1);

        std::string got = v->verbalize(input);
        ++total;

        // Не допускаємо втрати тексту й неозвучених цифр там, де їх не
        // передбачено golden-відповіддю (захищені email/латиниця можуть
        // легітимно містити цифри).
        if (got.empty() || (!has_ascii_digits(expected) && has_ascii_digits(got))) {
            ++broken;
            std::fprintf(stderr, "[BROKEN] in : %s\n         out: %s\n",
                         input.c_str(), got.c_str());
        }
        if (normalize_quotes(got) == normalize_quotes(expected)) {
            ++match;
        } else {
            std::fprintf(stderr, "[DIFF] in   : %s\n       got  : %s\n       want : %s\n",
                         input.c_str(), got.c_str(), expected.c_str());
        }
    }

    std::fprintf(stderr, "match: %d/%d (%.0f%%), broken: %d\n", match, total,
                 total ? 100.0 * match / total : 0.0, broken);

    // Регресійні перевірки: повний контекст без розрізання на gaps,
    // пробіли в SYMBOL norm, DROP_DELETE емодзі, IBAN, знахідний відмінок дат,
    // регістр абревіатур/ініціалів і raw-режим без обгортки HolosTTS.
    struct RegCase {
        bool raw;
        const char* in;
        const char* want;
    };
    const RegCase regs[] = {
        {false, "-10 °C", "Мінус десять градусів Цельсія"},
        {true,  "-10 °C", "мінус десять градусів Цельсія"},
        {false, "У 6-му рядку оберіть колір: чорний/білий.",
                "У шостому рядку оберіть колір: чорний слеш білий."},
        {false, "Оберіть колір: чорний/білий.",
                "Оберіть колір: чорний слеш білий."},
        {false, "Наклад книги — 10 тис. примірників 📚",
                "Наклад книги — десять тисяч примірників"},
        {false, "Ми фінішували 2-ми, але настрій чудовий! 🎉",
                "Ми фінішували другими, але настрій чудовий!"},
        {false, "Рослини поглинають CO₂ вдень 🌱.",
                "Рослини поглинають це о два вдень."},
        {false, "Звірте IBAN UA01 7972 3405 6460 7321 3414 7768 перед відправленням.",
                "Звірте айбан ю ей нуль один, сім дев'ять сім два, три чотири нуль п'ять, "
                "шість чотири шість нуль, сім три два один, три чотири один чотири, "
                "сім сім шість вісім перед відправленням."},
        {false, "4-те засідання призначено на 12.04.2025.",
                "Четверте засідання призначено на дванадцяте квітня дві тисячі двадцять п'ятого року."},
        {false, "У прогнозі на 15 січня обіцяють мороз до -8,5 °C.",
                "У прогнозі на п'ятнадцяте січня обіцяють мороз до мінус восьми цілих п'яти десятих градуса Цельсія."},
        {false, "Архів за 31 грудня у папці /var/archive/old/.",
                "Архів за тридцять перше грудня у папці /var/archive/old/."},
        {false, "Гарантія на LX-9 — звертайтесь на support@service.ua.",
                "Гарантія на Ел Ікс дев'ять — звертайтесь на support@service.ua."},
        {false, "Твори Т. Г. Шевченка видало 'Слово & Діло' накладом за кодом BX-10.",
                "Твори Т. Г. Шевченка видало 'Слово і Діло' накладом за кодом бі екс десять."},
        {true,  "Твори Т. Г. Шевченка видало 'Слово & Діло' накладом за кодом BX-10.",
                "Твори Те Ге Шевченка видало 'Слово і Діло' накладом за кодом бі екс десять."},
        {false, "У XVII столітті цю фортецю захищали 200 воїнів.",
                "У XVII столітті цю фортецю захищали двісті воїнів."},
        {true,  "У XVII столітті цю фортецю захищали 200 воїнів.",
                "У сімнадцятому столітті цю фортецю захищали двісті воїнів."},
        {false, "Див. п. 3.2 інструкції, буд. 12, кв. 45.",
                "Дивись пункт три крапка два інструкції, будинок дванадцять, квартира сорок п'ять."},
        {false, "https://example.com/path?x=1",
                "Ейч ті ті пі ес двокрапка слеш слеш екзампл крапка ком слеш пас знак питання ікс дорівнює один"},
        {false, "https://example.com/path",
                "https://example.com/path"},
        {true,  "Деталі акції дивіться на www.sale.ua/promo.",
                "Деталі акції дивіться на дабл ю дабл ю дабл ю крапка сейл крапка юа слеш промо."},
        {true,  "Netflix & HBO",
                "нетфлікс енд ейч бі о"},
        {true,  "halyna55@ukr.net",
                "галина п'ятдесят п'ять ет укр крапка нет"},
        {true,  "Пе́ршого дня він прої́хав 450 миль.",
                "Пе́ршого дня він прої́хав чотириста п'ятдесят миль."},
    };
    int reg_fail = 0;
    for (const auto& rc : regs) {
        std::string got = rc.raw ? v->verbalize_raw(rc.in) : v->verbalize(rc.in);
        if (normalize_quotes(got) != normalize_quotes(rc.want)) {
            ++reg_fail;
            std::fprintf(stderr, "[REG FAIL (%s)] in  : %s\n                 got : %s\n                 want: %s\n",
                         rc.raw ? "raw" : "holos", rc.in, got.c_str(), rc.want);
        }
    }
    std::fprintf(stderr, "regressions: %d/%d\n",
                 static_cast<int>(sizeof(regs) / sizeof(regs[0])) - reg_fail,
                 static_cast<int>(sizeof(regs) / sizeof(regs[0])));

    if (total == 0) return 2;
    if (broken > 0 || reg_fail > 0) return 1;
    if (match != total) return 1;
    return 0;
}
