#pragma once

#include <string>

namespace holos {

// Спільний інтерфейс нейронних вербалізаторів (M2M100, Gemma).
class NeuralVerbalizerBase {
public:
    virtual ~NeuralVerbalizerBase() = default;

    virtual bool ready() const = 0;

    // Вербалізує текст; якщо цифр немає — повертає текст без змін.
    virtual std::string verbalize(const std::string& text) = 0;

    // Чистий інференс моделі без HolosTTS-обгортки (для бенчмарків / паритету).
    // Для бекендів без окремого raw-режиму повертає verbalize(text).
    virtual std::string verbalize_raw(const std::string& text) {
        return verbalize(text);
    }
};

}  // namespace holos
