#include "core/pipeline.h"

#include "core/audio.h"
#include "core/audio_io.h"
#include "core/text_limits.h"
#include "core/verbalizer.h"
#ifdef HOLOS_WITH_VERBALIZER
#include "core/verbalizer_neural.h"
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace holos {

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

std::string join_path(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    if (dir.back() == '/' || dir.back() == '\\') return dir + file;
    return dir + "/" + file;
}

std::string trim_copy(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\n\r\f\v");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(b, e - b + 1);
}

const char* kOpenAIVoices[] = {"alloy", "echo", "fable", "onyx", "nova", "shimmer"};

}  // namespace

VbMode parse_vb_mode_name(const std::string& s) {
    if (s == "rule") return VbMode::Rule;
    if (s == "off" || s == "false" || s == "0" || s == "none") return VbMode::Off;
    if (s == "neural" || s == "auto" || s == "true" || s == "1") return VbMode::Neural;
    return VbMode::Neural;
}

const char* vb_mode_name(VbMode m) {
    switch (m) {
        case VbMode::Off: return "off";
        case VbMode::Rule: return "rule";
        default: return "neural";
    }
}

bool valid_speed(float s) { return s >= 0.25f && s <= 4.0f; }

std::string env_or(const char* key, const std::string& def) {
    const char* v = std::getenv(key);
    return v && *v ? std::string(v) : def;
}

int env_int_or(const char* key, int def) {
    const char* v = std::getenv(key);
    if (!v || !*v) return def;
    errno = 0;
    char* end = nullptr;
    const long n = std::strtol(v, &end, 10);
    if (errno != 0 || end == v || *end != '\0') return def;
    return static_cast<int>(n);
}

size_t env_chars_limit(const char* key, size_t def) {
    const char* v = std::getenv(key);
    if (!v || !*v) return def;
    errno = 0;
    char* end = nullptr;
    const long long n = std::strtoll(v, &end, 10);
    if (errno != 0 || end == v || *end != '\0' || n < 0) return def;
    return static_cast<size_t>(n);
}

SynthesizerMode parse_model_format(const std::string& fmt) {
    if (fmt == "legacy") return SynthesizerMode::Legacy;
    if (fmt == "bundle") return SynthesizerMode::Bundle;
    return SynthesizerMode::Auto;
}

std::string resolve_onnx(const std::string& models, const std::string& fmt) {
    const std::string legacy = join_path(models, "holos_cpu_int8.onnx");
    const std::string bundle = join_path(models, "holos-onnx");
    if (const char* v = std::getenv("HOLOS_ONNX"); v && *v) return v;
    if (fmt == "legacy") return legacy;
    if (fmt == "bundle") return bundle;
    std::error_code ec;
    return std::filesystem::is_regular_file(bundle + "/holos_onnx.json", ec) ? bundle : legacy;
}

size_t find_long_part_split(const std::string& s, bool* at_sentence) {
    auto set_flag = [&](bool v) { if (at_sentence) *at_sentence = v; };
    auto sentence_space = [&](size_t i) {
        return i > 0 && s[i] == ' ' &&
               (s[i - 1] == '.' || s[i - 1] == '!' || s[i - 1] == '?');
    };
    const size_t mid = s.size() / 2;
    for (size_t i = mid; i > 0; --i)
        if (sentence_space(i)) { set_flag(true); return i; }
    for (size_t i = mid + 1; i + 1 < s.size(); ++i)
        if (sentence_space(i)) { set_flag(true); return i; }
    set_flag(false);
    size_t split = s.find_last_of(' ', mid);
    if (split == std::string::npos || split == 0)
        split = s.find_first_of(' ', mid);
    if (split == std::string::npos || split == 0 || split + 1 >= s.size())
        split = mid;
    return split;
}

Pipeline::Pipeline() = default;
Pipeline::~Pipeline() = default;

