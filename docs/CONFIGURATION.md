# Конфігурація

## Змінні середовища

| Змінна | Типово | Що робить |
|---|---|---|
| `HOLOS_MODELS_DIR` | `/app/models` | база моделей |
| `HOLOS_TRIE` | `$MODELS/stress.trie` | словник наголосів |
| `HOLOS_VOCAB` | `$MODELS/vocab.json` | токенізатор |
| `HOLOS_VOICES` | `$MODELS/voices.json` | пресети голосів для **legacy**-режиму; bundle ігнорує й читає `$HOLOS_ONNX/voices.npz` |
| `HOLOS_ONNX` | `$MODELS/holos_cpu_int8.onnx` | TTS-модель: каталог бандла або legacy `.onnx` |
| `HOLOS_MODEL_FORMAT` | `auto` | `auto` = бандл, якщо є `holos_onnx.json`; `bundle`/`legacy` — примусово |
| `HOLOS_ACCENTOR` | `$MODELS/accentor-lite.onnx` | нейро-фолбек наголосу |
| `HOLOS_STRESS_USER` | `$MODELS/stress_user.txt` | словник наголосів користувача (опційний; записи мають перевагу над `stress.trie`) |
| `HOLOS_VOICE_ENCODER` | `$MODELS/voice_encoder.onnx` | енкодер для клонування (немає файлу → клонування вимкнено) |
| `HOLOS_SPEAKERS_DIR` | `/app/speakers` | каталог клонованих голосів (`*.npy`) |
| `HOLOS_VERBALIZER_DIR` | `""` (rule-only) | neural verbalizer; порожній = rule |
| `HOLOS_PORT` | `8004` | HTTP-порт |
| `HOLOS_HOST` | `0.0.0.0` (сервер); `127.0.0.1` у портативних | інтерфейс; `0.0.0.0` відкриває для LAN |
| `HOLOS_THREADS` | авто | потоки ONNX Runtime (0 = авто: 80% доступних ядер, з урахуванням cgroup-квоти) |
| `HOLOS_METRICS` | `0` | `1` = `[metrics]` логи + `timings` у відповідях (для бенчів) |
| `HOLOS_MAX_TEXT_CHARS` | `50000` | макс. текст (Unicode code points) для стрімінгових шляхів: WS (одиночний текст і діалог), `/v1/audio/speech` з `stream: true`; `0` = без ліміту |
| `HOLOS_MAX_NONSTREAM_CHARS` | `50000` | макс. текст для не-стрімінгових шляхів, де PCM/WAV/base64 тримається в памʼяті: `/api/synthesize`, `/api/synthesize_dialogue`, `/v1/audio/speech` без `stream`; `0` = без ліміту |
| `HOLOS_EXPORT_DIR` | `/tmp/holos-exports` | тимчасові WAV для WS `export: true` (великі тексти в UI); TTL 6 год, очищення на старті |

Примітки:

- У **Docker-образі 0.8.9** `HOLOS_VERBALIZER_DIR` типово вказує на legacy
  `verbalizer/onnx-int8` (M2M100). Якщо цих файлів немає, сервер пише warning і
  переходить у `rule`-режим. `docker-compose.yml` перевизначає шлях на
  `verbalizer/gemma-int8` — рекомендований варіант.
- У **нативному бінарнику** без `HOLOS_VERBALIZER_DIR` типово вмикається rule-only.
- `HOLOS_THREADS=0` враховує cgroup-квоту контейнера; для 16-ядерного хоста це ~12–13
  потоків (80%). Для малих VPS задайте значення явно.
- `HOLOS_METRICS=1` додає таймінги до відповідей; не вмикайте на постійній основі.
- `HOLOS_MAX_TEXT_CHARS` / `HOLOS_MAX_NONSTREAM_CHARS` рахуються в **Unicode code
  points**, а не в байтах UTF-8: кирилиця — 2 байти на символ, тому 50 000 символів
  ≈ 100 КБ UTF-8. Мінімум для одиночного тексту — 10 code points після trim
  (не налаштовується). `HOLOS_MAX_NONSTREAM_CHARS` варто тримати нижчим: не-стрімінгові
  ендпоінти тримають у RAM кілька копій аудіо (PCM, WAV, base64); 50 000 символів ≈
  55 хв мовлення ≈ 160 МБ WAV / 210 МБ base64, а 600 000 символів (≈200 сторінок) —
  ≈ 11 год ≈ 1.9 ГБ WAV / 2.5 ГБ base64. Для великих обсягів використовуйте
  WS/стрімінг або `export: true`.
