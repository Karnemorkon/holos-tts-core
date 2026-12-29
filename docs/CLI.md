# CLI (`holos-cli`)

`holos-cli` — нативний консольний інтерфейс `holos-tts-core`: синтез WAV/PCM і
потоковий синтез, довідка про моделі/голоси, вербалізація, фонеми, наголоси,
клонування голосу та видалення клонів. Не потребує Python, Docker чи сервера:
працює напряму з ONNX Runtime і файлами моделей.

Де лежить:

| Збірка | Шлях |
|---|---|
| Docker-образ | `holos-cli` у `PATH` (`/opt/holos/bin/holos-cli`); `docker compose exec holos-core holos-cli info` |
| Linux tar.gz | `bin/holos-cli` (поруч `bin/holos-mcp`, див. [MCP.md](MCP.md)) |
| Windows portable ZIP | `bin\holos-cli.exe` |
| Збірка з джерела | `build/holos-cli` |

Графічні AppImage та NSIS-інсталятор містять GUI і сервер; `holos-cli` і
`holos-mcp` входять до Docker-образу, Linux `tar.gz` та Windows `ZIP`.

```bash
holos-cli --help
holos-cli help synth
holos-cli synth "Привіт, як справи?" --voice "Жіноче контральто · доросле · темне" --out привіт.wav
```

## Коди виходу

| Код | Значення |
|---|---|
| `0` | успіх (у т.ч. `help`, `--help`, `-h`, `version`, `--version`) |
| `1` | помилка виконання/моделей/синтезу (не знайдено файл, невідомий голос, WAV-помилка тощо) |
| `2` | помилка синтаксису: невідома команда/опція, зайвий аргумент, невалідне значення, відсутній обов'язковий параметр |

Повідомлення про помилки — українською у `stderr` (`Помилка: ...`). Для `synth`
також у `stderr` пишуться службові рядки `[holos] ...` та `[metrics] ...`; у
`stdout` потрапляє лише аудіо або текстовий результат команди.

## Середовище та пошук шляхів

Каталог моделей (`--models-dir`):

1. явний `--models-dir DIR` (помилка, якщо каталогу немає);
2. `HOLOS_MODELS_DIR`;
3. автопошук: `../models` і `models/` поруч із виконуваним файлом (тобто
   `models/` поруч із `bin/` у бандлі), далі `models/` і `../models` від
   поточного каталогу. Каталог вважається каталогом моделей, якщо в ньому є
   `stress.trie`, `holos-onnx/holos_onnx.json` або `holos_cpu_int8.onnx`.

Каталог клонованих голосів (`--speakers-dir`): явний `--speakers-dir` →
`HOLOS_SPEAKERS_DIR` → `speakers/` поруч із каталогом моделей (напр.
`models/../speakers`, для `/app/models` — `/app/speakers`). Якщо каталог моделей
не знайдено, використовується `speakers` у поточному каталозі.

Вербалізатор (`--mode neural` у `verbalize` або `--auto-verbalize neural` у
`synth`):

- `--verbalizer-dir DIR` (лише `verbalize`) → `HOLOS_VERBALIZER_DIR`;
- якщо `HOLOS_VERBALIZER_DIR` **задано порожнім** — neural вимкнено;
- якщо змінна відсутня — автопошук `models/verbalizer/lilnormalizer-uk`
  (за `config.json`), далі `models/verbalizer/gemma-int8` (за `model.onnx`);
- якщо neural недоступний, `neural`-режим тихо переходить у `rule` для синтезу
  (`verbalize` друкує попередження в `stderr`). `off` не змінює текст.

Змінні середовища, спільні з сервером (докладно —
[CONFIGURATION.md](CONFIGURATION.md)):

| Змінна | Дія в CLI |
|---|---|
| `HOLOS_MODELS_DIR` | каталог моделей (див. вище) |
| `HOLOS_MODEL_FORMAT` | `auto` (типово), `bundle`, `legacy` |
| `HOLOS_ONNX` | явний шлях до бандла `holos-onnx/` або legacy `.onnx` |
| `HOLOS_TRIE` | словник наголосів (типово `$MODELS/stress.trie`) |
| `HOLOS_VOCAB` / `HOLOS_VOICES` | legacy-токенізатор / голоси |
| `HOLOS_ACCENTOR` | accentor-lite ONNX (типово `$MODELS/accentor-lite.onnx`) |
| `HOLOS_VOICE_ENCODER` | енкодер для `clone` (типово `$MODELS/voice_encoder.onnx`) |
| `HOLOS_VERBALIZER_DIR` | neural verbalizer (див. вище; порожній = вимкнено) |
| `HOLOS_SPEAKERS_DIR` | каталог клонованих голосів |
| `HOLOS_THREADS` | потоки ORT (типово авто; `0` = авто) |
| `HOLOS_MAX_TEXT_CHARS` | ліміт для `synth --stream` (типово 50000) |
| `HOLOS_MAX_NONSTREAM_CHARS` | ліміт для `synth` без `--stream` (типово 50000) |
| `HOLOS_STRESS_USER` | словник наголосів користувача для `stress`/синтезу (має перевагу над `lilstressor`) |
| `HOLOS_LILSTRESSOR` | явний шлях до INT8-ваг `lilstressor-uk` |
| `HOLOS_STRESS_BACKEND` | `auto` (типово) / `legacy` / `off` — відкат на `stress.trie` + `accentor-lite` |

