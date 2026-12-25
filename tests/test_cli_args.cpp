// Unit-тести строгого парсера аргументів holos-cli (без моделей).
#include "cli/cli_args.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what.c_str());
    } else {
        std::printf("ok: %s\n", what.c_str());
    }
}

holos::cli::Parsed parse_vec(const std::vector<std::string>& args,
                             const holos::cli::OptionSpec& spec) {
    std::vector<std::string> copy = args;
    std::vector<char*> argv;
    argv.reserve(copy.size());
    for (auto& s : copy) argv.push_back(s.data());
    return holos::cli::parse(static_cast<int>(argv.size()), argv.data(), spec);
}

bool throws_usage(const std::vector<std::string>& args, const holos::cli::OptionSpec& spec,
                  const std::string& needle) {
    try {
        (void)parse_vec(args, spec);
    } catch (const holos::cli::UsageError& e) {
        const std::string msg = e.what();
        if (msg.find(needle) != std::string::npos) return true;
        std::printf("FAIL: очікувався текст '%s', отримано '%s'\n", needle.c_str(), msg.c_str());
        return false;
    } catch (...) {
        std::printf("FAIL: очікувався UsageError\n");
        return false;
    }
    std::printf("FAIL: очікувався UsageError, але розбір успішний\n");
    return false;
}

template <typename Fn>
bool throws_usage_fn(Fn&& fn, const std::string& needle) {
    try {
        fn();
    } catch (const holos::cli::UsageError& e) {
        const std::string msg = e.what();
        if (msg.find(needle) != std::string::npos) return true;
        std::printf("FAIL: очікувався текст '%s', отримано '%s'\n", needle.c_str(), msg.c_str());
        return false;
    } catch (...) {
        std::printf("FAIL: очікувався UsageError\n");
        return false;
    }
    std::printf("FAIL: очікувався UsageError, але виклик успішний\n");
    return false;
}

}  // namespace

