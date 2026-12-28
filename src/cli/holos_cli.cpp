// holos-cli — нативний CLI HolosTTS (український TTS на ONNX Runtime).
// Команди: synth, voices, info, verbalize, phonemes, stress, clone,
// delete-voice, version, help. Див. docs/CLI.md.
#include "cli/cli_args.h"

#include "core/accentor.h"
#include "core/audio.h"
#include "core/audio_io.h"
#include "core/bundle.h"
#include "core/custom_voices.h"
#include "core/phonemize.h"
#include "core/pipeline.h"
#include "core/stress_dictionary.h"
#include "core/text_limits.h"
#include "core/utf8.h"
#include "core/verbalizer.h"
#include "core/voice_encoder.h"
#include "core/voices.h"
#ifdef HOLOS_WITH_VERBALIZER
#include "core/verbalizer_neural.h"
#endif

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
#else
#include <unistd.h>
#endif

#ifndef HOLOS_VERSION
#define HOLOS_VERSION "0.9.2"
#endif

namespace {

using holos::cli::OptionSpec;
using holos::cli::Parsed;
using holos::cli::UsageError;
using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

// ---------------------------------------------------------------------------
// Середовище / шляхи
// ---------------------------------------------------------------------------

std::string env_nonempty(const char* key) {
    const char* v = std::getenv(key);
    return v && *v ? std::string(v) : "";
}

bool env_present(const char* key) {
    return std::getenv(key) != nullptr;
}

std::string env_value(const char* key) {
    const char* v = std::getenv(key);
    return v ? std::string(v) : "";
}

std::string join_path(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    if (dir.back() == '/' || dir.back() == '\\') return dir + name;
    return dir + "/" + name;
}

std::string clean_dir(const std::string& p) {
    std::string s = p;
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

bool file_exists(const std::string& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

bool dir_exists(const std::string& p) {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

std::string trim_copy(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\n\r\f\v");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(b, e - b + 1);
}

std::filesystem::path executable_dir(const char* argv0) {
#ifdef _WIN32
    char buf[32768];
    const DWORD n = GetModuleFileNameA(nullptr, buf, static_cast<DWORD>(sizeof(buf)));
    if (n > 0 && n < sizeof(buf)) return std::filesystem::path(std::string(buf, n)).parent_path();
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t sz = sizeof(buf);
    if (_NSGetExecutablePath(buf, &sz) == 0) {
        std::error_code ec;
        auto p = std::filesystem::weakly_canonical(buf, ec);
        if (!ec) return p.parent_path();
    }
#elif defined(__linux__)
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::filesystem::path(buf).parent_path();
    }
#endif
    std::error_code ec;
    if (argv0 && *argv0) {
        auto p = std::filesystem::absolute(argv0, ec);
        if (!ec) return p.parent_path();
    }
    return {};
}

bool looks_like_models_dir(const std::string& dir) {
    if (!dir_exists(dir)) return false;
    return file_exists(join_path(dir, "stress.trie")) ||
           file_exists(join_path(join_path(dir, "holos-onnx"), "holos_onnx.json")) ||
           file_exists(join_path(dir, "holos_cpu_int8.onnx"));
}

// explicit (--models-dir) -> HOLOS_MODELS_DIR -> models/ поруч із bin/ (або cwd).
std::optional<std::string> try_resolve_models_dir(const std::string& explicit_dir,
                                                  const char* argv0) {
    if (!explicit_dir.empty()) {
        if (!dir_exists(explicit_dir))
            throw std::runtime_error("Каталог моделей не знайдено: " + explicit_dir);
        return clean_dir(explicit_dir);
    }
    if (const std::string env = env_nonempty("HOLOS_MODELS_DIR"); !env.empty()) {
        if (!dir_exists(env))
            throw std::runtime_error("Каталог моделей не знайдено (HOLOS_MODELS_DIR): " + env);
        return clean_dir(env);
    }
    std::vector<std::string> candidates;
    const auto exe = executable_dir(argv0);
    if (!exe.empty()) {
        candidates.push_back(clean_dir((exe / ".." / "models").lexically_normal().string()));
        candidates.push_back(clean_dir((exe / "models").lexically_normal().string()));
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec) {
        candidates.push_back(clean_dir((cwd / "models").lexically_normal().string()));
        candidates.push_back(clean_dir((cwd.parent_path() / "models").lexically_normal().string()));
    }
    for (const auto& c : candidates)
        if (looks_like_models_dir(c)) return c;
    for (const auto& c : candidates)
        if (dir_exists(c)) return c;
    return std::nullopt;
}

std::string resolve_models_dir(const std::string& explicit_dir, const char* argv0) {
    if (auto d = try_resolve_models_dir(explicit_dir, argv0)) return *d;
    throw std::runtime_error(
        "Не знайдено каталог моделей. Вкажіть --models-dir або HOLOS_MODELS_DIR "
        "(типово шукаємо models/ поруч із bin/)");
}

std::string default_speakers_dir(const std::string& models_dir) {
    std::error_code ec;
    const auto abs = std::filesystem::absolute(models_dir, ec);
    if (ec) return join_path(models_dir, "../speakers");
    return clean_dir((abs.parent_path() / "speakers").lexically_normal().string());
}

std::string resolve_speakers_dir(const Parsed& p, const std::optional<std::string>& models_dir) {
    if (p.has("speakers-dir")) return clean_dir(p.get("speakers-dir"));
    if (const std::string env = env_nonempty("HOLOS_SPEAKERS_DIR"); !env.empty())
        return clean_dir(env);
    if (models_dir) return default_speakers_dir(*models_dir);
    return "speakers";
}

std::string auto_verbalizer_dir(const std::string& models_dir) {
    if (models_dir.empty()) return "";
    const std::string lil = join_path(models_dir, "verbalizer/lilnormalizer-uk");
    if (file_exists(join_path(lil, "config.json"))) return lil;
    const std::string gemma = join_path(models_dir, "verbalizer/gemma-int8");
    if (file_exists(join_path(gemma, "model.onnx"))) return gemma;
    return "";
}

int resolve_threads(const Parsed& p) {
    if (p.has("threads")) return holos::cli::parse_int(p.get("threads"), "threads", 0, 1024);
    return holos::env_int_or("HOLOS_THREADS", 0);
}

holos::PipelineConfig make_config(const std::string& models_dir, int threads) {
    holos::PipelineConfig cfg;
    cfg.models_dir = models_dir;
    cfg.model_format = env_nonempty("HOLOS_MODEL_FORMAT");
    if (cfg.model_format.empty()) cfg.model_format = "auto";
    if (const std::string v = env_nonempty("HOLOS_TRIE"); !v.empty()) cfg.trie = v;
    if (const std::string v = env_nonempty("HOLOS_VOCAB"); !v.empty()) cfg.vocab = v;
    if (const std::string v = env_nonempty("HOLOS_VOICES"); !v.empty()) cfg.voices_json = v;
    if (const std::string v = env_nonempty("HOLOS_ACCENTOR"); !v.empty()) cfg.accentor = v;
    cfg.lilstressor = holos::resolve_lilstressor(models_dir);
    if (const std::string v = env_nonempty("HOLOS_VOICE_ENCODER"); !v.empty())
        cfg.voice_encoder = v;
    cfg.speakers_dir = resolve_speakers_dir(Parsed{}, models_dir);
    if (env_present("HOLOS_VERBALIZER_DIR")) cfg.verbalizer_dir = env_value("HOLOS_VERBALIZER_DIR");
    else cfg.verbalizer_dir = auto_verbalizer_dir(models_dir);
    cfg.threads = threads;
    cfg.max_text_chars = holos::env_chars_limit("HOLOS_MAX_TEXT_CHARS", 50000);
    cfg.max_nonstream_chars = holos::env_chars_limit("HOLOS_MAX_NONSTREAM_CHARS", 50000);
    return cfg;
}

void load_pipeline(holos::Pipeline& pipeline, const holos::PipelineConfig& cfg) {
    try {
        pipeline.load(cfg);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Не вдалося завантажити моделі: ") + e.what());
    }
}

// Легке читання списку пресетів (без завантаження TTS-сесій ORT).
std::vector<std::string> load_preset_names(const std::string& models_dir) {
    const std::string fmt = env_nonempty("HOLOS_MODEL_FORMAT").empty()
                                ? std::string("auto")
                                : env_nonempty("HOLOS_MODEL_FORMAT");
    const std::string onnx = holos::resolve_onnx(models_dir, fmt);
    std::error_code ec;
    if (std::filesystem::is_directory(onnx, ec) &&
        std::filesystem::is_regular_file(std::filesystem::path(onnx) / "holos_onnx.json", ec)) {
        holos::Bundle bundle(onnx);
        return bundle.voice_names();
    }
    std::string voices_json = env_nonempty("HOLOS_VOICES");
    if (voices_json.empty()) voices_json = join_path(models_dir, "voices.json");
    holos::Voices v = holos::Voices::load(voices_json);
    return v.names();
}

// ---------------------------------------------------------------------------
// Ввід/вивід
// ---------------------------------------------------------------------------

void set_binary_stdout() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
}

void set_binary_stdin() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
}

std::string read_file_all(const std::string& path) {
    if (path == "-") {
        set_binary_stdin();
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        if (std::cin.bad()) throw std::runtime_error("Помилка читання зі stdin");
        return ss.str();
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Не вдалося відкрити файл: " + path);
    std::ostringstream ss;
    ss << f.rdbuf();
    if (f.bad()) throw std::runtime_error("Помилка читання файлу: " + path);
    return ss.str();
}

std::string get_text_arg(const Parsed& p) {
    const bool has_text = p.has("text");
    const bool has_file = p.has("text-file");
    if (has_text && has_file)
        throw UsageError("Не можна одночасно використовувати --text і --text-file");
    if ((has_text || has_file) && !p.positional.empty())
        throw UsageError("Текст задано і опцією, і позиційним аргументом (виберіть одне)");
    std::string text;
    if (has_file) {
        text = read_file_all(p.get("text-file"));
    } else if (has_text) {
        text = p.get("text");
    } else {
        for (size_t i = 0; i < p.positional.size(); ++i) {
            if (i) text += ' ';
            text += p.positional[i];
        }
    }
    if (text.empty())
        throw UsageError("Не вказано текст (позиційний аргумент, --text або --text-file)");
    return text;
}

void write_stdout_all(const void* data, size_t n) {
    const char* p = static_cast<const char*>(data);
    size_t off = 0;
    while (off < n) {
        const size_t w = std::fwrite(p + off, 1, n - off, stdout);
        if (w == 0) throw std::runtime_error("Помилка запису в stdout");
        off += w;
    }
    if (std::fflush(stdout) != 0) throw std::runtime_error("Помилка запису в stdout");
}

void write_pcm16_le(FILE* f, const int16_t* pcm, size_t n) {
    if (n == 0) return;
    if constexpr (std::endian::native == std::endian::little) {
        if (std::fwrite(pcm, sizeof(int16_t), n, f) != n)
            throw std::runtime_error("Помилка запису аудіо");
    } else {
        std::vector<char> buf(n * 2);
        for (size_t i = 0; i < n; ++i) {
            const uint16_t v = static_cast<uint16_t>(pcm[i]);
            buf[i * 2] = static_cast<char>(v & 0xFF);
            buf[i * 2 + 1] = static_cast<char>((v >> 8) & 0xFF);
        }
        if (std::fwrite(buf.data(), 1, buf.size(), f) != buf.size())
            throw std::runtime_error("Помилка запису аудіо");
    }
}

// Потоковий/файловий вивід аудіо. Для WAV пише стрімовий заголовок
// (0xFFFFFFFF) на старті; для файлу в кінці патчить точні розміри.
class AudioOutput {
public:
    AudioOutput(const std::string& path, bool wav) : path_(path), wav_(wav) {
        if (path == "-") {
            set_binary_stdout();
            f_ = stdout;
            is_stdout_ = true;
        } else {
            f_ = std::fopen(path.c_str(), "wb");
            if (!f_) throw std::runtime_error("Не вдалося відкрити файл для запису: " + path);
            owns_ = true;
        }
        if (wav_) {
            const auto hdr = holos::wav_stream_header(holos::kSampleRate);
            header_len_ = hdr.size();
            write_bytes(hdr.data(), hdr.size());
        }
    }

    ~AudioOutput() { close(); }
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    bool write_pcm(const int16_t* pcm, size_t n) {
        if (failed_ || n == 0) return !failed_;
        if constexpr (std::endian::native == std::endian::little) {
            const size_t want = n * sizeof(int16_t);
            const size_t got = std::fwrite(pcm, 1, want, f_);
            if (got != want) {
                failed_ = true;
                return false;
            }
            bytes_ += got;
        } else {
            std::vector<char> buf(n * 2);
            for (size_t i = 0; i < n; ++i) {
                const uint16_t v = static_cast<uint16_t>(pcm[i]);
                buf[i * 2] = static_cast<char>(v & 0xFF);
                buf[i * 2 + 1] = static_cast<char>((v >> 8) & 0xFF);
            }
            if (!write_bytes(buf.data(), buf.size())) return false;
        }
        return true;
    }

    void finish() {
        if (failed_ || !wav_) return;
        const size_t data_bytes = bytes_ - header_len_;
        if (!is_stdout_) {
            const auto hdr = holos::wav_header_bytes(holos::kSampleRate, data_bytes);
            if (std::fseek(f_, 0, SEEK_SET) == 0) {
                if (std::fwrite(hdr.data(), 1, hdr.size(), f_) != hdr.size()) failed_ = true;
                std::fseek(f_, 0, SEEK_END);
            }
        }
        if (std::fflush(f_) != 0) failed_ = true;
    }

    void close() {
        if (!f_) return;
        if (owns_) {
            if (std::fclose(f_) != 0) failed_ = true;
        } else {
            if (std::fflush(f_) != 0) failed_ = true;
        }
        f_ = nullptr;
    }

    bool failed() const { return failed_; }
    size_t data_bytes() const { return bytes_ >= header_len_ ? bytes_ - header_len_ : 0; }
    const std::string& path() const { return path_; }

private:
    bool write_bytes(const void* data, size_t n) {
        if (failed_) return false;
        if (n == 0) return true;
        const size_t got = std::fwrite(data, 1, n, f_);
        if (got != n) {
            failed_ = true;
            return false;
        }
        bytes_ += got;
        return true;
    }

    std::string path_;
    FILE* f_ = nullptr;
    bool owns_ = false;
    bool is_stdout_ = false;
    bool wav_ = false;
    bool failed_ = false;
    size_t header_len_ = 0;
    size_t bytes_ = 0;
};

void write_audio_file(const std::string& path, const void* data, size_t n) {
    if (path == "-") {
        set_binary_stdout();
        write_stdout_all(data, n);
        return;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) throw std::runtime_error("Не вдалося відкрити файл для запису: " + path);
    const size_t got = std::fwrite(data, 1, n, f);
    const bool ok = (got == n) && (std::fflush(f) == 0);
    const bool closed = (std::fclose(f) == 0);
    if (!ok || !closed) throw std::runtime_error("Помилка запису файлу: " + path);
}

void print_metrics(const holos::Timings& tm, double audio_sec) {
    const double rtf = (tm.total_ms > 0 && audio_sec > 0)
                           ? (tm.total_ms / 1000.0) / audio_sec
                           : 0.0;
    std::fprintf(stderr,
                 "[metrics] cmd=synth parts=%d vb_ms=%.1f phon_ms=%.1f ort_ms=%.1f "
                 "ttfb_ms=%.1f total_ms=%.1f audio_s=%.3f rtf=%.3f\n",
                 tm.parts, tm.vb_ms, tm.phon_ms, tm.ort_ms, tm.ttfb_ms, tm.total_ms,
                 audio_sec, rtf);
}

void print_summary(size_t samples, const std::string& out_path, bool stream) {
    const double sec = static_cast<double>(samples) / holos::kSampleRate;
    std::fprintf(stderr, "[holos]%s %zu samples (%.2fs) @ %d Hz -> %s\n",
                 stream ? " stream:" : "", samples, sec, holos::kSampleRate,
                 out_path == "-" ? "stdout" : out_path.c_str());
}

// ---------------------------------------------------------------------------
// Довідка
// ---------------------------------------------------------------------------

const char* kVersion = HOLOS_VERSION;

void print_usage(std::ostream& os) {
    os << "holos-cli " << kVersion << " — український TTS (HolosTTS core)\n"
       << "\n"
       << "Використання:\n"
       << "  holos-cli <команда> [опції] [аргументи]\n"
       << "\n"
       << "Команди:\n"
       << "  synth         Синтезувати текст у WAV/PCM (є --stream)\n"
       << "  voices        Показати доступні голоси (пресети й клоновані)\n"
       << "  info          Показати стан рушія та моделей\n"
       << "  verbalize     Розгорнути цифри/дати/час у слова\n"
       << "  phonemes      Текст -> фонеми\n"
       << "  stress        Текст -> наголоси (U+0301)\n"
       << "  clone         Створити клонований голос із WAV\n"
       << "  delete-voice  Видалити клонований голос\n"
       << "  version       Версія\n"
       << "  help          Ця довідка (help <команда> — деталі)\n"
       << "\n"
       << "Спільні опції:\n"
       << "  --models-dir DIR  Каталог моделей (типово HOLOS_MODELS_DIR або models/ поруч із bin/)\n"
       << "  --threads N       Кількість потоків ORT (типово HOLOS_THREADS або авто)\n"
       << "  -h, --help        Довідка (у т.ч. для окремої команди)\n"
       << "\n"
       << "Приклади:\n"
       << "  holos-cli synth \"Привіт, як справи?\" --voice <назва> --out привіт.wav\n"
       << "  holos-cli synth --stream \"Привіт\" > audio.pcm\n"
       << "  holos-cli synth --stream --out stream.wav \"Довгий текст...\"\n"
       << "  holos-cli clone --name \"Мій голос\" sample.wav\n"
       << "  holos-cli delete-voice --name \"Мій голос\"\n";
}

void print_synth_help(std::ostream& os) {
    os << "Використання: holos-cli synth [опції] <текст>\n"
       << "\n"
       << "Опції:\n"
       << "  --text TEXT              Текст для синтезу (або позиційні аргументи)\n"
       << "  --text-file FILE         Читати текст із файлу ('-' = stdin)\n"
       << "  --voice NAME             Голос: пресет, клонований або OpenAI-аліас\n"
       << "  --speed X                Швидкість 0.25-4.0 (типово 1.0)\n"
       << "  --raw-stress             Не додавати автонаголос (у тексті вже є +/U+0301)\n"
       << "  --auto-verbalize MODE    neural|rule|off (типово neural)\n"
       << "  --out PATH               Вихідний файл або '-' (типово holos.wav)\n"
       << "  --format wav|pcm         Формат виводу (типово wav; для --stream у stdout — pcm)\n"
       << "  --stream                 Потоковий синтез: PCM16LE 24 кГц mono / потоковий WAV\n"
       << "  --chunk-frames N         Розмір чанка стрімінгу (<= максимуму з маніфесту)\n"
       << "  --metrics                Вивести метрики (TTFB/RTF) у stderr\n"
       << "  --models-dir DIR         Каталог моделей\n"
       << "  --threads N              Кількість потоків ORT\n"
       << "  -h, --help               Ця довідка\n"
       << "\n"
       << "Примітки:\n"
       << "  * --stream у stdout типово віддає raw PCM16LE (24 кГц mono); логи — у stderr.\n"
       << "  * --stream --out file.wav пише потоковий WAV і патчить розміри в кінці.\n"
       << "  * --stream --out - --format wav віддає WAV із невідомими розмірами (0xFFFFFFFF).\n";
}

void print_voices_help(std::ostream& os) {
    os << "Використання: holos-cli voices [--json] [--models-dir DIR]\n"
       << "  Показує пресети, клоновані голоси та типовий голос.\n";
}

void print_info_help(std::ostream& os) {
    os << "Використання: holos-cli info [--json] [--models-dir DIR] [--threads N]\n"
       << "  Показує версію, провайдер, формат моделі, стрімінг, голоси, клонування, verbalizer.\n";
}

void print_verbalize_help(std::ostream& os) {
    os << "Використання: holos-cli verbalize [--mode neural|rule|off] [опції] <текст>\n"
       << "  --mode MODE              neural|rule|off (типово neural; без моделі — rule)\n"
       << "  --raw                    Чистий вихід моделі без HolosTTS-обгортки (для lilnormalizer-uk)\n"
       << "  --text TEXT | --text-file FILE   Джерело тексту\n"
       << "  --verbalizer-dir DIR     Каталог neural verbalizer (типово HOLOS_VERBALIZER_DIR)\n"
       << "  --models-dir DIR         Каталог моделей (для автопошуку verbalizer)\n";
}

void print_phonemes_help(std::ostream& os) {
    os << "Використання: holos-cli phonemes [--raw-stress] [опції] <текст>\n"
       << "  Виводить фонеми (по рядку на речення/частину).\n"
       << "  --raw-stress             Не додавати автонаголос\n"
       << "  --text TEXT | --text-file FILE   Джерело тексту\n"
       << "  --models-dir DIR         Каталог моделей\n";
}

void print_stress_help(std::ostream& os) {
    os << "Використання: holos-cli stress [опції] <текст>\n"
       << "  Виводить текст із наголосами (U+0301) через словник + контекстну модель lilstressor-uk.\n"
       << "  --text TEXT | --text-file FILE   Джерело тексту\n"
       << "  --models-dir DIR         Каталог моделей\n";
}

void print_clone_help(std::ostream& os) {
    os << "Використання: holos-cli clone --name NAME [опції] <wav-файл | ->\n"
       << "  Створює клонований голос (speakers/<name>.npy) без завантаження TTS-моделей.\n"
       << "  --name NAME              Назва голосу (1-40 символів: літери/цифри/пробіл/_/-)\n"
       << "  --force                  Перезаписати наявний голос\n"
       << "  --speakers-dir DIR       Каталог голосів (типово HOLOS_SPEAKERS_DIR або ../speakers)\n"
       << "  --voice-encoder FILE     Шлях до voice_encoder.onnx\n"
       << "  --models-dir DIR         Каталог моделей (для voice_encoder.onnx і перевірки пресетів)\n"
       << "  --threads N              Кількість потоків ORT\n"
       << "  WAV: будь-яка частота/формат PCM16/24/32/float, до 16 МБ / 60 с; '-' = stdin.\n";
}

void print_delete_help(std::ostream& os) {
    os << "Використання: holos-cli delete-voice --name NAME [опції]\n"
       << "  --name NAME              Назва клонованого голосу (можна позиційно)\n"
       << "  --speakers-dir DIR       Каталог голосів\n"
       << "  --models-dir DIR         Каталог моделей (щоб не дати видалити пресет)\n";
}

void print_command_help(const std::string& cmd) {
    if (cmd == "synth") print_synth_help(std::cout);
    else if (cmd == "voices") print_voices_help(std::cout);
    else if (cmd == "info") print_info_help(std::cout);
    else if (cmd == "verbalize") print_verbalize_help(std::cout);
    else if (cmd == "phonemes") print_phonemes_help(std::cout);
    else if (cmd == "stress") print_stress_help(std::cout);
    else if (cmd == "clone") print_clone_help(std::cout);
    else if (cmd == "delete-voice") print_delete_help(std::cout);
    else print_usage(std::cout);
}

// ---------------------------------------------------------------------------
// Команди
// ---------------------------------------------------------------------------

int cmd_synth(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"text", "text-file", "voice", "speed", "auto-verbalize", "out",
                       "format", "chunk-frames", "models-dir", "threads"};
    spec.flag_opts = {"raw-stress", "stream", "metrics"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_synth_help(std::cout);
        return 0;
    }

    const bool stream = p.has("stream");
    const bool metrics = p.has("metrics");
    const bool raw_stress = p.has("raw-stress");
    const float speed = p.has("speed") ? holos::cli::parse_speed(p.get("speed")) : 1.0f;

    holos::VbMode vb_mode = holos::VbMode::Neural;
    if (p.has("auto-verbalize")) {
        const std::string m = holos::cli::parse_vb_mode(p.get("auto-verbalize"));
        vb_mode = m == "rule" ? holos::VbMode::Rule
                  : m == "off" ? holos::VbMode::Off
                               : holos::VbMode::Neural;
    }

    std::string format = p.has("format") ? p.get("format") : "";
    if (!format.empty()) {
        if (format != "wav" && format != "pcm")
            throw UsageError("--format: очікується wav|pcm (отримано: '" + format + "')");
    }
    std::string out = p.has("out") ? p.get("out") : "";
    if (out.empty() && stream) out = "-";
    if (format.empty()) {
        // Типово: wav; для --stream у stdout — raw PCM; --out *.pcm — raw PCM.
        bool out_is_pcm = false;
        if (out.size() >= 4) {
            std::string ext = out.substr(out.size() - 4);
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            out_is_pcm = (ext == ".pcm");
        }
        if (stream && out == "-") format = "pcm";
        else if (out_is_pcm) format = "pcm";
        else format = "wav";
    }
    if (out.empty()) out = (format == "pcm") ? "holos.pcm" : "holos.wav";

    size_t chunk_frames = 0;
    if (p.has("chunk-frames")) {
        if (!stream) throw UsageError("--chunk-frames можна використовувати лише разом із --stream");
        chunk_frames = holos::cli::parse_chunk_frames(p.get("chunk-frames"));
    }

    const int threads = resolve_threads(p);
    const std::string text = get_text_arg(p);
    const std::string models_dir = resolve_models_dir(p.get("models-dir"), argv0);
    const holos::PipelineConfig cfg = make_config(models_dir, threads);

    const size_t max_chars = stream ? cfg.max_text_chars : cfg.max_nonstream_chars;
    if (max_chars > 0) {
        const size_t chars = holos::utf8::len(text);
        if (chars > max_chars)
            throw std::runtime_error("Текст задовгий: " + std::to_string(chars) +
                                     " символів (максимум " + std::to_string(max_chars) + ")");
    }

    holos::Pipeline pipeline;
    load_pipeline(pipeline, cfg);

    const std::string voice_req = p.get("voice");
    const std::string voice = pipeline.pick_voice(voice_req);
    if (voice.empty()) {
        if (voice_req.empty()) {
            throw std::runtime_error("Немає доступних голосів (перевірте models/voices.npz або voices.json)");
        }
        std::string avail;
        for (const auto& n : pipeline.all_voice_names()) {
            if (!avail.empty()) avail += ", ";
            avail += n;
        }
        throw std::runtime_error("Невідомий голос: " + voice_req +
                                 (avail.empty() ? "" : " (доступні: " + avail + ")"));
    }

    if (chunk_frames > 0) {
        if (auto max_cf = pipeline.synth->stream_chunk_frames()) {
            if (chunk_frames > *max_cf) {
                throw UsageError("--chunk-frames " + std::to_string(chunk_frames) +
                                 " перевищує максимум " + std::to_string(*max_cf) +
                                 " із маніфесту моделі");
            }
        }
    }

    if (!stream) {
        const auto t0 = Clock::now();
        holos::Timings tm;
        std::string vtext;
        const auto pcm = pipeline.synthesize_pcm(text, voice, speed, raw_stress, vb_mode, &tm,
                                                 &vtext);
        tm.total_ms = ms_since(t0);
        if (pcm.empty()) throw std::runtime_error("Синтез не дав аудіо (перевірте текст)");

        if (format == "wav") {
            const auto bytes = holos::wav_bytes(pcm, holos::kSampleRate);
            write_audio_file(out, bytes.data(), bytes.size());
        } else {
            std::vector<char> raw(pcm.size() * 2);
            for (size_t i = 0; i < pcm.size(); ++i) {
                const uint16_t v = static_cast<uint16_t>(pcm[i]);
                raw[i * 2] = static_cast<char>(v & 0xFF);
                raw[i * 2 + 1] = static_cast<char>((v >> 8) & 0xFF);
            }
            write_audio_file(out, raw.data(), raw.size());
        }
        print_summary(pcm.size(), out, false);
        if (metrics) print_metrics(tm, static_cast<double>(pcm.size()) / holos::kSampleRate);
        return 0;
    }

    // --stream
    AudioOutput output(out, format == "wav");
    holos::Timings tm;
    bool cancelled = false;
    const double duration = pipeline.synthesize_stream(
        text, voice, speed, raw_stress, vb_mode,
        [&](const int16_t* pcm, size_t n) { return output.write_pcm(pcm, n); },
        &tm, nullptr, nullptr, &cancelled, chunk_frames);
    if (output.failed()) {
        output.close();
        throw std::runtime_error("Помилка запису в " + (out == "-" ? std::string("stdout") : out));
    }
    if (duration <= 0.0 || output.data_bytes() == 0) {
        output.close();
        throw std::runtime_error("Синтез не дав аудіо (перевірте текст)");
    }
    output.finish();
    if (output.failed()) {
        output.close();
        throw std::runtime_error("Помилка запису в " + (out == "-" ? std::string("stdout") : out));
    }
    const size_t samples = output.data_bytes() / sizeof(int16_t);
    output.close();
    if (output.failed())
        throw std::runtime_error("Помилка запису в " + (out == "-" ? std::string("stdout") : out));

    print_summary(samples, out, true);
    if (metrics) print_metrics(tm, static_cast<double>(samples) / holos::kSampleRate);
    return 0;
}

int cmd_voices(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"models-dir"};
    spec.flag_opts = {"json"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_voices_help(std::cout);
        return 0;
    }
    if (!p.positional.empty())
        throw UsageError("Зайвий аргумент: " + p.positional.front());

