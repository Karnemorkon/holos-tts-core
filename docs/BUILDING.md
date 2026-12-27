# Збірка з джерела

## Залежності

ONNX Runtime 1.31 (prebuilt tarball), sentencepiece (apt), Drogon, marisa-trie,
utf8proc, PCRE2, nlohmann_json, dr_wav (FetchContent).

Мінімум для бандла `holos-onnx` — **ONNX Runtime ≥ 1.19**: його графи мають
IR version 10, який ORT 1.17 ще не читає (`Unsupported model IR version: 10`).
Legacy-граф `holos_cpu_int8.onnx` працює і на 1.17.

## CMake

```bash
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DHOLOS_WITH_ORT=ON \
    -DHOLOS_WITH_SERVER=ON \
    -DHOLOS_WITH_VERBALIZER=ON \
    -DHOLOS_ORT_ROOT=/opt/ort-1.31.0
cmake --build build --parallel
```

## Golden-тести

Пропускаються, якщо шлях не задано.

```bash
# neural verbalizer: lilnormalizer-uk (3 ONNX-графи + guardrails) — golden 61/61
# (legacy M2M100/Gemma тести — окремо, якщо моделі завантажені для відкату)
cmake -S . -B build \
    -DHOLOS_TEST_VERBALIZER_LIL_DIR=/path/to/verbalizer/lilnormalizer-uk \
    -DHOLOS_TEST_VERBALIZER_DIR=/path/to/verbalizer/onnx-int8 \
    -DHOLOS_TEST_VERBALIZER_GEMMA_DIR=/path/to/verbalizer/gemma-int8
ctest --test-dir build -R "verbalizer_lil|verbalizer_neural|gemma_prep|verbalizer_gemma"

# voice encoder (клонування; cos ≥0.995 vs Python ORT)
cmake -S . -B build -DHOLOS_TEST_VOICE_ENCODER=/path/to/voice_encoder.onnx
ctest --test-dir build -R "voice_encoder|audio_io|custom_voices"

# контекстний наголос lilstressor-uk INT8 (C++ ORT vs Python ORT, 500/500 речень)
# HOLOS_TEST_TRIE додатково перевіряє пріоритет stress_user.txt та ручного U+0301
HOLOS_TEST_LILSTRESSOR=/path/to/stress/lilstressor-int8 \
HOLOS_TEST_TRIE=/path/to/stress.trie \
  ctest --test-dir build -R lilstressor_golden --output-on-failure
```

Повний `ctest` — 27 тестів (golden-тести без ваг пропускаються з кодом 77;
усі тести, що запускаються, проходять).

CI збирає конфіг `ORT=ON, SERVER=OFF`, проганяє тести без моделей. `docker.yml`
збирає amd64+arm64, проганяє arm64-смоук і публікує маніфест лише з тегів `v*`
(`latest` + версійний тег; `sha-*` не створюються).

## Нативний запуск

```bash
export HOLOS_MODELS_DIR=$PWD/models
export HOLOS_VERBALIZER_DIR=$PWD/models/verbalizer/lilnormalizer-uk   # або "" для rule-only
./build/server/holos-server   # :8004 (REST/WS/UI + /mcp)
./build/holos-cli info        # автономний CLI (docs/CLI.md)
./build/holos-mcp             # stdio-проксі до /mcp (docs/MCP.md)
```

## Docker

```bash
docker build -f docker/Dockerfile -t holos-tts-core:local .
# або
docker compose build holos-core
```

Образ не містить моделей — вони монтуються в `/app/models` (див.
[CONFIGURATION.md](CONFIGURATION.md#docker-hub)).

Структура репозиторію — [ARCHITECTURE.md](ARCHITECTURE.md#структура-репозиторію).