int main() {
    using holos::cli::OptionSpec;
    const OptionSpec synth_spec{{"text", "voice", "speed", "chunk-frames"},
                                {"raw-stress", "stream"}};

    // Базовий розбір: позиційні аргументи, значення, flag, --opt=value.
    {
        auto p = parse_vec({"holos-cli", "synth", "Привіт", "світ", "--voice", "Іванна",
                            "--raw-stress", "--speed=1.25"},
                           synth_spec);
        check(p.command == "synth", "команда");
        check(p.positional.size() == 2 && p.positional[0] == "Привіт" &&
                  p.positional[1] == "світ",
              "позиційні аргументи");
        check(p.get("voice") == "Іванна", "--voice значення");
        check(p.has("raw-stress"), "--raw-stress flag");
        check(p.get("speed") == "1.25", "--speed=1.25");
        check(!p.has("stream"), "--stream відсутній");
        check(!p.help, "help=false");
    }

    // "--" завершує опції; "-" — позиційний аргумент (stdin/stdout).
    {
        auto p = parse_vec({"holos-cli", "synth", "--voice", "x", "--", "--не-опція", "-5", "-"},
                           synth_spec);
        check(p.positional.size() == 3 && p.positional[0] == "--не-опція" &&
                  p.positional[1] == "-5" && p.positional[2] == "-",
              "-- завершує розбір опцій");
    }
    {
        auto p = parse_vec({"holos-cli", "synth", "--text", "-"}, synth_spec);
        check(p.get("text") == "-" && p.positional.empty(), "значення '-' для --text");
    }

    // --text=... з пробілами.
    {
        auto p = parse_vec({"holos-cli", "synth", "--text=Привіт світ"}, synth_spec);
        check(p.get("text") == "Привіт світ", "--text= з пробілами");
    }

    // Невідомі опції -> UsageError.
    check(throws_usage({"holos-cli", "synth", "--bogus"}, synth_spec, "Невідомий параметр"),
          "невідома --опція");
    check(throws_usage({"holos-cli", "synth", "-x"}, synth_spec, "Невідомий параметр"),
          "невідома -опція");
    {
        auto p = parse_vec({"holos-cli", "synth", "--voice="}, synth_spec);
        check(p.has("voice") && p.get("voice").empty(), "--voice= (порожнє значення)");
    }

    // Відсутнє значення.
    check(throws_usage({"holos-cli", "synth", "--voice"}, synth_spec, "потребує значення"),
          "відсутнє значення в кінці");
    check(throws_usage({"holos-cli", "synth", "--voice", "--speed", "1.0"}, synth_spec,
                       "потребує значення"),
          "наступний токен — інша опція");

    // Flag не приймає значення.
    check(throws_usage({"holos-cli", "synth", "--raw-stress=1"}, synth_spec,
                       "не приймає значення"),
          "flag зі значенням");

    // --help / -h короткозамикають розбір (навіть із невідомими опціями далі).
    {
        auto p = parse_vec({"holos-cli", "synth", "--help", "--bogus"}, synth_spec);
        check(p.help, "--help -> help=true");
        auto p2 = parse_vec({"holos-cli", "synth", "--voice", "x", "-h"}, synth_spec);
        check(p2.help, "-h -> help=true");
    }

    // Строгі числові парсери.
    check(holos::cli::parse_int("4", "threads", 0, 1024) == 4, "parse_int 4");
    check(holos::cli::parse_int("0", "threads", 0, 1024) == 0, "parse_int 0");
    check(throws_usage_fn([] { (void)holos::cli::parse_int("abc", "threads", 0, 1024); },
                          "очікується ціле"),
          "parse_int abc");
    check(throws_usage_fn([] { (void)holos::cli::parse_int("4x", "threads", 0, 1024); },
                          "очікується ціле"),
          "parse_int 4x");
    check(throws_usage_fn([] { (void)holos::cli::parse_int("-1", "threads", 0, 1024); },
                          "діапазоні"),
          "parse_int -1");
    check(throws_usage_fn([] { (void)holos::cli::parse_int("9999", "threads", 0, 1024); },
                          "діапазоні"),
          "parse_int 9999");

    check(std::fabs(holos::cli::parse_speed("1.0") - 1.0f) < 1e-6f, "parse_speed 1.0");
    check(std::fabs(holos::cli::parse_speed("0.25") - 0.25f) < 1e-6f, "parse_speed 0.25");
    check(std::fabs(holos::cli::parse_speed("4") - 4.0f) < 1e-6f, "parse_speed 4");
    check(throws_usage_fn([] { (void)holos::cli::parse_speed("0.2"); }, "діапазоні"),
          "parse_speed 0.2");
    check(throws_usage_fn([] { (void)holos::cli::parse_speed("4.1"); }, "діапазоні"),
          "parse_speed 4.1");
    check(throws_usage_fn([] { (void)holos::cli::parse_speed("abc"); }, "очікується число"),
          "parse_speed abc");
    check(throws_usage_fn([] { (void)holos::cli::parse_speed("nan"); }, "очікується число"),
          "parse_speed nan");
    check(throws_usage_fn([] { (void)holos::cli::parse_speed("1.0x"); }, "очікується число"),
          "parse_speed 1.0x");

    check(holos::cli::parse_chunk_frames("40") == 40, "parse_chunk_frames 40");
    check(throws_usage_fn([] { (void)holos::cli::parse_chunk_frames("0"); }, "ціле >= 1"),
          "parse_chunk_frames 0");
    check(throws_usage_fn([] { (void)holos::cli::parse_chunk_frames("-3"); }, "ціле >= 1"),
          "parse_chunk_frames -3");
    check(throws_usage_fn([] { (void)holos::cli::parse_chunk_frames("abc"); }, "ціле >= 1"),
          "parse_chunk_frames abc");

    check(holos::cli::parse_vb_mode("neural") == "neural", "parse_vb_mode neural");
    check(holos::cli::parse_vb_mode("rule") == "rule", "parse_vb_mode rule");
    check(holos::cli::parse_vb_mode("off") == "off", "parse_vb_mode off");
    check(throws_usage_fn([] { (void)holos::cli::parse_vb_mode("auto"); }, "neural|rule|off"),
          "parse_vb_mode auto");
    check(throws_usage_fn([] { (void)holos::cli::parse_vb_mode("x", "mode"); }, "--mode"),
          "parse_vb_mode назва опції");

    if (g_failures == 0) {
        std::printf("all cli_args tests passed\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