void Pipeline::load(const PipelineConfig& cfg) {
    PipelineConfig c = cfg;
    if (c.model_format.empty()) c.model_format = "auto";
    if (!c.models_dir.empty()) {
        if (c.trie.empty()) c.trie = join_path(c.models_dir, "stress.trie");
        if (c.vocab.empty()) c.vocab = join_path(c.models_dir, "vocab.json");
        if (c.voices_json.empty()) c.voices_json = join_path(c.models_dir, "voices.json");
        if (c.onnx.empty()) c.onnx = resolve_onnx(c.models_dir, c.model_format);
        if (c.accentor.empty()) c.accentor = join_path(c.models_dir, "accentor-lite.onnx");
        if (c.lilstressor.empty()) c.lilstressor = resolve_lilstressor(c.models_dir);
        if (c.voice_encoder.empty())
            c.voice_encoder = join_path(c.models_dir, "voice_encoder.onnx");
    }
    if (c.onnx.empty()) c.onnx = resolve_onnx(c.models_dir, c.model_format);

    cfg_ = c;
    neural_.reset();

    phonemizer = std::make_unique<Phonemizer>(c.trie, c.accentor, c.lilstressor);
    synth = std::make_unique<Synthesizer>(c.onnx, c.threads, parse_model_format(c.model_format));

    // Бандл holos-onnx несе власні голоси (voices.npz) і фонемний словник
    // (vocab у маніфесті). Legacy voices.json/vocab.json з ним несумісні.
    if (synth->mode() == SynthesizerMode::Bundle) {
        std::map<std::string, std::vector<float>> presets;
        if (auto names = synth->voice_names()) {
            for (const auto& n : *names) {
                if (auto v = synth->voice(n)) presets[n] = **v;
            }
        }
        if (!presets.empty()) {
            voices = Voices::from_map(std::move(presets));
        } else {
            voices = Voices::load(c.voices_json);
        }
        if (auto v = synth->vocab(); v && !v->empty()) {
            tokenizer = CharTokenizer(*v);
        } else {
            tokenizer = CharTokenizer::from_vocab_json(c.vocab);
        }
    } else {
        voices = Voices::load(c.voices_json);
        tokenizer = CharTokenizer::from_vocab_json(c.vocab);
    }

    encoder = std::make_unique<VoiceEncoder>(c.voice_encoder, c.threads);
    custom = std::make_unique<CustomVoices>(c.speakers_dir);
    voice_names = voices.names();

#ifdef HOLOS_WITH_VERBALIZER
    if (!c.verbalizer_dir.empty()) {
        neural_ = make_neural_verbalizer(c.verbalizer_dir);
    }
#endif
}

bool Pipeline::cloning_ready() const {
    return encoder && encoder->ready() && custom && custom->enabled();
}

bool Pipeline::neural_verbalizer_ready() const {
    return neural_ && neural_->ready();
}

std::string Pipeline::verbalizer_summary() const {
    return neural_verbalizer_ready() ? "neural+rule" : "rule";
}

const char* Pipeline::verbalizer_response_mode(VbMode m) const {
    if (m == VbMode::Off) return "off";
    return (m == VbMode::Rule || !neural_verbalizer_ready()) ? "rule" : "neural";
}

std::string Pipeline::pick_voice(const std::string& name) const {
    if (name.empty()) return voice_names.empty() ? "" : voice_names.front();
    if (voices.has(name)) return name;
    if (custom && custom->has(name)) return name;
    if (!voice_names.empty()) {
        for (int i = 0; i < 6; ++i) {
            if (name == kOpenAIVoices[i])
                return voice_names[size_t(i) % voice_names.size()];
        }
    }
    return "";
}

std::vector<float> Pipeline::voice_embedding(const std::string& name) const {
    if (voices.has(name)) return voices.get(name);
    if (custom && custom->has(name)) return custom->get(name);
    throw std::out_of_range("невідомий голос: " + name);
}

std::vector<std::string> Pipeline::all_voice_names() const {
    std::vector<std::string> all = voice_names;
    if (custom) {
        for (auto& n : custom->names())
            if (std::find(all.begin(), all.end(), n) == all.end())
                all.push_back(n);
    }
    return all;
}