    const std::string models_dir = resolve_models_dir(p.get("models-dir"), argv0);
    const auto models_opt = std::optional<std::string>(models_dir);
    std::vector<std::string> presets;
    try {
        presets = load_preset_names(models_dir);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Не вдалося прочитати пресети голосів: ") + e.what());
    }
    const std::string speakers_dir = resolve_speakers_dir(p, models_opt);
    holos::CustomVoices custom(speakers_dir);
    const auto custom_names = custom.names();

    std::string encoder_path = env_nonempty("HOLOS_VOICE_ENCODER");
    if (encoder_path.empty()) encoder_path = join_path(models_dir, "voice_encoder.onnx");
    holos::VoiceEncoder enc(encoder_path, 0);
    const bool cloning = enc.ready() && !speakers_dir.empty();

    std::vector<std::string> all = presets;
    for (const auto& n : custom_names)
        if (std::find(all.begin(), all.end(), n) == all.end()) all.push_back(n);

    if (p.has("json")) {
        nlohmann::json j;
        j["default"] = presets.empty() ? "" : presets.front();
        j["presets"] = presets;
        j["custom"] = custom_names;
        j["voices"] = all;
        j["cloning"] = cloning;
        std::cout << j.dump() << "\n";
        return 0;
    }

    std::cout << "presets (" << presets.size() << "):\n";
    for (const auto& n : presets) std::cout << "  " << n << "\n";
    std::cout << "custom (" << custom_names.size() << "):\n";
    for (const auto& n : custom_names) std::cout << "  " << n << "\n";
    std::cout << "default: " << (presets.empty() ? "" : presets.front()) << "\n";
    return 0;
}