`--threads N` перевизначає `HOLOS_THREADS` (0–1024; `0` = авто).

Спільне для всіх команд: `-h`, `--help` (у т.ч. `help <команда>`) друкують
довідку в `stdout` і завершуються з кодом `0`. Невідомі опції, зайві позиційні
аргументи, значення поза діапазоном — код `2`.

## `synth`

```text
holos-cli synth [опції] <текст>
holos-cli synth --text "..." [опції]
holos-cli synth --text-file file.txt [опції]   # '-' = stdin
```

Текст можна передати позиційними аргументами (з'єднуються через пробіл),
`--text` або `--text-file` (рівно одне джерело). Порожній текст → код `2`.
Ліміт довжини рахується в Unicode code points: `HOLOS_MAX_NONSTREAM_CHARS`
(типово 50000) для звичайного синтезу і `HOLOS_MAX_TEXT_CHARS` для `--stream`;
перевищення → код `1` з повідомленням «Текст задовгий…».

| Опція | Опис |
|---|---|
| `--voice NAME` | пресет, клонований голос або OpenAI-аліас (`alloy`, `echo`, `fable`, `onyx`, `nova`, `shimmer`); типово перший голос каталогу |
| `--speed X` | швидкість `0.25–4.0` (типово `1.0`) |
| `--raw-stress` | не додавати автонаголос (використовуються лише `+`/U+0301 у тексті) |
| `--auto-verbalize MODE` | `neural` (типово), `rule`, `off` |
| `--out PATH` | вихідний файл або `-` (stdout); типово `holos.wav` (або `holos.pcm` для PCM) |
| `--format wav\|pcm` | формат виводу (див. правила нижче) |
| `--stream` | потоковий синтез (див. нижче) |
| `--chunk-frames N` | розмір чанка стрімінгу (ціле ≥ 1; лише з `--stream`; не більше максимуму з маніфесту моделі) |
| `--metrics` | додатково вивести метрики в `stderr` |
| `--models-dir DIR`, `--threads N` | див. вище |
| `-h`, `--help` | довідка команди |

### Формат виводу

Якщо `--format` не задано:

- `--stream` і вивід у `stdout` (`--out -` або без `--out`) → `pcm`;
- ім'я файлу закінчується на `.pcm` (без урахування регістру) → `pcm`;
- інакше → `wav`.

Явний `--format` має пріоритет (`wav` або `pcm`; інше → код `2`). `pcm` — це
raw PCM16 little-endian, 24 кГц, mono, без заголовка.

Звичайний (не потоковий) синтез генерує все аудіо, після чого пише файл або
stdout. WAV — стандартний RIFF/WAVE PCM16 (24 кГц, mono) з точними розмірами.

### Потоковий синтез (`--stream`)

- **`--stream` у stdout** (типово `--out -`, формат `pcm`): у `stdout` іде raw
  PCM16LE 24 кГц mono у міру генерації; логи, підсумок `[holos] stream: ...` і
  `[metrics] ...` — лише в `stderr`.
- **`--stream --out file.wav`**: файл пишеться як потоковий WAV (заголовок із
  placeholder-розмірами на старті, точні розміри RIFF/data патчаться у кінці).
  Для шляху `-` з `--format wav` заголовок лишається з `0xFFFFFFFF` у полях
  розміру RIFF і data (потік невідомої довжини).
- **`--stream --out file.pcm`** (або `--format pcm`): raw PCM16LE у файл.
- `--chunk-frames N` задає кількість кадрів моделі на один чанк стрімінгу
  (типове значення — `streaming.chunk_frames` з `holos_onnx.json`, зазвичай 40).
  Якщо `N` більше максимуму з маніфесту — код `2` з поясненням; `N` без
  `--stream` або `N < 1` — код `2`.

Приклади:

```bash
# WAV-файл
holos-cli synth "Привіт, світе!" --out hello.wav

# RAW PCM у stdout -> ffplay / aplay
holos-cli synth --stream "Довгий текст для озвучення." | \
  ffplay -f s16le -ar 24000 -ac 1 -nodisp -

# Потоковий WAV у файл (розміри дописуються в кінці)
holos-cli synth --stream --out long.wav "Дуже довгий текст."

# WAV у stdout із невідомими розмірами (0xFFFFFFFF)
holos-cli synth --stream --format wav "Привіт" > stream.wav

# Метрики TTFB/RTF у stderr
holos-cli synth --stream --metrics "Привіт, це тест." > /dev/null
```

### Метрики (`--metrics`)

У `stderr` додається рядок:

```text
[metrics] cmd=synth parts=2 vb_ms=... phon_ms=... ort_ms=... ttfb_ms=... total_ms=... audio_s=... rtf=...
```

- `parts` — кількість речень/частин;
- `vb_ms`, `phon_ms`, `ort_ms` — час вербалізації, фонемізації та ORT;
- `ttfb_ms` — час до першого чанка (для non-stream — `-1.0`);
- `total_ms` — загальний час синтезу (для non-stream вимірюється в CLI);
- `rtf` — `(total_ms / 1000) / audio_s` (менше 1 — швидше за реальний час).

## `voices`

```bash
holos-cli voices
holos-cli voices --json
```

Друкує пресети, клоновані голоси та типовий голос. `--json` повертає:

```json
{
  "default": "Жіноче контральто · доросле · темне",
  "presets": ["..."],
  "custom": ["Мій голос"],
  "voices": ["...", "Мій голос"],
  "cloning": true
}
```

`cloning` — чи знайдено `voice_encoder.onnx` і чи увімкнено каталог `speakers/`.
Список пресетів читається з `holos_onnx.json`/`voices.npz` бандла або
`voices.json` legacy-режиму, без запуску TTS-сесій ORT.

## `info`

```bash
holos-cli info
holos-cli info --json
holos-cli info --json --models-dir /root/models --threads 4
```

Показує стан рушія: `version`, `provider`, `model_format` (`bundle`/`legacy`),
`threads`, `voices`, `custom_voices`, `cloning`, `verbalizer`
(`neural+rule`/`rule`), `max_text_chars`, `max_nonstream_chars`, ефективні шляхи
`models_dir`, `onnx`, `trie`, `accentor`, `voice_encoder`, `speakers_dir`,
`verbalizer_dir`, `lilstressor`, `user_stress_path`, а також `stress`
(`dictionary-lilstressor`/`dictionary-accentor`) і `lilstressor_loaded`.
Для бандла додаються `sample_rate`,
`samples_per_frame`, `max_frames`, `streaming` і `chunk_frames_max`. Для legacy
`streaming: false`. Людський вивід — пари `ключ: значення`, перший рядок
`holos-cli <версія>`.

## `verbalize`

```bash
holos-cli verbalize "У 2024 році 5%"
holos-cli verbalize --mode rule "У 2024 році 5%"
holos-cli verbalize --mode off "123"
holos-cli verbalize --mode neural --verbalizer-dir /path/to/lilnormalizer-uk "..."
holos-cli verbalize --raw --verbalizer-dir /path/to/lilnormalizer-uk "..."
```

| Опція | Опис |
|---|---|
| `--mode neural\|rule\|off` | типово `neural`; без neural-моделі тихо використовується `rule` із попередженням у `stderr`; `off` повертає текст як є |
| `--raw` | чистий інференс `lilnormalizer-uk` (`verbalize_raw()`) зі збереженням U+0301, без HolosTTS-обгортки; призначений для бенчмарків і паритету з `splits/test.jsonl` |
| `--text TEXT` / `--text-file FILE` | джерело тексту (`--text-file -` = stdin) |
| `--verbalizer-dir DIR` | каталог neural verbalizer (`lilnormalizer-uk` або legacy `gemma-int8`) |
| `--models-dir DIR` | каталог моделей для автопошуку verbalizer |

Режими для `lilnormalizer-uk`:
- **типовий (без `--raw`, HolosTTS-режим)** — повний контекст моделі плюс детермінована обгортка: правила для дат/років/16-значних карток (без розрізання 28-значних IBAN), захист латиниці без цифр/індексів, email, URL без цифр (URL із цифрами на кшталт `https://example.com/path?x=1` вербалізуються), кириличних ініціалів (`Т. Г.`) та римських цифр (`XVII`), видалення емодзі (`DROP_DELETE`), `postfix` (`одна тисяча` → `тисяча`), капіталізація початку речення та збереження наголосів U+0301. Набір `tests/lil_verbalizer_golden.tsv` (61/61) перевіряє саме цей режим, а не повний паритет із `splits/test.jsonl`.
- **`--raw`** — чистий вихід моделі `lilnormalizer-uk` без обгортки й винятків (лише збереження наголосів U+0301), цільовий режим для звірки з Python-референсом та `splits/test.jsonl`.

Невідомий `--mode` → код `2`. Оригінал не замінюється на порожній/невдалий
результат (крім спанів із `DROP_DELETE` / `EMOJI`).

## `phonemes`

```bash
holos-cli phonemes "Привіт, світ!"
holos-cli phonemes --raw-stress "Привіт, світ!"
```

Друкує фонеми (по рядку на частину/речення) через контекстний `lilstressor-uk`
(або словник + accentor-lite без нього). Потрібен `stress.trie`
(`--models-dir` / `HOLOS_MODELS_DIR` / `HOLOS_TRIE`). Опції: `--raw-stress`,
`--text`, `--text-file`, `--models-dir`. TTS-модель не завантажується.

## `stress`

```bash
holos-cli stress "Привіт, світ!"
```

Друкує текст із наголосами U+0301 (той самий шлях, що під час синтезу):
ручний наголос > `HOLOS_STRESS_USER` / `stress_user.txt` > `lilstressor-uk`
INT8 > `stress.trie` + accentor-lite (фолбек). Опції: `--text`, `--text-file`,
`--models-dir`. Потрібен `stress.trie`.

## `clone`

```bash
holos-cli clone --name "Мій голос" sample.wav
holos-cli clone --name "Мій голос" --force --speakers-dir ./speakers sample.wav
holos-cli clone --name "З мікрофона" --voice-encoder ./voice_encoder.onnx - < sample.wav
```

| Опція | Опис |
|---|---|
| `--name NAME` | обов'язково; 1–40 символів: Unicode-літери/цифри, пробіл, `_`, `-`; пробіли по краях обрізаються |
| `--force` | перезаписати наявний клонований голос |
| `--speakers-dir DIR` | каталог голосів (типово `HOLOS_SPEAKERS_DIR` або `speakers/` поруч із моделями) |
| `--voice-encoder FILE` | шлях до `voice_encoder.onnx` (інакше `HOLOS_VOICE_ENCODER` або `$MODELS/voice_encoder.onnx`) |
| `--models-dir DIR` | каталог моделей: для енкодера і перевірки конфлікту з пресетами |
| `--threads N` | потоки ORT для енкодера |
| `WAV \| -` | позиційний аргумент: WAV-файл або `-` (читати WAV зі `stdin`) |

Особливості:

- TTS-модель **не завантажується** — потрібні лише `voice_encoder.onnx` (і
  каталог моделей для перевірки пресетів; без `--models-dir` перевірка пресетів
  пропускається).
- WAV: PCM16/24/32 або IEEE float32, будь-яка частота й кількість каналів
  (береться перший канал, ресемпл у 24 кГц mono), ≤ 16 МБ і ≤ 60 с.
- Результат: `speakers/<name>.npy` — numpy-сумісний 1-D `float32[256]`
  (енбеддінг голосу; використовується синтезом нарівні з пресетами).
- Назва пресета заборонена (код `2`); наявний клон без `--force` → код `1`;
  некоректний WAV/відсутній енкодер → код `1`; некоректне ім'я → код `2`.
- Після успіху в `stderr`: `[holos] голос '<name>' збережено: <шлях> (...)`.

## `delete-voice`

```bash
holos-cli delete-voice --name "Мій голос"
holos-cli delete-voice "Мій голос" --speakers-dir ./speakers
```

Видаляє `speakers/<name>.npy`. `--name NAME` або позиційний аргумент (рівно
одне джерело). `--speakers-dir DIR`, `--models-dir DIR` (щоб не дати видалити
пресет). Видалити пресет або невідомий голос → код `1`. TTS-модель не
завантажується.

## `version`, `help`

```bash
holos-cli version          # або --version
holos-cli help             # те саме, що --help / -h
holos-cli help synth       # довідка окремої команди
```

Версія — `PROJECT_VERSION` CMake (наразі `0.9.2`).

## Див. також

- [MCP.md](MCP.md) — MCP-сервер і stdio-проксі `holos-mcp`.
- [API.md](API.md) — HTTP/WS API сервера (той самий пайплайн `Pipeline`).
- [CONFIGURATION.md](CONFIGURATION.md) — змінні середовища.
- [PORTABLE.md](PORTABLE.md) — розташування бінарників у портативних збірках.
