// Юніт-тести лімітів тексту: рахунок Unicode code points, а не байтів UTF-8.
#include "core/text_limits.h"
#include "core/utf8.h"

#include <iostream>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& name) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << name << "\n";
    }
}

std::string repeat(const std::string& s, size_t n) {
    std::string out;
    out.reserve(s.size() * n);
    for (size_t i = 0; i < n; ++i) out += s;
    return out;
}

} // namespace

int main() {
    using namespace holos;
    using namespace holos::text_limits;

    // Базові code points vs байти.
    check(utf8::len("Привіт") == 6, "utf8::len довжина кирилиці");
    check(std::string("Привіт").size() == 12, "байти UTF-8 кирилиці");
    check(utf8::len("😀") == 1, "utf8::len емодзі = 1 code point");

    // Кирилиця: 10 символів = 20 байт проходить; 5 символів = 10 байт НЕ проходить.
    {
        std::string err;
        check(validate_text("Привітсвіт", 50000, err), "10 кириличних символів ok");
        check(!validate_text("Привіт", 50000, err), "5 кириличних символів (10 байт) замало");
        check(err.find("мінімум 10") != std::string::npos, "повідомлення про мінімум");
    }

    // 27 000 кириличних символів = 54 000 байт (репорт issue #16): має проходити 50k.
    {
        const std::string text = repeat("Привітсвіт", 2700); // 27 000 code points, 54 000 байт
        check(utf8::len(text) == 27000, "27k code points");
        check(text.size() == 54000, "27k кирилиці = 54k байт");
        std::string err;
        check(validate_text(text, 50000, err), "27k кирилиці проходить ліміт 50k");
    }

    // Рівно 50 000 проходить, 50 001 — ні, з фактичною кількістю в повідомленні.
    {
        const std::string ok50k = repeat("а", 50000);
        const std::string over = repeat("а", 50001);
        std::string err;
        check(validate_text(ok50k, 50000, err), "50 000 символів проходить");
        check(!validate_text(over, 50000, err), "50 001 символ відхилено");
        check(err.find("50001") != std::string::npos, "помилка містить фактичну кількість");
        check(err.find("50000") != std::string::npos, "помилка містить максимум");
    }

    // Емодзі (4 байти) — теж code points, а не байти/UTF-16.
    {
        const std::string emoji10 = repeat("😀", 10);
        const std::string emoji9 = repeat("😀", 9);
        std::string err;
        check(validate_text(emoji10, 50000, err), "10 емодзі ok");
        check(!validate_text(emoji9, 50000, err), "9 емодзі замало");
    }

    // Trim і порожній/пробільний текст.
    {
        std::string err;
        check(!validate_text("   \n\t  ", 50000, err), "порожній після trim");
        check(validate_text("  Привітсвіт  \n", 50000, err), "trim перед підрахунком");
        check(validate_text(repeat("а", 50000) + "   ", 50000, err),
              "пробіли наприкінці не рахуються");
        check(validate_text(repeat(" ", 60000) + "Привітсвіт", 10, err),
              "пробіли на початку не рахуються");
    }

    // max_chars == 0 — без ліміту.
    {
        std::string err;
        check(validate_text(repeat("а", 200000), 0, err), "0 = без ліміту");
    }

    // Кастомний ліміт.
    {
        std::string err;
        check(validate_text(repeat("а", 100), 100, err), "рівно ліміт 100");
        check(!validate_text(repeat("а", 101), 100, err), "101 > ліміт 100");
    }

    // Діалог: сумарний ліміт у code points, trim кожного сегмента.
    {
        size_t total = 0;
        std::string err;
        check(validate_dialogue_total("  Привітсвіт  ", total, 50000, err),
              "діалог: перший сегмент");
        check(total == 10, "діалог: пробіли не рахуються");
        // 27k кирилиці у другому сегменті (54k байт) проходить 50k code points.
        check(validate_dialogue_total(repeat("я", 26990), total, 50000, err),
              "діалог: 27k кирилиці проходить");
        check(total == 27000, "діалог: сума code points");
        check(validate_dialogue_total(repeat("я", 23000), total, 50000, err),
              "діалог: рівно 50 000");
        check(!validate_dialogue_total("я", total, 50000, err),
              "діалог: 50 001 відхилено");
        check(err.find("50000") != std::string::npos, "діалог: повідомлення з лімітом");
        check(err.find("50001") != std::string::npos, "діалог: повідомлення з фактичною сумою");

        size_t total2 = 0;
        check(validate_dialogue_total(repeat("я", 100000), total2, 0, err),
              "діалог: 0 = без ліміту");
    }

    if (failures == 0) {
        std::cout << "text_limits: all tests passed\n";
        return 0;
    }
    std::cerr << "text_limits: " << failures << " failure(s)\n";
    return 1;
}