int cmd_info(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"models-dir", "threads"};
    spec.flag_opts = {"json"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_info_help(std::cout);
        return 0;
    }
    if (!p.positional.empty())
        throw UsageError("Зайвий аргумент: " + p.positional.front());

    const int threads = resolve_threads(p);
    const std::string models_dir = resolve_models_dir(p.get("models-dir"), argv0);
    const holos::PipelineConfig cfg = make_config(models_dir, threads);
    holos::Pipeline pipeline;
    load_pipeline(pipeline, cfg);

    const bool bundle = pipeline.synth && pipeline.synth->mode() == holos::SynthesizerMode::Bundle;
    nlohmann::json j;
    j["status"] = "ok";
    j["engine"] = "holos-tts-core-native";
    j["version"] = kVersion;
    j["provider"] = pipeline.provider();
    j["model_format"] = bundle ? "bundle" : "legacy";
    j["threads"] = pipeline.synth ? pipeline.synth->intra_threads() : 0;
    const bool lil_ready = pipeline.phonemizer && pipeline.phonemizer->lilstressor_loaded();
    j["stress"] = lil_ready ? "dictionary-lilstressor" : "dictionary-accentor";
    j["lilstressor_loaded"] = lil_ready;
    j["voices"] = pipeline.preset_voice_names().size();
    j["custom_voices"] = pipeline.custom_voice_names().size();
    j["cloning"] = pipeline.cloning_ready();
    j["verbalizer"] = pipeline.verbalizer_summary();
    j["max_text_chars"] = cfg.max_text_chars;
    j["max_nonstream_chars"] = cfg.max_nonstream_chars;
    if (bundle) {
        if (auto sr = pipeline.synth->sample_rate()) j["sample_rate"] = *sr;
        if (auto spf = pipeline.synth->samples_per_frame()) j["samples_per_frame"] = *spf;
        if (auto mf = pipeline.synth->max_frames()) j["max_frames"] = *mf;
        j["streaming"] = pipeline.synth->is_streaming_supported();
        if (auto cf = pipeline.synth->stream_chunk_frames()) j["chunk_frames_max"] = *cf;
    } else {
        j["streaming"] = false;
    }
    const auto& pcfg = pipeline.config();
    j["models_dir"] = pcfg.models_dir;
    j["onnx"] = pcfg.onnx;
    j["trie"] = pcfg.trie;
    j["accentor"] = pcfg.accentor;
    j["lilstressor"] = pcfg.lilstressor;
    j["voice_encoder"] = pcfg.voice_encoder;
    j["speakers_dir"] = pcfg.speakers_dir;
    j["verbalizer_dir"] = pcfg.verbalizer_dir;
    j["user_stress_path"] = pipeline.user_stress_path();

    if (p.has("json")) {
        std::cout << j.dump() << "\n";
        return 0;
    }
    std::cout << "holos-cli " << kVersion << "\n";
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (it.key() == "status" || it.key() == "engine" || it.key() == "version") continue;
        std::cout << it.key() << ": ";
        if (it->is_boolean()) std::cout << (it->get<bool>() ? "true" : "false");
        else if (it->is_string()) std::cout << it->get<std::string>();
        else std::cout << it->dump();
        std::cout << "\n";
    }
    return 0;
}

