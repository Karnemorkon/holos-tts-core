#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace holos {

// Контекстна нейромодель наголосів lilstressor-uk (skypro1111, v17),
// INT8-квантований ONNX-граф (~22.4 МБ) з тим самим 8-входовим інтерфейсом,
// що й FP32-оригінал. На відміну від old accentor-lite (одне ізольоване слово),
// бачить ціле речення (до 180 слів на чанк) і розрізняє омоніми за контекстом.
//
// Порт lilstressor/vocab.py + lilstressor/onnx_infer.py без Python:
// детермінований UTF-8 токенайзер, FNV-1a хеші слів і 3..5-грам, single-stress
// декодування логітів. Працює на ONNX Runtime (CPU EP), без словників і морфології.
class LilStressor {
public:
    explicit LilStressor(const std::string& onnx_path);
    ~LilStressor();
    LilStressor(const LilStressor&) = delete;
    LilStressor& operator=(const LilStressor&) = delete;

    bool loaded() const;

    // Байтові зміщення голосних у вихідному text, після яких слід вставити U+0301.
    // Повертає порожній вектор при помилці інференсу (викличник зберігає текст як є).
    std::vector<size_t> stress_offsets(std::string_view text) const;

    // Текст із вставленим U+0301 після наголошених голосних (точний збір UTF-8).
    std::string stress(std::string_view text) const;

private:
    struct Impl;
    Impl* impl_;
};

// Шлях до lilstressor: HOLOS_LILSTRESSOR (файл або каталог з model.onnx),
// інакше <models_dir>/stress/lilstressor-int8/model.onnx (або .../lilstressor/model.onnx).
// HOLOS_STRESS_BACKEND=legacy|off вимикає автопошук (порожній результат).
std::string resolve_lilstressor(const std::string& models_dir);

} // namespace holos