std::vector<std::string> Pipeline::preset_voice_names() const { return voice_names; }

std::vector<std::string> Pipeline::custom_voice_names() const {
    if (!custom) return {};
    return custom->names();
}

std::string Pipeline::user_stress_path() const {
    return phonemizer ? phonemizer->user_stress_path() : "";
}

void Pipeline::reload_user_stress() {
    if (phonemizer) phonemizer->reload_user_stress();
}

std::string Pipeline::verbalize(VbMode mode, const std::string& text) {
    switch (mode) {
        case VbMode::Off:
            return text;
        case VbMode::Neural:
#ifdef HOLOS_WITH_VERBALIZER
            if (neural_verbalizer_ready()) return neural_->verbalize(text);
#endif
            return holos::verbalize(text);  // fallback: rule
        case VbMode::Rule:
        default:
            return holos::verbalize(text);
    }
}

std::vector<std::string> Pipeline::phonemize(const std::string& text, bool raw_stress) {
    std::lock_guard<std::mutex> lk(infer_mu);
    return phonemizer->phonemize(text, raw_stress);
}

std::vector<float> Pipeline::synth_part_pcm_impl(const std::string& phonemes,
                                                 const std::string& voice, float speed) {
    const auto v = voice_embedding(voice);
    std::vector<float> audio;
    try {
        auto ids = tokenizer(phonemes);
        audio = synth->generate(ids, v.data(), speed);
    } catch (const std::runtime_error& e) {
        std::string msg = e.what();
        if (msg.find("predicted frames exceed max_frames") != std::string::npos &&
            phonemes.size() > 4) {
            bool at_sentence = false;
            size_t split = find_long_part_split(phonemes, &at_sentence);
            auto left = synth_part_pcm_impl(phonemes.substr(0, split), voice, speed);
            auto right = synth_part_pcm_impl(phonemes.substr(split + 1), voice, speed);
            audio.insert(audio.end(), left.begin(), left.end());
            if (at_sentence)
                audio.insert(audio.end(),
                             static_cast<size_t>(kGapSec * kSampleRate), 0.f);
            audio.insert(audio.end(), right.begin(), right.end());
        } else {
            throw;
        }
    }
    return audio;
}

std::vector<int16_t> Pipeline::synthesize_pcm(const std::string& text, const std::string& voice,
                                              float speed, bool raw_stress, VbMode vb_mode,
                                              Timings* tm, std::string* vtext_out) {
    auto t0 = Clock::now();
    auto t_vb = t0;
    std::string t = verbalize(vb_mode, text);
    if (vtext_out) *vtext_out = t;
    if (tm) tm->vb_ms = ms_since(t_vb);
    const auto v = voice_embedding(voice);
    std::vector<float> audio;
    {
        std::lock_guard<std::mutex> lk(infer_mu);
        auto t_phon = Clock::now();
        auto parts = phonemizer->phonemize(t, raw_stress);
        if (tm) {
            tm->phon_ms = ms_since(t_phon);
            tm->parts = static_cast<int>(parts.size());
        }
        double ort = 0.0;
        bool first_part = true;
        for (const auto& p : parts) {
            auto t_ort = Clock::now();
            auto chunk = synth_part_pcm_impl(p, voice, speed);
            ort += ms_since(t_ort);
            if (!first_part)
                audio.insert(audio.end(),
                             static_cast<size_t>(kGapSec * kSampleRate), 0.f);
            first_part = false;
            audio.insert(audio.end(), chunk.begin(), chunk.end());
        }
        if (tm) tm->ort_ms = ort;
    }
    if (tm) tm->total_ms = ms_since(t0);
    return holos::float_to_pcm16(audio);
}

std::vector<float> Pipeline::synth_part_audio(const std::string& phonemes,
                                              const std::string& voice, float speed) {
    std::lock_guard<std::mutex> lk(infer_mu);
    return synth_part_pcm_impl(phonemes, voice, speed);
}