int cmd_verbalize(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"text", "text-file", "mode", "models-dir", "verbalizer-dir"};
    spec.flag_opts = {"raw"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_verbalize_help(std::cout);
        return 0;
    }
    const bool raw = p.has("raw");
    const std::string mode = p.has("mode") ? holos::cli::parse_vb_mode(p.get("mode"), "mode")
                                           : "neural";
    const std::string text = get_text_arg(p);
    if (mode == "off") {
        std::cout << text << "\n";
        return 0;
    }
    if (mode == "rule") {
        std::cout << holos::verbalize(text) << "\n";
        return 0;
    }

    std::string out;
    bool neural_used = false;
#ifdef HOLOS_WITH_VERBALIZER
    std::string vdir;
    if (p.has("verbalizer-dir")) {
        vdir = p.get("verbalizer-dir");
    } else if (env_present("HOLOS_VERBALIZER_DIR")) {
        vdir = env_value("HOLOS_VERBALIZER_DIR");
    } else if (auto md = try_resolve_models_dir(p.get("models-dir"), argv0)) {
        vdir = auto_verbalizer_dir(*md);
    }
    if (!vdir.empty()) {
        auto neural = holos::make_neural_verbalizer(vdir);
        if (neural && neural->ready()) {
            out = raw ? neural->verbalize_raw(text) : neural->verbalize(text);
            neural_used = true;
        }
    }