- Web UI: діалоги завжди синтезуються з `export: true` (файловий експорт підтримує
  поліфонію `start_offset_ms` і не накопичує PCM у браузері), а одиночні тексти — з
  `export: true` понад 5000 code points; для коротших — звичайний WS-стрім. Сервер
  пише WAV у `HOLOS_EXPORT_DIR` і віддає його через `GET /api/exports/{id}` (потоково,
  з `Range`). Переконайтеся, що під
  `HOLOS_EXPORT_DIR` достатньо місця (200 сторінок ≈ 2 ГБ); у Docker типово це
  writable шар контейнера, за потреби змонтуйте окремий volume. Файли старші 6 годин
  прибираються автоматично; при очищенні чіпаються лише власні файли
  `<32 hex>.wav/.part`, тож теку можна монтувати й у спільний каталог.

## Теги образів

| Тег | Архітектури | Для чого |
|---|---|---|
| `latest` | linux/amd64 + linux/arm64 | останній реліз; оновлюється лише з тегів `v*` |
| `vX.Y.Z` (напр. `0.8.9`) | linux/amd64 + linux/arm64 | пін релізу |

`sha-*`-тегів немає: Docker Hub публікується лише з тегів `v*`. ARM64 збирається нативно
(`ubuntu-24.04-arm`, без QEMU) і проходить runtime-смоук (healthz + синтез + клон)
перед публікацією маніфесту.

## Docker Hub

Образ [`morkon06/holostts-core`](https://hub.docker.com/r/morkon06/holostts-core)
**не містить моделей** — їх треба змонтувати. Найпростіше взяти compose з репозиторію
й замінити збірку на готовий образ (downloader лишається):

```yaml
services:
  holos-core:
    image: morkon06/holostts-core:0.8.9
    container_name: holos-core
    ports:
      - "8004:8004"
    environment:
      - HOLOS_MODELS_DIR=/app/models
      - HOLOS_VERBALIZER_DIR=/app/models/verbalizer/gemma-int8
      - HOLOS_PORT=8004
      - HOLOS_THREADS=${HOLOS_THREADS:-0}
      - HOLOS_SPEAKERS_DIR=/app/speakers
    volumes:
      - holos_core_models:/app/models:ro
      - holos_core_speakers:/app/speakers
    depends_on:
      downloader:
        condition: service_completed_successfully
    deploy:
      resources:
        limits:
          cpus: "${HOLOS_CPUS:-12.8}"
          memory: 3g
    memswap_limit: 3g
    logging:
      driver: json-file
      options:
        max-size: "10m"
        max-file: "3"
    healthcheck:
      test: ["CMD", "curl", "-sf", "http://localhost:8004/healthz"]
      interval: 30s
      timeout: 10s
      retries: 5
      start_period: 120s
    restart: unless-stopped

  downloader:
    image: python:3.11-slim
    working_dir: /work
    environment:
      - HF_HOME=/work/.hf_cache
    volumes:
      - .:/work
      - holos_core_models:/work/models
    command: >
      sh -c "pip install -q huggingface_hub &&
             python3 scripts/download_models.py --out models"

volumes:
  holos_core_models:
    name: holos_core_models
  holos_core_speakers:
    name: holos_core_speakers
```

`downloader` запускається щоразу: довантажує лише відсутні ваги, але **завжди**
освіжає каталог голосів (~21 КБ) і переписує рядок `voices.npz` у
`holos-onnx/SHA256SUMS`. Примусово перезавантажити все:

```bash
docker compose run --rm downloader \
    python3 scripts/download_models.py --out models --force
```

Інше джерело каталогу задається через `HOLOS_VOICES_URL` (або `--voices-url`);
типово — `holos-voices-uk-cc0/onnx/voices.npz`.

Моделі можна підготувати заздалегідь і змонтувати каталог замість named volume:

```bash
pip install huggingface_hub
python3 scripts/download_models.py --out models
# у compose: -v $PWD/models:/app/models:ro, прибрати downloader і depends_on
```

Ліміти `cpus: "${HOLOS_CPUS:-12.8}"` (80% 16-ядерного хоста) і `memory: 3g` правте під
свій хост. Для rule-only задайте `HOLOS_VERBALIZER_DIR=""` (економія ~0.6 ГБ RSS).

## Порти та томи

- `8004/tcp` — HTTP API + Web UI.
- `holos_core_models` — моделі, read-only для сервера.
- `holos_core_speakers` — клоновані голоси (`speakers/*.npy`), writable.

## Безпека

Автентифікації немає. Не відкривайте `8004` у публічну мережу напряму: використовуйте
reverse proxy з TLS/basic auth або прив’яжіть порт до `127.0.0.1`
(`- "127.0.0.1:8004:8004"`). Для LAN-доступу в портативних збірках —
`HOLOS_HOST=0.0.0.0` (теж без автентифікації).