double Pipeline::synthesize_stream(const std::string& text, const std::string& voice, float speed,
                                   bool raw_stress, VbMode vb_mode,
                                   const StreamSendFn& send_chunk, Timings* tm,
                                   std::atomic<bool>* cancel, const ProgressFn& progress,
                                   bool* cancelled, size_t chunk_frames) {
    auto stopped = [&]() { return cancel && cancel->load(std::memory_order_relaxed); };
    auto t0 = Clock::now();
    if (progress) progress("verbalize", 0, 0);
    std::string t = verbalize(vb_mode, text);
    if (tm) tm->vb_ms = ms_since(t0);
    double duration = 0.0;
    auto t_phon = Clock::now();
    if (progress) progress("phonemize", 0, 0);
    auto parts = phonemize(t, raw_stress);
    if (tm) {
        tm->phon_ms = ms_since(t_phon);
        tm->parts = static_cast<int>(parts.size());
    }
    const int total = static_cast<int>(parts.size());
    double ort = 0.0;
    bool first = true;
    bool stopped_flag = false;
    if (progress) progress("synth", 0, total);

    const bool use_stream =
        (synth->mode() == SynthesizerMode::Bundle) && synth->is_streaming_supported();
    std::vector<int16_t> pcm;
    std::vector<float> voice_emb;
    if (use_stream) voice_emb = voice_embedding(voice);

    StreamingConfig scfg;
    scfg.chunk_frames = chunk_frames;

    std::function<bool(const std::string&, int)> stream_part =
        [&](const std::string& phonemes, int depth) -> bool {
        if (stopped()) return false;
        try {
            std::lock_guard<std::mutex> lk(infer_mu);
            auto ids = tokenizer(phonemes);
            return synth->generate_stream(
                ids, voice_emb.data(), speed, scfg,
                [&](const std::vector<float>& chunk) -> bool {
                    if (stopped()) return false;
                    pcm = holos::float_to_pcm16_scaled(chunk, holos::kStreamPcmGain);
                    duration += (double)pcm.size() / holos::kSampleRate;
                    if (first) {
                        if (tm) tm->ttfb_ms = ms_since(t0);
                        first = false;
                    }
                    return send_chunk(pcm.data(), pcm.size());
                });
        } catch (const std::runtime_error& e) {
            const std::string msg = e.what();
            if (msg.find("predicted frames exceed max_frames") == std::string::npos ||
                phonemes.size() <= 4 || depth >= 24) {
                throw;
            }
            bool at_sentence = false;
            size_t split = find_long_part_split(phonemes, &at_sentence);
            if (!stream_part(phonemes.substr(0, split), depth + 1)) return false;
            if (at_sentence) {
                std::vector<int16_t> gap(static_cast<size_t>(kGapSec * holos::kSampleRate), 0);
                duration += (double)gap.size() / holos::kSampleRate;
                if (!send_chunk(gap.data(), gap.size())) return false;
            }
            return stream_part(phonemes.substr(split + 1), depth + 1);
        }
    };

    auto fade_edges = [](std::vector<float>& a) {
        constexpr size_t kFade = 120;
        const size_t n = std::min(kFade, a.size());
        for (size_t i = 0; i < n; ++i) {
            const float g = static_cast<float>(i + 1) / static_cast<float>(kFade);
            a[i] *= g;
            a[a.size() - 1 - i] *= g;
        }
    };

    for (int i = 0; i < total; ++i) {
        if (stopped()) {
            stopped_flag = true;
            break;
        }
        if (!first) {
            std::vector<int16_t> gap(static_cast<size_t>(kGapSec * holos::kSampleRate), 0);
            duration += (double)gap.size() / holos::kSampleRate;
            if (!send_chunk(gap.data(), gap.size())) {
                stopped_flag = true;
                break;
            }
        }
        auto t_ort = Clock::now();
        if (use_stream) {
            if (!stream_part(parts[i], 0)) {
                stopped_flag = true;
                break;
            }
        } else {
            auto raw_chunk = synth_part_audio(parts[i], voice, speed);
            fade_edges(raw_chunk);
            pcm = holos::float_to_pcm16_scaled(raw_chunk, holos::kStreamPcmGain);
            duration += (double)pcm.size() / holos::kSampleRate;
            if (first) {
                if (tm) tm->ttfb_ms = ms_since(t0);
                first = false;
            }
            if (!send_chunk(pcm.data(), pcm.size())) {
                stopped_flag = true;
                break;
            }
        }
        ort += ms_since(t_ort);
        if (progress) progress("synth", i + 1, total);
    }
    if (tm) {
        tm->ort_ms = ort;
        tm->total_ms = ms_since(t0);
    }
    if (cancelled) *cancelled = stopped_flag;
    return duration;
}

