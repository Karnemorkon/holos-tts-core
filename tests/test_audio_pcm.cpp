// PCM16-конвертація для стрімінгу (Issue #18): фіксований gain на весь
// потік, без перенормалізації кожного чанка. Моделі не потрібні.
#include "core/audio.h"

#include <cmath>
#include <cstdint>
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

int max_abs(const std::vector<int16_t>& v) {
    int m = 0;
    for (int16_t x : v) {
        int a = x < 0 ? -int(x) : int(x);
        if (a > m) m = a;
    }
    return m;
}

} // namespace

int main() {
    // Порожні/нульові дані не падають і не дають NaN.
    {
        check(holos::float_to_pcm16({}).empty(), "float_to_pcm16(empty)");
        check(holos::float_to_pcm16_scaled({}, holos::kStreamPcmGain).empty(),
              "float_to_pcm16_scaled(empty)");
        auto zeros = holos::float_to_pcm16({0.f, 0.f, 0.f});
        check(zeros.size() == 3 && max_abs(zeros) == 0, "нулі лишаються нулями");
    }

    // Повна нормалізація (не стрімінг) працює як раніше: пік -> 32767.
    {
        std::vector<float> full = {0.4f, -0.8f, 0.2f, -0.1f};
        auto pcm = holos::float_to_pcm16(full);
        check(pcm.size() == 4 && pcm[1] == -32767,
              "float_to_pcm16 нормалізує спільний пік");
        check(std::abs(int(pcm[0]) - int(std::lround(0.4f / 0.8f * 32767.f))) <= 1,
              "float_to_pcm16 масштабує відносно спільного піку");
    }

    // Стрімінговий gain не підсилює тихий хвіст/останній частковий чанк.
    {
        std::vector<float> tail = {0.002f, -0.0015f, 0.001f};
        auto pcm = holos::float_to_pcm16_scaled(tail, holos::kStreamPcmGain);
        int m = max_abs(pcm);
        int expected = int(std::lround(0.002f * holos::kStreamPcmGain * 32767.f));
        check(std::abs(m - expected) <= 1,
              "тихий хвіст лишається тихим (max=" + std::to_string(m) + ")");
        check(m < 200, "тихий хвіст не нормалізовано до повної шкали");
    }

    // Один gain на весь потік: конвертація по чанках == конвертація разом.
    {
        const int n = 1000;
        std::vector<float> whole(n);
        for (int i = 0; i < n; ++i)
            whole[i] = 0.25f * std::sin(2.0 * 3.14159265358979323846 * 440.0 * i / 24000.0);
        const size_t sizes[] = {37, 53, 1, 13, 200, 696};
        std::vector<int16_t> chunked;
        size_t off = 0;
        for (size_t sz : sizes) {
            std::vector<float> part(whole.begin() + off, whole.begin() + off + sz);
            auto pcm = holos::float_to_pcm16_scaled(part, holos::kStreamPcmGain);
            chunked.insert(chunked.end(), pcm.begin(), pcm.end());
            off += sz;
        }
        auto joined = holos::float_to_pcm16_scaled(whole, holos::kStreamPcmGain);
        check(chunked.size() == joined.size() && off == size_t(n),
              "сума розмірів чанків збігається");
        bool identical = chunked == joined;
        check(identical, "покадрова конвертація чанків ідентична суцільній");
        // Стик чанків не має стрибка gain: крок на межах не більший за
        // звичайний крок синуса всередині чанків.
        int max_step = 0, max_boundary = 0;
        size_t ci = 0, next_boundary = sizes[0];
        for (size_t i = 1; i < chunked.size(); ++i) {
            int d = std::abs(int(chunked[i]) - int(chunked[i - 1]));
            if (d > max_step) max_step = d;
            if (i == next_boundary) {
                if (d > max_boundary) max_boundary = d;
                ++ci;
                if (ci < sizeof(sizes) / sizeof(sizes[0]))
                    next_boundary += sizes[ci];
            }
        }
        check(max_boundary > 0 && max_boundary <= max_step && max_step < 2000,
              "на межах чанків немає стрибка (boundary=" +
                  std::to_string(max_boundary) + ", max=" +
                  std::to_string(max_step) + ")");
    }

    // Обмеження до int16 без переповнення.
    {
        std::vector<float> hot = {0.9f, -0.9f, 0.1f, -0.1f};
        auto pcm = holos::float_to_pcm16_scaled(hot, 2.0f);
        check(pcm.size() == 4 && pcm[0] == 32767 && pcm[1] == -32767,
              "gain 2.0 обрізає піки до ±32767");
        check(pcm[2] == int16_t(std::lround(0.2f * 32767.f)),
              "нижчі за межу відліки масштабуються точно");
    }

    if (g_failures) std::printf("\n%d перевірок провалено\n", g_failures);
    else std::printf("\nусі перевірки PCM16 пройдено\n");
    return g_failures ? 1 : 0;
}
