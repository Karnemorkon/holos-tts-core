#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace holos::cli {

// Помилка використання CLI (невірні/невідомі аргументи) -> exit code 2.
class UsageError : public std::runtime_error {
public:
    explicit UsageError(const std::string& msg) : std::runtime_error(msg) {}
};

// Опис допустимих опцій команди (імена без провідних "--").
struct OptionSpec {
    std::vector<std::string> value_opts;
    std::vector<std::string> flag_opts;
};

struct Parsed {
    struct Opt {
        std::string name;
        std::string value;
        bool is_flag = false;
    };
    std::string command;
    std::vector<Opt> opts;
    std::vector<std::string> positional;
    bool help = false;

    bool has(const std::string& name) const;
    // Останнє значення опції (last wins) або def.
    std::string get(const std::string& name, const std::string& def = "") const;
};

// Розбирає argv[1..] (argv[1] — команда, далі опції/позиційні аргументи).
// Підтримуються "--opt value", "--opt=value", "--" (кінець опцій), "-h"/"--help".
// Невідомі опції, відсутні значення, значення у flag-опцій -> UsageError.
Parsed parse(int argc, char** argv, const OptionSpec& spec);

// Строгі парсери значень опцій (кидають UsageError з українським текстом).
int parse_int(const std::string& value, const std::string& opt_name, int min_v, int max_v);
float parse_speed(const std::string& value);
size_t parse_chunk_frames(const std::string& value);
// Повертає канонічне "neural" | "rule" | "off".
std::string parse_vb_mode(const std::string& value,
                          const std::string& opt_name = "auto-verbalize");

}  // namespace holos::cli