DialogueResult Pipeline::synthesize_dialogue(const std::vector<DialogueSegment>& segments,
                                             size_t max_chars) {
    if (segments.empty())
        throw PipelineError(400, "очікується масив segments з принаймні одним елементом");
    constexpr size_t kMaxSegments = 200;
    if (segments.size() > kMaxSegments)
        throw PipelineError(400, "забагато сегментів (максимум " + std::to_string(kMaxSegments) + ")");

    struct Req {
        std::string text;
        std::string voice;
        float speed = 1.0f;
        bool raw_stress = false;
        VbMode vb_mode = VbMode::Neural;
        bool has_offset = false;
        double offset_ms = 0.0;
    };
    std::vector<Req> reqs(segments.size());
    size_t total_chars = 0;

    for (size_t i = 0; i < segments.size(); ++i) {
        Req& r = reqs[i];
        r.text = trim_copy(segments[i].text);
        if (r.text.empty())
            throw PipelineError(400, "segment " + std::to_string(i) + ": text is empty");
        std::string terr;
        if (!holos::text_limits::validate_dialogue_total(r.text, total_chars, max_chars, terr))
            throw PipelineError(400, terr);
    }
    for (size_t i = 0; i < segments.size(); ++i) {
        const DialogueSegment& s = segments[i];
        Req& r = reqs[i];
        r.speed = s.speed;
        r.raw_stress = s.raw_stress;
        r.vb_mode = s.vb_mode;
        if (!valid_speed(r.speed))
            throw PipelineError(400, "segment " + std::to_string(i) +
                                         ": speed мусить бути в діапазоні 0.25-4.0");
        r.voice = pick_voice(s.voice);
        if (r.voice.empty())
            throw PipelineError(400, "segment " + std::to_string(i) +
                                         ": Невідомий голос: " + s.voice);
        if (s.has_offset) {
            if (!(s.offset_ms >= 0.0) || s.offset_ms > 600000.0)
                throw PipelineError(400, "segment " + std::to_string(i) +
                                             ": start_offset_ms мусить бути 0-600000");
            r.has_offset = true;
            r.offset_ms = s.offset_ms;
        }
    }

    DialogueResult result;
    std::vector<std::vector<int16_t>> all_pcm;
    std::vector<size_t> offsets;
    size_t cursor = 0;
    Timings tm_total;

    for (size_t i = 0; i < reqs.size(); ++i) {
        const Req& r = reqs[i];
        size_t start = cursor;
        if (r.has_offset)
            start = static_cast<size_t>(std::llround(r.offset_ms * (double)kSampleRate / 1000.0));

        std::string vtext;
        Timings tm;
        std::vector<int16_t> pcm = synthesize_pcm(r.text, r.voice, r.speed, r.raw_stress,
                                                  r.vb_mode, &tm, &vtext);
        if (pcm.empty())
            throw PipelineError(500, "segment " + std::to_string(i) +
                                         ": синтез повернув порожній аудіопотік");
        cursor = std::max(cursor, start + pcm.size());
        offsets.push_back(start);
        all_pcm.push_back(std::move(pcm));

        tm_total.vb_ms += tm.vb_ms;
        tm_total.phon_ms += tm.phon_ms;
        tm_total.ort_ms += tm.ort_ms;
        tm_total.parts += tm.parts;

        DialogueSegmentResult sr;
        sr.index = static_cast<int>(i);
        sr.voice = r.voice;
        sr.speed = r.speed;
        sr.text = r.text;
        sr.verbalized_text = vtext;
        sr.duration_sec = (double)all_pcm.back().size() / (double)kSampleRate;
        sr.start_offset_ms = (double)start * 1000.0 / (double)kSampleRate;
        sr.raw_stress = r.raw_stress;
        sr.vb_mode = r.vb_mode;
        result.segments.push_back(std::move(sr));
    }

    std::vector<int32_t> mix(cursor, 0);
    for (size_t k = 0; k < all_pcm.size(); ++k) {
        const auto& pcm = all_pcm[k];
        const size_t off = offsets[k];
        for (size_t n = 0; n < pcm.size(); ++n) mix[off + n] += (int32_t)pcm[n];
    }
    int32_t peak = 0;
    for (int32_t v : mix) peak = std::max(peak, std::abs(v));
    const double gain = (peak > 32767) ? 32767.0 / (double)peak : 1.0;
    result.pcm.resize(mix.size());
    for (size_t n = 0; n < mix.size(); ++n)
        result.pcm[n] = (int16_t)std::llround((double)mix[n] * gain);

    tm_total.total_ms = tm_total.vb_ms + tm_total.phon_ms + tm_total.ort_ms;
    result.timings = tm_total;
    return result;
}

