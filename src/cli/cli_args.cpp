#include "cli/cli_args.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace holos::cli {

namespace {

bool contains(const std::vector<std::string>& v, const std::string& s) {
    for (const auto& x : v)
        if (x == s) return true;
    return false;
}

// Чи токен схожий на відому опцію (для діагностики відсутнього значення).
bool looks_like_option(const std::string& tok, const OptionSpec& spec) {
    if (tok.size() < 2 || tok[0] != '-') return false;
    if (tok == "-h" || tok == "--help" || tok == "--") return true;
    if (tok.rfind("--", 0) != 0) return false;
    std::string name = tok.substr(2);
    const size_t eq = name.find('=');
    if (eq != std::string::npos) name.resize(eq);
    return contains(spec.value_opts, name) || contains(spec.flag_opts, name);
}

}  // namespace

bool Parsed::has(const std::string& name) const {
    for (const auto& o : opts)
        if (o.name == name) return true;
    return false;
}

std::string Parsed::get(const std::string& name, const std::string& def) const {
    for (auto it = opts.rbegin(); it != opts.rend(); ++it)
        if (it->name == name) return it->value;
    return def;
}

Parsed parse(int argc, char** argv, const OptionSpec& spec) {
    Parsed out;
    if (argc >= 2) out.command = argv[1];

    bool end_of_opts = false;
    for (int i = 2; i < argc; ++i) {
        const std::string tok = argv[i];
        if (end_of_opts) {
            out.positional.push_back(tok);
            continue;
        }
        if (tok == "--") {
            end_of_opts = true;
            continue;
        }
        if (tok == "--help" || tok == "-h") {
            out.help = true;
            return out;
        }
        if (tok == "-" || tok.empty() || tok[0] != '-') {
            out.positional.push_back(tok);
            continue;
        }
        if (tok.rfind("--", 0) != 0) {
            throw UsageError("Невідомий параметр: " + tok);
        }

        std::string name = tok.substr(2);
        std::string eq_value;
        bool has_eq = false;
        const size_t eq = name.find('=');
        if (eq != std::string::npos) {
            eq_value = name.substr(eq + 1);
            name.resize(eq);
            has_eq = true;
        }
        if (name.empty()) throw UsageError("Невідомий параметр: " + tok);

        if (contains(spec.flag_opts, name)) {
            if (has_eq)
                throw UsageError("Параметр --" + name + " не приймає значення");
            out.opts.push_back({name, "", true});
            continue;
        }
        if (!contains(spec.value_opts, name)) {
            throw UsageError("Невідомий параметр: --" + name);
        }
        if (has_eq) {
            out.opts.push_back({name, eq_value, false});
            continue;
        }
        if (i + 1 >= argc) {
            throw UsageError("Параметр --" + name + " потребує значення");
        }
        const std::string next = argv[i + 1];
        if (looks_like_option(next, spec)) {
            throw UsageError("Параметр --" + name + " потребує значення");
        }
        out.opts.push_back({name, next, false});
        ++i;
    }
    return out;
}

int parse_int(const std::string& value, const std::string& opt_name, int min_v, int max_v) {
    if (value.empty())
        throw UsageError("Параметр --" + opt_name + " потребує цілого числа");
    errno = 0;
    char* end = nullptr;
    const long long n = std::strtoll(value.c_str(), &end, 10);
    if (errno != 0 || end == value.c_str() || *end != '\0' ||
        n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max()) {
        throw UsageError("--" + opt_name + ": очікується ціле число (отримано: '" + value + "')");
    }
    if (n < min_v || n > max_v) {
        throw UsageError("--" + opt_name + ": мусить бути в діапазоні " +
                         std::to_string(min_v) + ".." + std::to_string(max_v));
    }
    return static_cast<int>(n);
}

float parse_speed(const std::string& value) {
    if (value.empty())
        throw UsageError("--speed: очікується число (0.25-4.0)");
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(value.c_str(), &end);
    if (errno != 0 || end == value.c_str() || *end != '\0' || !std::isfinite(v)) {
        throw UsageError("--speed: очікується число (отримано: '" + value + "')");
    }
    if (!(v >= 0.25f && v <= 4.0f)) {
        throw UsageError("--speed мусить бути в діапазоні 0.25-4.0");
    }
    return v;
}

size_t parse_chunk_frames(const std::string& value) {
    if (value.empty())
        throw UsageError("--chunk-frames: очікується ціле >= 1");
    errno = 0;
    char* end = nullptr;
    const long long n = std::strtoll(value.c_str(), &end, 10);
    if (errno != 0 || end == value.c_str() || *end != '\0' || n < 1 ||
        n > std::numeric_limits<int>::max()) {
        throw UsageError("--chunk-frames: очікується ціле >= 1 (отримано: '" + value + "')");
    }
    return static_cast<size_t>(n);
}

std::string parse_vb_mode(const std::string& value, const std::string& opt_name) {
    if (value == "neural" || value == "rule" || value == "off") return value;
    throw UsageError("--" + opt_name + ": очікується neural|rule|off (отримано: '" + value + "')");
}

}  // namespace holos::cli