#else
    (void)argv0;
#endif
    if (!neural_used) {
        std::fprintf(stderr,
                     "[holos] neural verbalizer недоступний; використано rule-based\n");
        out = holos::verbalize(text);
    }
    std::cout << out << "\n";
    return 0;
}

// Спільний пошук trie + accentor для phonemes/stress (без TTS-моделей).
struct TextModelPaths {
    std::string trie;
    std::string accentor;
    std::string lilstressor;
};

TextModelPaths resolve_text_model_paths(const Parsed& p, const char* argv0) {
    TextModelPaths paths;
    std::optional<std::string> md;
    paths.trie = env_nonempty("HOLOS_TRIE");
    if (paths.trie.empty()) {
        md = resolve_models_dir(p.get("models-dir"), argv0);
        paths.trie = join_path(*md, "stress.trie");
    }
    if (!file_exists(paths.trie))
        throw std::runtime_error("Не знайдено словник наголосів: " + paths.trie);
    paths.accentor = env_nonempty("HOLOS_ACCENTOR");
    if (paths.accentor.empty()) {
        if (!md) md = try_resolve_models_dir(p.get("models-dir"), argv0);
        if (md) paths.accentor = join_path(*md, "accentor-lite.onnx");
    }
    if (!paths.accentor.empty() && !file_exists(paths.accentor)) paths.accentor.clear();
    paths.lilstressor = holos::resolve_lilstressor(md ? *md : "");
    return paths;
}

