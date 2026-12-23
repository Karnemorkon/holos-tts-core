#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace holos {

constexpr int kSampleRate = 24000;

// float32 [-1,1] -> int16 (пікова нормалізація + clip, як Python synthesize).
// Для повного результату (не стрімінгу): гучність вирівнюється за піком.
std::vector<int16_t> float_to_pcm16(const std::vector<float>& chunk);

// float32 -> int16 із заданим коефіцієнтом підсилення (без пікової
// нормалізації), з обмеженням до int16. Використовується для стрімінгу,
// де один коефіцієнт має діяти на весь потік (Issue #18).
std::vector<int16_t> float_to_pcm16_scaled(const std::vector<float>& chunk, float gain);

// Єдиний коефіцієнт для стрімінгу. Сирі піки моделі зазвичай ~0.3–0.6;
// 1.5 наближає гучність до повної шкали без перенормалізації кожного чанка
// (інакше тихі хвости/останні часткові чанки стають гучними клацаннями).
constexpr float kStreamPcmGain = 1.5f;

// Запис WAV (PCM16 mono) у файл.
void write_wav(const std::string& path, const std::vector<int16_t>& pcm, int sample_rate);

// WAV (PCM16 mono) у памʼяті — для HTTP-відповідей.
std::vector<char> wav_bytes(const std::vector<int16_t>& pcm, int sample_rate);

// RIFF-заголовок із невідомою довжиною (0xFFFFFFFF) для стрімінгу.
std::vector<char> wav_stream_header(int sample_rate);

// RIFF-заголовок (44 байти) із точними розмірами для WAV-файлу на диску.
// data_bytes — розмір PCM-даних; кідок std::overflow_error, якщо WAV > 4 ГБ.
std::vector<char> wav_header_bytes(int sample_rate, size_t data_bytes);

} // namespace holos
