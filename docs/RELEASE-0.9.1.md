# 🎙 v0.9.1 — нативний CLI, MCP-сервер і потоковий синтез

Реліз 0.9.1 виносить логіку синтезу в спільний пайплайн `holos::Pipeline`, додає
автономний консольний інтерфейс `holos-cli`, MCP-сервер `POST /mcp` зі
stdio-проксі `holos-mcp` і потоковий вивід у CLI. Сервер, CLI та MCP працюють
на одному C++20-ядрі з ONNX Runtime — без Python, PyTorch і CUDA у рантаймі.

## Спільний пайплайн `holos::Pipeline`

- **`src/core/pipeline.{h,cpp}`**: завантаження бандла/legacy-моделі, neural-
  вербалізатор (`lilnormalizer-uk`/Gemma/rule), фонемізація й наголос, каталог
  голосів (17 пресетів + клоновані), `VoiceEncoder`, синтез PCM, стрімінг,
  діалог/поліфонія, клонування та видалення голосу.
- На пайплайні працюють і `holos-server` (REST/OpenAI/WS/UI/MCP), і `holos-cli` —
  однакова поведінка, ліміти тексту, формати й повідомлення про помилки.
- Серверний код синтезу/клонування значно скорочено (єдине джерело правди).

## `holos-cli`

Автономний консольний інтерфейс без сервера й Python:

- **`synth`** — WAV/PCM, `--out PATH|-`, `--text-file`, `--metrics`;
- **`--stream`** — потоковий синтез: типово raw PCM16LE 24 кГц mono у `stdout`,
  `--out file.wav` — потоковий WAV (заголовок із `0xFFFFFFFF`, розміри
  дописуються в кінці), `--format wav|pcm`, `--chunk-frames N` (перевіряється
  за маніфестом моделі, максимум 40), `--metrics` (TTFB/RTF у `stderr`);
- **`voices [--json]`**, **`info [--json]`**, **`verbalize`**, **`phonemes`**,
  **`stress`**, **`version`**, **`help`**;
- **`clone`** — WAV або `-` (stdin) → `speakers/<назва>.npy`; TTS-модель не
  завантажується; `--force` для перезапису;
- **`delete-voice`** — видалення клонованого голосу (пресети захищені).

Деталі поведінки:

- українські повідомлення, коди виходу `0` (успіх) / `1` (помилка виконання) /
  `2` (синтаксис/аргументи);
- автопошук `models/` поруч із `bin/` (для портативних бандлів) і `cwd`;
- `HOLOS_*`-змінні середовища як у сервера; `--models-dir`, `--speakers-dir`,
  `--threads`, `--verbalizer-dir` мають пріоритет;
- явно порожній `HOLOS_VERBALIZER_DIR` вимикає neural-вербалізатор;
  без змінної CLI сам шукає `lilnormalizer-uk`, далі `gemma-int8`;
- на Windows — UTF-8 argv через `CommandLineToArgvW` і бінарний `stdout`/`stdin`.

```bash
holos-cli synth "Привіт, як справи?" --voice "Жіноче контральто · доросле · темне" --out привіт.wav
holos-cli synth --stream "Привіт, це потік." --chunk-frames 20 --metrics > audio.pcm
holos-cli synth --stream --format wav --out stream.wav "Потоковий WAV."
holos-cli clone --name "Мій голос" sample.wav
holos-cli delete-voice --name "Мій голос"
```

Докладно — [CLI.md](CLI.md).

## MCP (`POST /mcp` і `holos-mcp`)

- **`POST /mcp`** у `holos-server` (`server/src/mcp.{h,cpp}`): stateless
  Streamable HTTP, JSON-RPC 2.0, відповіді у JSON (без сесій і SSE).
- Сім інструментів: `synthesize`, `synthesize_dialogue`, `list_voices`,
  `clone_voice`, `delete_voice`, `verbalize`, `info`.
- Версії протоколу: `2026-07-28` (типова), `2025-11-25`, `2025-06-18`,
  `2025-03-26`, `2024-11-05`; кожен результат має `resultType: "complete"`,
  а `server/discover`/`tools/list` — ще `ttlMs` і `cacheScope` (сумісність із
  клієнтами ревізії `2026-07-28`, зокрема OpenCode V2).
- Нотифікації → `202 Accepted` без тіла; невідомий метод → `-32601`;
  помилки інструментів повертаються як `isError: true`; невідомий tool → `-32602`.
- `mode`/`auto_verbalize` строго `neural|rule|off` (плюс legacy bool/int для
  сумісності); діалог додає префікс `segment N:` до метаданих/помилок.
- **`holos-mcp`** (`src/mcp/holos_mcp.cpp`): stdio-проксі (newline-delimited
  JSON-RPC → `HOLOS_MCP_URL`, типово `http://127.0.0.1:8004/mcp`, або `--url`).

```bash
curl -s http://127.0.0.1:8004/mcp \
  -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/list"}'

HOLOS_MCP_URL=http://127.0.0.1:8004/mcp holos-mcp
```

Докладно — [MCP.md](MCP.md).

## Пакування

- `holos-mcp` додано до Docker-образу (`/opt/holos/bin`, `PATH`), Linux `tar.gz`
  і Windows `zip`; у non-Tauri AppImage — `AppRun --cli` / `AppRun --mcp`.
- Графічні Tauri AppImage і NSIS-інсталятор містять GUI та `holos-server`:
  ендпоінт `POST /mcp` доступний, але `holos-cli`/`holos-mcp` у них відсутні.
- Docker runtime не змінювався за складом залежностей: ті самі бібліотеки ONNX
  Runtime/Drogon, без Python/PyTorch/CUDA.

## Тести

- Новий unit-тест `tests/test_cli_args.cpp` (строгий парсер CLI).
- Новий `scripts/smoke_cli.py`: усі команди CLI, `--stream`, `clone`/`delete-voice`,
  робота з віддаленим `--out`.
- `scripts/smoke_api.py` розширено перевірками MCP HTTP і stdio-проксі
  (`HOLOS_MCP_BIN`).
- `portable.yml`: CLI smoke і `HOLOS_MCP_BIN` додано для Linux `tar.gz` та
  Windows `zip`.
- Разом у `ctest`: 93 перевірки (unit/golden + CLI smoke).

## Оновлення

- **Docker**: `morkon06/holostts-core:0.9.1` (multi-arch `linux/amd64` +
  `linux/arm64`) і `latest`. Наявні томи моделей і клонованих голосів сумісні;
  нових моделей не потрібно. У контейнері доступні `holos-cli` і `holos-mcp`.
- **Портативні збірки**: Linux `tar.gz`, AppImage, Windows `zip` і `setup.exe`,
  `SHA256SUMS` — у розділі Assets цього релізу. У Linux `tar.gz` і Windows `zip`
  зʼявився `bin/holos-mcp` (`holos-mcp.exe`); `bin/holos-cli` уже був.
- **Сумісність API**: усі наявні REST/OpenAI/WebSocket-ендпоінти збережено;
  додано лише `POST /mcp`; потокові можливості та `chunk_frames` — у `holos-cli`.
- **Відкат**: попередній образ `morkon06/holostts-core:0.9.0` і реліз
  [0.9.0](RELEASE-0.9.0.md) лишаються доступними.
