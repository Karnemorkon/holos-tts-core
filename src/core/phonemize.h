#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/accentor.h"
#include "core/lilstressor.h"
#include "core/stress_dictionary.h"

namespace holos {

// Типовий шлях до словника користувача: змінна середовища HOLOS_STRESS_USER
// (якщо задана) або stress_user.txt поряд зі stress.trie (каталог моделей).
// Файл опційний — без нього використовується лише основний словник.
std::string default_user_stress_path(const std::string& trie_path);

// Наголос (U+0301) для тексту без фонемізації — рівно той самий шлях, що
// використовує Phonemizer::phonemize.
// Пріоритет: ручний наголос (+ / U+0301) > словник користувача > контекстна
// модель lil > legacy accentor + stress.trie (фолбек без lil).
// Усі вказівники опційні (nullptr = відповідний рівень вимкнено).
std::string stress_text(const StressDictionary& dict, const Accentor* accentor,
                        const LilStressor* lil, std::string_view text);
std::string stress_text(const StressDictionary& dict, const Accentor* accentor,
                        std::string_view text);

// Текст -> фонеми: split_to_parts (по реченнях) -> normalize_part -> auto_stress
// (словник + словник користувача + контекстна модель lilstressor-uk) -> ipa_uk.transcribe.
// Повертає фонемний рядок на частину (одне речення = одна частина).
class Phonemizer {
public:
    // accentor_onnx: шлях до accentor-lite.onnx (legacy fallback для OOV);
    // lilstressor_onnx: шлях до lilstressor-int8/model.onnx; порожній рядок =
    // автопошук за HOLOS_LILSTRESSOR / <каталог stress.trie>/stress/lilstressor-int8/.
    // HOLOS_STRESS_BACKEND=legacy|off вимикає контекстну модель.
    Phonemizer(const std::string& stress_trie_path, const std::string& accentor_onnx = "",
               const std::string& lilstressor_onnx = "");
    ~Phonemizer();
    Phonemizer(const Phonemizer&) = delete;
    Phonemizer& operator=(const Phonemizer&) = delete;

    bool lilstressor_loaded() const;

    // raw_stress=true: пропустити автонаголос (у тексті вже є власні +/U+0301).
    std::vector<std::string> phonemize(const std::string& text, bool raw_stress = false) const;

    // Кількість слів у словнику користувача (stress_user.txt біля stress.trie).
    size_t user_stress_size() const;

    // Перечитує словник користувача з диска (після редагування файлу через
    // веб-інтерфейс/API). Потокобезпечно, синтез може працювати в цей момент.
    void reload_user_stress();

    // Шлях до файлу словника користувача ("" = не використовується).
    const std::string& user_stress_path() const;

private:
    StressDictionary dict_;
    std::unique_ptr<Accentor> accentor_;    // nullptr якщо не завантажено
    std::unique_ptr<LilStressor> lil_;      // nullptr якщо не завантажено
};

} // namespace holos
