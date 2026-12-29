# holos-tts-core

[![Stand With Ukraine](https://raw.githubusercontent.com/vshymanskyy/StandWithUkraine/main/banner-direct-single.svg)](https://stand-with-ukraine.pp.ua)
[![Made in Ukraine](https://img.shields.io/badge/made_in-Ukraine-ffd700.svg?labelColor=0057b7)](https://stand-with-ukraine.pp.ua)
[![CI](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/ci.yml/badge.svg)](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/ci.yml)
[![Docker](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/docker.yml/badge.svg)](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/docker.yml)
[![Portable](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/portable.yml/badge.svg)](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/portable.yml)
[![Docker Hub](https://img.shields.io/badge/docker-morkon06%2Fholostts--core-blue)](https://hub.docker.com/r/morkon06/holostts-core)
[![Release](https://img.shields.io/github/v/release/Karnemorkon/holos-tts-core)](https://github.com/Karnemorkon/holos-tts-core/releases/latest)

> **English summary:** production-ready Dockerized **Ukrainian text-to-speech** service
> (REST + OpenAI-compatible + WebSocket + Web UI, port 8004) in **C++20 + ONNX Runtime** —
> no Python at runtime. 17 CC0 voices, voice cloning, neural verbalization, contextual
> Ukrainian stress (`lilstressor-uk` INT8, 97.75% on `uk-stressbench` dev500),
> multi-speaker dialogue and English transliteration; native CLI (`holos-cli`) and
> MCP server (`/mcp` + `holos-mcp` stdio proxy); multi-arch `linux/amd64` + `linux/arm64`.
> Current release: **0.9.3**.

Нативне C++ ядро українського синтезу мовлення: один бінарник + ONNX Runtime, без Python
у рантаймі. Перший запуск довантажує моделі (~0.7 ГБ, багатоетапний бандл
`holos-onnx`) у named volume.

<details>
<summary>Відмова від відповідальності / Disclaimer</summary>

* **UA:** Цей проєкт є незалежною аматорською розробкою (нативною C++ обгорткою) і **не є офіційним продуктом** автора оригінальної нейромережі. Він жодним чином не афілійований, не спонсорується і не підтримується розробником [patriotyk](https://github.com/patriotyk). Усі права на оригінальні моделі, ваги та препроцес належать їхньому законному автору. Проєкт надається «як є» (as is), автор цієї обгортки не несе відповідальності за можливі збої чи використання сервісу.
* **EN:** This project is an independent, community-driven native C++ wrapper and **is not an official product** of the original neural network creator. It is not affiliated with, endorsed, or sponsored by [patriotyk](https://github.com/patriotyk). All rights to the original models and weights belong to their respective owner. The software is provided «as is», without warranty of any kind.

</details>

## Можливості

- **Синтез українською** 24 кГц: 17 пресетів голосів (**CC0**) + **клонування голосу з WAV**
  (клон зберігається під власним імʼям і стає звичайним `voice` для REST/OpenAI API).
  Каталог голосів — [Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0);
  міграція зі старих `Speaker_*` — [docs/MIGRATION.md](docs/MIGRATION.md).
- **Нативний C++20**: Drogon HTTP/WS + ONNX Runtime; без Python, PyTorch і Gradio у рантаймі.
- **Автовербалізація**: `neural` (`lilnormalizer-uk` v11: 3 INT8 ONNX-графи + детерміновані
  guardrails, типово), `rule` (C++ регулярки) або `off`; legacy Gemma-3-270M int8
  лишається для відкату;
  наголос — контекстний `lilstressor-uk` INT8 (22,4 МБ, Apache-2.0; 97,75% на
  `uk-stressbench` dev500 проти 84,27% у словниковому фолбеку `stress.trie` +
  accentor-lite, див. docs/ARCHITECTURE.md та docs/BENCHMARKS.md).
- **Потоковий синтез**: REST-стрім (`/v1/audio/speech`), WebSocket `/api/ws/synthesize`
  (PCM16-чанки) і вбудований Web UI.
- **Прев'ю голосів у Web UI**: кнопка 🔊 біля кожного вибору голосу (одиночний текст і
  сегменти діалогу) — коротке передзвучання обраного голосу одразу, без повного синтезу.
- **Діалоговий (мульти-спікер) синтез**: `POST /api/synthesize_dialogue` — кілька
  сегментів з різними голосами й темпом, опційні `start_offset_ms` для поліфонії
  (накладання голосів); у Web UI — вкладка «Діалог (мульти-спікер)» з редактором
  сегментів, drag&drop та імпортом/експортом JSON. Діалог підтримує і WebSocket
  (`{"dialogue": true, "segments": [...]}` + прогрес `phase:"segment"`).
- **Транслітерація англійської**: словник `get_uk` + rule-based fallback для невідомих
  слів і контракцій (`state-of-the-art` → «стейт-ов-зе-арт», `e-mail` → «е-мейл»);
  невідомі all-caps абревіатури ≤6 літер спеллюються, токени з цифрами (`4G`, `COVID-19`)
  лишаються без змін; регресійні тести.
- **API-паритет з HolosTTS-hybrid**: та сама схема запитів/відповідей, тривалість аудіо Δ ≤0.02 с.
- **Нативний CLI `holos-cli`**: синтез WAV/PCM, потоковий вивід `--stream` (raw PCM у stdout або потоковий WAV), `info`, `voices`, `verbalize`, `phonemes`, `stress`, `clone`, `delete-voice`; працює без сервера й Python.
- **MCP-сервер**: `POST /mcp` (stateless Streamable HTTP, JSON-RPC 2.0) із 7 інструментами (`synthesize`, `synthesize_dialogue`, `list_voices`, `clone_voice`, `delete_voice`, `verbalize`, `info`) і stdio-проксі `holos-mcp` для MCP-клієнтів.
- **Docker**: multi-arch образ ~290 МБ (amd64 + arm64), named volumes, healthcheck, ліміти CPU/RAM.
- **Портативні збірки без Docker**: Linux x64 (AppImage з GUI, tar.gz) і Windows x64
  (NSIS-інсталятор, zip); 27 ctest-перевірок (unit/golden + CLI).

## Швидкий старт

```bash
git clone https://github.com/Karnemorkon/holos-tts-core.git
cd holos-tts-core
docker compose up -d --build
curl http://localhost:8004/healthz
# Web UI: http://localhost:8004/
# логи першого запуску: docker compose logs -f holos-core
```

Ознака готовності:
`{"status":"ok","engine":"holos-tts-core-native","version":"0.9.3","verbalizer":"neural+rule","stress":"dictionary-lilstressor","lilstressor_loaded":true,"lilstressor":"/app/models/stress/lilstressor-int8/model.onnx","cloning":true,...}`.

Потрібен Docker + Compose і ≥1 ГБ RAM (`lilnormalizer-uk`-дефолт тримає ~0.6 ГБ RSS;
legacy Gemma — ~1.1 ГБ; rule-only — ~468 МБ).
Сервіс `downloader` довантажує лише відсутні файли, а каталог голосів оновлює
завжди (17 голосів, ~21 КБ), тож оновлення образу не тягне моделі заново.

Перший синтез (WAV `out.wav`):

```bash
curl -s -X POST http://localhost:8004/v1/audio/speech \
  -H 'Content-Type: application/json' \
  -d '{"input":"Привіт, світе! Це тест синтезу мовлення українською.","voice":"Жіноче контральто · доросле · темне"}' \
  -o out.wav
```

## Docker Hub

Образ: [`morkon06/holostts-core`](https://hub.docker.com/r/morkon06/holostts-core) —
multi-arch **linux/amd64 + linux/arm64**. Публікується лише з тегів `v*`:
`0.9.3` (пін релізу) і `latest`. Тегів `sha-*` більше немає.

Образ **не містить моделей**. Найпростіше — compose з репозиторію: замініть у
`docker-compose.yml` блок `build:` на `image: morkon06/holostts-core:0.9.3`, сервіс
`downloader` довантажить моделі. Повний приклад, ліміти й альтернативи —
[docs/CONFIGURATION.md](docs/CONFIGURATION.md#docker-hub).

## Портативні збірки (без Docker)

Готові файли — у [Releases](https://github.com/Karnemorkon/holos-tts-core/releases):

| Платформа | Файл | Мінімум |
|---|---|---|
| Linux x64, GUI | `holos-tts-core-<версія>-x86_64.AppImage` | Debian 13+/Ubuntu 24.04+, WebKitGTK 4.1, FUSE2 |
| Linux x64 | `holos-tts-core-<версія>-linux-x64.tar.gz` | glibc ≥ 2.35 (Ubuntu 22.04+) |
| Windows x64 | `holos-tts-core-<версія>-windows-x64-setup.exe` / `-windows-x64.zip` | Windows 10/11 + VC++ 2015–2022 |

Усі збірки довантажують моделі (~0.7 ГБ, бандл `holos-onnx`) при першому запуску. У Linux `tar.gz` і
Windows `zip` також є `bin/holos-cli` (`holos-cli.exe`) і `bin/holos-mcp` (`holos-mcp.exe`); сервер
усіх збірок відкриває `POST /mcp`. Вимоги, DE-нюанси (GNOME/XFCE/LXQt/тайли), Wayland+NVIDIA і
логи — [docs/PORTABLE.md](docs/PORTABLE.md).

## Моделі

Моделі публічні: **[Morkon/holos-native-models](https://huggingface.co/Morkon/holos-native-models)**
(повний репозиторій ~1.8 ГБ, типовий набір — ~0.7 ГБ; fp32/legacy — лише за потреби).
Каталог голосів — окремий датасет
**[Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0)**
(runtime-підкаталоги `onnx/`, `onnx-int8/`, `mlx/`, `litert/`; 17 голосів).

```bash
pip install huggingface_hub
python3 scripts/download_models.py --out models
```

Склад, legacy M2M100 і примусове перезавантаження — [docs/MODELS.md](docs/MODELS.md).

## Наголоси та паузи

- **Автонаголос**: контекстна модель `lilstressor-uk` INT8 для омонімів і невідомих
  слів (фолбек без неї — `stress.trie` + accentor-lite) — див. «Можливості» та
  docs/ARCHITECTURE.md. Відкат: `HOLOS_STRESS_BACKEND=legacy`.
- **Ручний наголос у тексті**: поставте `+` після голосної, на якій має бути наголос:
  `зам+ок` → `замóк`, `ка+ва` → `кáва`, `но+ги` → `нóги`. Працює і в звичайному
  режимі, і в `raw_stress`. Якщо `+` стоїть не після голосної (`к+ава`), наголос
  автоматично переноситься на наступну голосну.
- **Словник користувача `stress_user.txt`** (у каталозі `models`, поряд зі
  `stress.trie`): додайте слова у форматі `ка+ва` — ваші записи мають перевагу над
  контекстною моделлю й основним словником. Це дозволяє виправляти невірні наголоси
  без перезбірки.
  **Редагувати зручніше у веб-інтерфейсі: вкладка «Наголоси»** (додавання,
  видалення із підтвердженням, зміни застосовуються одразу). Файл можна правити
  й вручну (у файлі є пояснення та приклади) — після перезапуску програми.
  Інший шлях задається змінною `HOLOS_STRESS_USER`; в AppImage файл лежить у
  `~/.local/share/holos-tts-core/stress_user.txt` (моделі в образі read-only).
- **Паузи між реченнями**: текст ділиться по реченнях (після `.!? `), а між частинами
  додається пауза 0.3 с — речення не злипаються. Довге речення, що перевищує ліміт
  однієї генерації, розривається також на межі речення, а не посеред тексту.

## API

`POST /api/synthesize`, `POST /api/synthesize_dialogue` (мульти-спікер), `POST /api/verbalize`, `GET /api/voices`, `POST/DELETE /api/voices`,
`GET/POST /api/stress-user`, `DELETE /api/stress-user/{word}` (словник наголосів),
`GET /healthz`, OpenAI-сумісний `POST /v1/audio/speech`, WebSocket `/api/ws/synthesize`
і MCP-сервер `POST /mcp` (Streamable HTTP, JSON-RPC 2.0). Автентифікації немає; докладно —
[docs/API.md](docs/API.md), [docs/CLI.md](docs/CLI.md), [docs/MCP.md](docs/MCP.md).

## Документація

| Документ | Про що |
|---|---|
| [API](docs/API.md) | REST, OpenAI, WebSocket, клонування голосу |
| [CLI](docs/CLI.md) | `holos-cli`: synth/--stream, info, voices, clone, delete-voice |
| [MCP](docs/MCP.md) | `/mcp` (Streamable HTTP) і stdio-проксі `holos-mcp` |
| [Конфігурація](docs/CONFIGURATION.md) | змінні, теги образів, compose, ліміти |
| [Моделі](docs/MODELS.md) | склад, завантаження, legacy-вербалізатор |
| [Міграція 0.8.9](docs/MIGRATION.md) | 29 CC0 → 17 CC0-голосів, приклади, відкат |
| [Реліз 0.9.3](docs/RELEASE-0.9.3.md) | `lilnormalizer-uk` v11 INT8, виправлення обгортки вербалізатора, `--raw` |
| [Реліз 0.9.2](docs/RELEASE-0.9.2.md) | контекстний наголос `lilstressor-uk` INT8 |
| [Реліз 0.9.1](docs/RELEASE-0.9.1.md) | CLI, MCP, спільний пайплайн, стрімінг |
| [Реліз 0.9.0](docs/RELEASE-0.9.0.md) | `lilnormalizer-uk` за замовчуванням і транслітерація |
| [Архітектура](docs/ARCHITECTURE.md) | пайплайн, стрес, вербалізація, структура |
| [Бенчмарки](docs/BENCHMARKS.md) | латентність, RSS, паритет з hybrid, методика |
| [Збірка з джерела](docs/BUILDING.md) | cmake, golden-тести, нативний запуск |
| [Портативні збірки](docs/PORTABLE.md) | AppImage, tar.gz, Windows, DE-нюанси |
| [Дорожня карта](docs/ROADMAP.md) | M0–M10 і подальші плани |

## Ліцензія та подяки

- **Цей репозиторій** (ядро, сервер, UI, оптимізації): [MIT](LICENSE).
- **Вбудовані голоси** (17 пресетів): [CC0-1.0](https://creativecommons.org/publicdomain/zero/1.0/),
  датасет [Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0).
- **Нейромережа HolosTTS** (ваги бандла `holos-onnx`: `encoder/prosody/decoder`.onnx) належить автору
  **[patriotyk](https://github.com/patriotyk)** і розповсюджується за MIT:
  [github.com/patriotyk/HolosTTS](https://github.com/patriotyk/HolosTTS) ·
  [huggingface.co/patriotyk/HolosTTS](https://huggingface.co/patriotyk/HolosTTS).
  Сервіс завантажує дзеркало ваг з [Morkon/holos-native-models](https://huggingface.co/Morkon/holos-native-models).
- **Вербалізація**: `verbalizer/lilnormalizer-uk` — [skypro1111/lilnormalizer-uk](https://huggingface.co/skypro1111/lilnormalizer-uk)
  v11 (3 INT8 ONNX-графи, 12,75M параметрів, 14,1 МБ); ваги під Apache-2.0
  (`NOTICE.md` для INT8-похідної), C++ інтеграція — MIT. Опційний high-parity
  варіант (2 FP32 + INT8 `decoder_step`, 35,1 МБ) — `verbalizer/lilnormalizer-uk-parity`
  (`--with-lilnormalizer-parity`, `HOLOS_VERBALIZER_DIR`).
  Legacy `verbalizer/gemma-int8` — квантована похідна Gemma 3 270M
  (© Google, [Gemma Terms of Use](https://ai.google.dev/gemma/terms)) та
  [skypro1111/gemma-3-270m-uk-verbalizer](https://huggingface.co/skypro1111/gemma-3-270m-uk-verbalizer);
  legacy M2M100 — [Helsinki-NLP](https://huggingface.co/Helsinki-NLP) / [skypro1111](https://huggingface.co/skypro1111).
- **Наголос**: [lilstressor-uk](https://huggingface.co/skypro1111/lilstressor-uk)
  (Apache-2.0; INT8-ваги в `Morkon/holos-native-models` із `LICENSE-APACHE-2.0.txt`
  і `NOTICE.md`), [ukrainian-word-stress](https://github.com/patriotyk/ukrainian-word-stress),
  [ipa-uk](https://github.com/patriotyk/ipa-uk), [ukrainian-accentor](https://github.com/egorsmkv/ukrainian-accentor).
- **Залежності**: ONNX Runtime, Drogon, marisa-trie, utf8proc, PCRE2, nlohmann_json,
  dr_wav — див. `cmake/` і `docker/Dockerfile`.

Проєкт не афілійований з автором моделі; права на нейромережу належать її автору.