int cmd_phonemes(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"text", "text-file", "models-dir"};
    spec.flag_opts = {"raw-stress"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_phonemes_help(std::cout);
        return 0;
    }
    const std::string text = get_text_arg(p);
    const TextModelPaths paths = resolve_text_model_paths(p, argv0);
    try {
        holos::Phonemizer ph(paths.trie, paths.accentor, paths.lilstressor);
        for (const auto& part : ph.phonemize(text, p.has("raw-stress"))) {
            std::cout << part << "\n";
        }
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Помилка фонемізації: ") + e.what());
    }
    return 0;
}

int cmd_stress(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"text", "text-file", "models-dir"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_stress_help(std::cout);
        return 0;
    }
    const std::string text = get_text_arg(p);
    const TextModelPaths paths = resolve_text_model_paths(p, argv0);
    try {
        holos::StressDictionary dict(paths.trie, holos::default_user_stress_path(paths.trie));
        std::unique_ptr<holos::Accentor> accentor;
        if (!paths.accentor.empty()) {
            try {
                accentor = std::make_unique<holos::Accentor>(paths.accentor);
            } catch (...) {
                accentor.reset();
            }
        }
        std::unique_ptr<holos::LilStressor> lil;
        if (!paths.lilstressor.empty()) {
            try {
                lil = std::make_unique<holos::LilStressor>(paths.lilstressor);
            } catch (...) {
                lil.reset();
            }
        }
        std::cout << holos::stress_text(dict, accentor.get(), lil.get(), text) << "\n";
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Помилка наголосу: ") + e.what());
    }
    return 0;
}