CloneResult Pipeline::clone_voice(const std::string& raw_name, const char* wav_data,
                                  size_t wav_size) {
    if (!cloning_ready())
        throw PipelineError(503, "клонування голосу вимкнено (немає voice_encoder.onnx)");
    const std::string name = trim_copy(raw_name);
    if (name.empty()) throw PipelineError(400, "очікується name");
    if (!CustomVoices::valid_name(name))
        throw PipelineError(
            400, "Некоректна назва голосу: 1-40 символів (літери/цифри/пробіл/або _-)");
    if (voices.has(name))
        throw PipelineError(400, "Назва збігається з пресетом: " + name);
    if (!wav_data || wav_size == 0)
        throw PipelineError(400, "очікується аудіо WAV");

    std::lock_guard<std::mutex> clone_lk(clone_mu);

    std::vector<float> wave;
    try {
        wave = holos::decode_wav_24k(wav_data, wav_size);
    } catch (const std::exception& e) {
        throw PipelineError(400, e.what());
    }

    Timings tm;
    const auto t_enc = Clock::now();
    std::vector<float> emb;
    try {
        emb = encoder->encode(wave);
    } catch (const std::exception& e) {
        throw PipelineError(500, e.what());
    }
    tm.ort_ms = ms_since(t_enc);

    const bool existed = custom->has(name);
    try {
        custom->save(name, emb);
    } catch (const std::invalid_argument& e) {
        throw PipelineError(400, e.what());
    } catch (const std::exception& e) {
        throw PipelineError(500, e.what());
    }

    CloneResult r;
    r.voice = name;
    r.overwritten = existed;
    r.duration_sec = (double)wave.size() / (double)kSampleRate;
    r.timings = tm;
    return r;
}

std::string Pipeline::delete_voice(const std::string& raw_name) {
    if (!custom || !custom->enabled())
        throw PipelineError(503, "збереження голосів вимкнено");
    const std::string name = trim_copy(raw_name);
    if (name.empty()) throw PipelineError(400, "очікується назва голосу");
    if (voices.has(name))
        throw PipelineError(400, "пресет не можна видалити: " + name);
    bool removed = false;
    try {
        removed = custom->remove(name);
    } catch (const std::exception& e) {
        throw PipelineError(500, e.what());
    }
    if (!removed)
        throw PipelineError(404, "невідомий кастомний голос: " + name);
    return name;
}

}  // namespace holos
