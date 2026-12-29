#pragma once

#include <memory>
#include <string>

#include "verbalizer_model.h"

namespace holos {

// lilnormalizer-uk (12.75M params, 3 INT8 ONNX graphs) — нейронний
// вербалізатор для української мови. Потрібні файли в model_dir:
//   config.json, encoder.onnx, spans.onnx, decoder_step.onnx
//
// Поверх моделі — детермінована обгортка (роки/дати/картки, захист
// латинських слів та e-mail/URL, збереження наголосів U+0301).
class LilNormalizerVerbalizer : public NeuralVerbalizerBase {
public:
    explicit LilNormalizerVerbalizer(const std::string& model_dir);
    ~LilNormalizerVerbalizer() override;

    LilNormalizerVerbalizer(const LilNormalizerVerbalizer&) = delete;
    LilNormalizerVerbalizer& operator=(const LilNormalizerVerbalizer&) = delete;

    bool ready() const override;

    std::string verbalize(const std::string& text) override;
    std::string verbalize_raw(const std::string& text) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::unique_ptr<LilNormalizerVerbalizer> make_lil_verbalizer(const std::string& model_dir);

}  // namespace holos