int cmd_clone(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"name", "models-dir", "speakers-dir", "voice-encoder", "threads"};
    spec.flag_opts = {"force"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_clone_help(std::cout);
        return 0;
    }
    if (p.positional.empty())
        throw UsageError("Вкажіть WAV-файл (або '-' для читання зі stdin)");
    if (p.positional.size() > 1)
        throw UsageError("Зайвий аргумент: " + p.positional[1]);
    if (!p.has("name")) throw UsageError("Потрібно --name <назва>");
    const std::string name = trim_copy(p.get("name"));
    if (name.empty()) throw UsageError("Потрібно --name <назва>");
    if (!holos::CustomVoices::valid_name(name))
        throw UsageError(
            "Некоректна назва голосу: 1-40 символів (літери/цифри/пробіл/або _-)");
    const bool force = p.has("force");
    const int threads = resolve_threads(p);

    std::optional<std::string> models_dir;
    if (p.has("models-dir")) {
        models_dir = resolve_models_dir(p.get("models-dir"), argv0);
    } else {
        models_dir = try_resolve_models_dir("", argv0);
    }
    const std::string speakers_dir = resolve_speakers_dir(p, models_dir);
    if (speakers_dir.empty())
        throw std::runtime_error("збереження голосів вимкнено (порожній каталог speakers)");

    std::string encoder_path = p.has("voice-encoder") ? p.get("voice-encoder") : "";
    if (encoder_path.empty()) encoder_path = env_nonempty("HOLOS_VOICE_ENCODER");
    if (encoder_path.empty() && models_dir)
        encoder_path = join_path(*models_dir, "voice_encoder.onnx");
    if (encoder_path.empty() || !file_exists(encoder_path)) {
        throw std::runtime_error(
            "Клонування недоступне: не знайдено voice_encoder.onnx" +
            (encoder_path.empty() ? std::string() : " (" + encoder_path + ")") +
            ". Вкажіть --voice-encoder або HOLOS_VOICE_ENCODER.");
    }

    // Конфлікт із пресетом (перевірка легко читає голоси, без TTS-сесій ORT).
    if (models_dir) {
        try {
            const auto presets = load_preset_names(*models_dir);
            if (std::find(presets.begin(), presets.end(), name) != presets.end())
                throw UsageError("Назва збігається з пресетом: " + name);
        } catch (const UsageError&) {
            throw;
        } catch (const std::exception& e) {
            std::fprintf(stderr,
                         "[holos] попередження: не вдалося перевірити пресети голосів: %s\n",
                         e.what());
        }
    }

    holos::CustomVoices custom(speakers_dir);
    if (custom.has(name) && !force)
        throw std::runtime_error("Голос уже існує: " + name +
                                 " (використайте --force для перезапису)");
    const bool existed = custom.has(name);

    const std::string wav_path = p.positional[0];
    const std::string wav = read_file_all(wav_path);
    if (wav.empty()) throw std::runtime_error("Порожній WAV-файл");

    std::vector<float> wave;
    try {
        wave = holos::decode_wav_24k(wav.data(), wav.size());
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Некоректний WAV: ") + e.what());
    }
    if (wave.empty()) throw std::runtime_error("Некоректний WAV: немає аудіоданих");

    holos::VoiceEncoder encoder(encoder_path, threads);
    if (!encoder.ready())
        throw std::runtime_error("Клонування недоступне: voice_encoder.onnx не читається");
    std::vector<float> emb;
    const auto t0 = Clock::now();
    try {
        emb = encoder.encode(wave);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Помилка енкодера голосу: ") + e.what());
    }
    const double encode_ms = ms_since(t0);
    try {
        custom.save(name, emb);
    } catch (const std::invalid_argument& e) {
        throw UsageError(e.what());
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Не вдалося зберегти голос: ") + e.what());
    }

    const std::string out_path = join_path(speakers_dir, name + ".npy");
    const double duration_sec = static_cast<double>(wave.size()) / holos::kSampleRate;
    std::fprintf(stderr,
                 "[holos] голос '%s' збережено: %s (%.2f с аудіо%s, encode %.1f мс)\n",
                 name.c_str(), out_path.c_str(), duration_sec, existed ? ", перезаписано" : "",
                 encode_ms);
    return 0;
}

