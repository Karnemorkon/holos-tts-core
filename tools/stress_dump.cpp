// Dev utility: dump stressed text (U+0301) for each stdin line.
//
// Важливо: це ТОЙ САМИЙ шлях, що Phonemizer::phonemize (holos::stress_text),
// а не копія логіки — інакше A/B-вимірювання наголосів міряють не те, що
// працює в продакшні.
#include "core/accentor.h"
#include "core/lilstressor.h"
#include "core/phonemize.h"
#include "core/stress_dictionary.h"

#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: stress-dump <stress.trie> [accentor.onnx] [lilstressor.onnx|off]\n";
        return 2;
    }
    holos::StressDictionary dict(argv[1]);
    std::unique_ptr<holos::Accentor> accentor;
    if (argc > 2) accentor = std::make_unique<holos::Accentor>(argv[2]);
    std::unique_ptr<holos::LilStressor> lil;
    std::string lil_path = (argc > 3) ? argv[3] : "";
    const bool disabled = (lil_path == "off" || lil_path == "legacy");
    if (!disabled) {
        if (lil_path.empty() || lil_path == "auto") {
            std::string dir = ".";
            if (std::string(argv[1]).find_last_of("/\\") != std::string::npos)
                dir = std::string(argv[1]).substr(0, std::string(argv[1]).find_last_of("/\\"));
            lil_path = holos::resolve_lilstressor(dir);
        }
        if (!lil_path.empty()) lil = std::make_unique<holos::LilStressor>(lil_path);
    }

    std::string line;
    while (std::getline(std::cin, line))
        std::cout << holos::stress_text(dict, accentor.get(), lil.get(), line) << '\n';
    return 0;
}
