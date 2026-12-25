#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/bundle.h"
#include "core/bundle_synthesizer.h"
#include "core/custom_voices.h"
#include "core/phonemize.h"
#include "core/synth.h"
#include "core/tokenizer.h"
#include "core/verbalizer_model.h"
#include "core/voice_encoder.h"
#include "core/voices.h"

namespace holos {

// Режим автовербалізації: "neural" (типово, якість) | "rule" (швидкість) | off.
enum class VbMode { Off, Rule, Neural };

// Рядкове ім'я режиму -> VbMode. Невідоме значення -> Neural (як у сервері).
VbMode parse_vb_mode_name(const std::string& s);
const char* vb_mode_name(VbMode m);

bool valid_speed(float s);

// Тиша між частинами синтезу (сек): гарантована пауза між реченнями навіть
// там, де модель сама не поставила паузу (Issue #8: «злиття» речень).
inline constexpr double kGapSec = 0.3;

struct Timings {
    double vb_ms = 0, phon_ms = 0, ort_ms = 0, encode_ms = 0;
    double ttfb_ms = -1, total_ms = 0;
    int parts = 0;
};

// Помилка пайплайна з HTTP-подібним статусом (400/404/500/503), щоб сервер
// і CLI однаково розрізняли помилки користувача та внутрішні збої.
class PipelineError : public std::runtime_error {
public:
    PipelineError(int status, const std::string& msg)
        : std::runtime_error(msg), status_(status) {}
    int status() const noexcept { return status_; }

private:
    int status_;
};

// Конфігурація пайплайну (моделі, голоси, ліміти). Порожні шляхи в load()
// добираються з models_dir; явні значення мають пріоритет.
struct PipelineConfig {
    std::string models_dir;
    std::string trie;
    std::string vocab;
    std::string voices_json;
    std::string onnx;
    std::string accentor;
    std::string lilstressor; // контекстна модель lilstressor-uk (INT8); "" = автопошук
    std::string voice_encoder;
    std::string speakers_dir;
    std::string verbalizer_dir;
    std::string model_format = "auto";
    int threads = 0;
    size_t max_text_chars = 50000;
    size_t max_nonstream_chars = 50000;
};

struct DialogueSegment {
    std::string text;
    std::string voice;
    float speed = 1.0f;
    bool raw_stress = false;
    VbMode vb_mode = VbMode::Neural;
    bool has_offset = false;
    double offset_ms = 0.0;
};

struct DialogueSegmentResult {
    int index = 0;
    std::string voice;
    float speed = 1.0f;
    std::string text;
    std::string verbalized_text;
    double duration_sec = 0.0;
    double start_offset_ms = 0.0;
    bool raw_stress = false;
    VbMode vb_mode = VbMode::Neural;
};

struct DialogueResult {
    std::vector<int16_t> pcm;
    std::vector<DialogueSegmentResult> segments;
    Timings timings;
};

struct CloneResult {
    std::string voice;
    bool overwritten = false;
    double duration_sec = 0.0;
    Timings timings;
};

using ProgressFn = std::function<void(const std::string& phase, int current, int total)>;
using StreamSendFn = std::function<bool(const int16_t* pcm, size_t n)>;

// Допоміжні функції конфігурації (спільні для сервера й CLI).
std::string env_or(const char* key, const std::string& def);
int env_int_or(const char* key, int def);
size_t env_chars_limit(const char* key, size_t def);
SynthesizerMode parse_model_format(const std::string& fmt);
std::string resolve_onnx(const std::string& models, const std::string& fmt);

// Точка рекурсивного розриву частини, що перевищує max_frames (Issue #8).
// Спочатку — межа речення (".!? " перед/після середини), інакше — найближчий
// пробіл, інакше — середина рядка. Повертає індекс пробілу для розриву.
size_t find_long_part_split(const std::string& s, bool* at_sentence = nullptr);

// Спільний пайплайн синтезу для сервера (HTTP/WS/MCP) і CLI: завантаження
// bundle/legacy моделей, голосів, verbalizer, accentor, voice encoder,
// синтез (у т.ч. стрімінг), діалог/поліфонія, клонування голосів.
class Pipeline {
public:
    Pipeline();
    ~Pipeline();
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    void load(const PipelineConfig& cfg);
    const PipelineConfig& config() const { return cfg_; }
    bool loaded() const { return synth != nullptr; }

    // Публічні компоненти (сервер і CLI використовують їх напряму для
    // діагностики та сумісності; логіка синтезу — в методах нижче).
    std::unique_ptr<Phonemizer> phonemizer;
    Voices voices;
    CharTokenizer tokenizer;
    std::unique_ptr<Synthesizer> synth;
    std::unique_ptr<VoiceEncoder> encoder;
    std::unique_ptr<CustomVoices> custom;
    std::mutex infer_mu;
    std::mutex clone_mu;
    std::vector<std::string> voice_names;

    bool cloning_ready() const;
    bool neural_verbalizer_ready() const;
    std::string verbalizer_summary() const;
    std::string provider() const { return "CPUExecutionProvider"; }
    const char* verbalizer_response_mode(VbMode m) const;

    // Мапінг voice-імені (пресет, кастомний голос або OpenAI-імʼя) -> дійсне
    // імʼя. Порожній = невідомий.
    std::string pick_voice(const std::string& name) const;
    std::vector<float> voice_embedding(const std::string& name) const;
    std::vector<std::string> all_voice_names() const;
    std::vector<std::string> preset_voice_names() const;
    std::vector<std::string> custom_voice_names() const;

    std::string user_stress_path() const;
    void reload_user_stress();

    std::string verbalize(VbMode mode, const std::string& text);
    std::vector<std::string> phonemize(const std::string& text, bool raw_stress);

    // Повний синтез (глобальна пікова нормалізація) -> PCM16.
    std::vector<int16_t> synthesize_pcm(const std::string& text, const std::string& voice,
                                        float speed, bool raw_stress,
                                        VbMode vb_mode = VbMode::Neural,
                                        Timings* tm = nullptr,
                                        std::string* vtext_out = nullptr);

    // Сирі float-дані однієї фонемної частини (без пікової нормалізації).
    std::vector<float> synth_part_audio(const std::string& phonemes, const std::string& voice,
                                        float speed);

    // Потоковий синтез по частинах/чанках. Повертає тривалість (сек).
    // send_chunk: (pcm, n) -> bool (false = зупинити). chunk_frames=0 -> типове.
    double synthesize_stream(const std::string& text, const std::string& voice, float speed,
                             bool raw_stress, VbMode vb_mode, const StreamSendFn& send_chunk,
                             Timings* tm = nullptr, std::atomic<bool>* cancel = nullptr,
                             const ProgressFn& progress = nullptr, bool* cancelled = nullptr,
                             size_t chunk_frames = 0);

    // Діалог/поліфонія: валідація, синтез сегментів, змішування за офсетами
    // з нормалізацією піку. max_chars — сумарний ліміт code points (0 = без ліміту).
    DialogueResult synthesize_dialogue(const std::vector<DialogueSegment>& segments,
                                       size_t max_chars);

    // Клонування голосу з WAV-байтів (PCM16/24/32/float, будь-яка частота).
    CloneResult clone_voice(const std::string& name, const char* wav_data, size_t wav_size);
    std::string delete_voice(const std::string& name);

private:
    std::vector<float> synth_part_pcm_impl(const std::string& phonemes,
                                           const std::string& voice, float speed);

    PipelineConfig cfg_;
    std::unique_ptr<NeuralVerbalizerBase> neural_;
};

}  // namespace holos