int cmd_delete_voice(int argc, char** argv, const char* argv0) {
    OptionSpec spec;
    spec.value_opts = {"name", "models-dir", "speakers-dir"};
    const Parsed p = holos::cli::parse(argc, argv, spec);
    if (p.help) {
        print_delete_help(std::cout);
        return 0;
    }
    if (p.has("name") && !p.positional.empty())
        throw UsageError("Назву задано і --name, і позиційно (виберіть одне)");
    if (p.positional.size() > 1) throw UsageError("Зайвий аргумент: " + p.positional[1]);
    std::string name;
    if (p.has("name")) name = p.get("name");
    else if (!p.positional.empty()) name = p.positional[0];
    else throw UsageError("Потрібно --name <назва>");
    name = trim_copy(name);
    if (name.empty()) throw UsageError("Потрібно --name <назва>");

    std::optional<std::string> models_dir;
    if (p.has("models-dir")) {
        models_dir = resolve_models_dir(p.get("models-dir"), argv0);
    } else {
        try {
            models_dir = try_resolve_models_dir("", argv0);
        } catch (const std::exception&) {
            models_dir.reset();
        }
    }
    if (models_dir) {
        try {
            const auto presets = load_preset_names(*models_dir);
            if (std::find(presets.begin(), presets.end(), name) != presets.end())
                throw std::runtime_error("пресет не можна видалити: " + name);
        } catch (const std::runtime_error& e) {
            if (std::string(e.what()).rfind("пресет не можна видалити:", 0) == 0) throw;
        } catch (const std::exception&) {
            // моделі TTS відсутні — перевірку пресетів пропускаємо
        }
    }

    const std::string speakers_dir = resolve_speakers_dir(p, models_dir);
    holos::CustomVoices custom(speakers_dir);
    if (!custom.enabled()) throw std::runtime_error("збереження голосів вимкнено");
    bool removed = false;
    try {
        removed = custom.remove(name);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Не вдалося видалити голос: ") + e.what());
    }
    if (!removed) throw std::runtime_error("невідомий кастомний голос: " + name);
    std::fprintf(stderr, "[holos] голос '%s' видалено\n", name.c_str());
    return 0;
}

}  // namespace

int run_cli(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    try {
        if (argc < 2) {
            print_usage(std::cerr);
            return 2;
        }
        const std::string cmd = argv[1];
        if (cmd == "help" || cmd == "--help" || cmd == "-h") {
            if (cmd == "help" && argc >= 3) {
                print_command_help(argv[2]);
            } else {
                print_usage(std::cout);
            }
            return 0;
        }
        if (cmd == "version" || cmd == "--version") {
            if (argc > 2) throw UsageError("Зайвий аргумент: " + std::string(argv[2]));
            std::cout << kVersion << "\n";
            return 0;
        }
        const char* argv0 = argv[0];
        if (cmd == "synth") return cmd_synth(argc, argv, argv0);
        if (cmd == "voices") return cmd_voices(argc, argv, argv0);
        if (cmd == "info") return cmd_info(argc, argv, argv0);
        if (cmd == "verbalize") return cmd_verbalize(argc, argv, argv0);
        if (cmd == "phonemes") return cmd_phonemes(argc, argv, argv0);
        if (cmd == "stress") return cmd_stress(argc, argv, argv0);
        if (cmd == "clone") return cmd_clone(argc, argv, argv0);
        if (cmd == "delete-voice") return cmd_delete_voice(argc, argv, argv0);
        std::cerr << "Невідома команда: " << cmd << "\n\n";
        print_usage(std::cerr);
        return 2;
    } catch (const UsageError& e) {
        std::cerr << "Помилка: " << e.what() << "\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "Помилка: " << e.what() << "\n";
        return 1;
    }
}

int main(int argc, char** argv) {
#ifdef _WIN32
    // MSVC передає argv у кодовій сторінці системи (cp1252 тощо), що псує
    // кирилицю. Беремо справжній Unicode-рядок командного рядка й кодуємо UTF-8.
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        std::vector<std::string> args;
        args.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0,
                                              nullptr, nullptr);
            std::string s;
            if (n > 1) {
                s.assign(static_cast<size_t>(n), '\0');
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), n, nullptr,
                                    nullptr);
                s.resize(static_cast<size_t>(n - 1));
            }
            args.push_back(std::move(s));
        }
        LocalFree(wargv);
        std::vector<char*> ptrs;
        ptrs.reserve(args.size());
        for (auto& a : args) ptrs.push_back(a.data());
        return run_cli(static_cast<int>(ptrs.size()), ptrs.data());
    }
#endif
    return run_cli(argc, argv);
}
