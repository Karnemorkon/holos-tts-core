# 🎙 v0.8.10 — ліміти тексту в символах і експорт великих текстів

## Виправлено #16: ліміт тексту рахував байти, а не символи

Раніше ліміт 50 000 рахувався в байтах UTF-8, тому кириличний текст (2 байти на
символ) упирався в ліміт приблизно на 25–27 тисячах символів. Тепер усі ліміти
рахуються в **Unicode code points**:

- 27 000 кириличних символів проходять; 50 000 — це справжні 50 000 символів,
  50 001 відхиляється з фактичною кількістю;
- мінімум для одиночного тексту — 10 символів після обрізання пробілів;
- сумарний ліміт діалогу перевіряється до синтезу й до перевірки голосу (HTTP і WS).

## Що нового

- **Лічильники символів у Web UI**: для одиночного тексту й для діалогу (сума всіх
  реплік) із підсвіткою перевищення та блокуванням кнопки синтезу.
- **Ліміти через змінні середовища** (типово `50000`, `0` = без ліміту):
  - `HOLOS_MAX_TEXT_CHARS` — для стрімінгових шляхів: WebSocket (одиночний текст і
    діалог), `/v1/audio/speech` з `stream: true`;
  - `HOLOS_MAX_NONSTREAM_CHARS` — для шляхів із повним WAV/base64 у памʼяті:
    `/api/synthesize`, `/api/synthesize_dialogue`, `/v1/audio/speech` без стріму;
  - чинні значення видно в `GET /healthz` (`max_text_chars`, `max_nonstream_chars`).
- **Потоковий WAV-експорт для великих текстів**: у Web UI одиночні тексти понад
  5000 code points і всі діалоги синтезуються з `export: true` — сервер потоково
  пише WAV на диск (`HOLOS_EXPORT_DIR`, типово `/tmp/holos-exports`, TTL 6 год) і
  віддає через `GET /api/exports/{id}` із підтримкою `Range`. Скасування прибирає
  недописаний файл. Це прибирає накопичення PCM у браузері та великі буфери в RAM.
- **WebSocket**: збільшено ліміт розміру повідомлення відповідно до ліміту тексту
  (50 000 кириличних символів або емодзі, зокрема з JSON-екрануванням, проходять).

## Інші зміни з 0.8.9

- Tauri-лаунчер оновлює каталог 17 CC0-голосів із датасету під час запуску.
- Виправлено Windows-смоук CI (UTF-8 вивід назв голосів).

## Оновлення

- **Docker**: `morkon06/holostts-core:0.8.10` (multi-arch amd64/arm64) або `latest`;
  якщо у вас ще 0.8.9 — достатньо оновити образ, моделі й каталог голосів сумісні.
- **Портативні збірки** (Linux tar.gz, AppImage, Windows zip/setup) — у розділі
  Assets цього релізу.
- Для 200 сторінок DocX (~600 000 символів ≈ 11 год аудіо ≈ 1.9 ГБ WAV) підніміть
  `HOLOS_MAX_TEXT_CHARS` (або `0`) і використовуйте Web UI/WS з `export: true`;
  переконайтеся, що під `HOLOS_EXPORT_DIR` достатньо місця (у Docker краще змонтувати
  окремий volume).

## Як підняти ліміт у Windows-інсталяторі або AppImage

Окремого поля в GUI чи конфіг-файлу для лімітів немає — вони задаються змінними
середовища, які десктопний лаунчер (Tauri) успадковує й передає sidecar-серверу.
Web UI після запуску читає `/healthz`, тому лічильник одразу показує новий ліміт.
Зміни діють після повного перезапуску застосунку.

| Змінна | Що обмежує | Типово |
|---|---|---|
| `HOLOS_MAX_TEXT_CHARS` | Web UI, WebSocket, `/v1/audio/speech` зі `stream: true` | `50000` |
| `HOLOS_MAX_NONSTREAM_CHARS` | `/api/synthesize`, HTTP-діалог, OpenAI без стріму | `50000` |
| `HOLOS_EXPORT_DIR` | тимчасові WAV для великих текстів у UI (`export: true`) | `/tmp/holos-exports` |

`0` = без ліміту (мінімум 10 символів для одиночного тексту лишається). Значення
рахуються в Unicode code points. Для UI достатньо `HOLOS_MAX_TEXT_CHARS`, для API
краще задати обидві.

**Windows-інсталятор (NSIS)** — постійно для користувача:

```powershell
setx HOLOS_MAX_TEXT_CHARS 200000
setx HOLOS_MAX_NONSTREAM_CHARS 200000
setx HOLOS_EXPORT_DIR "$env:LOCALAPPDATA\holos-tts\exports"
```

Перезапустіть HolosTTS; якщо ярлик бачить старі значення — вийдіть із сеансу Windows
або перезапустіть Explorer. Разова зміна без `setx` — запуск із PowerShell:

```powershell
$env:HOLOS_MAX_TEXT_CHARS = "200000"
$env:HOLOS_MAX_NONSTREAM_CHARS = "200000"
$env:HOLOS_EXPORT_DIR = "$env:LOCALAPPDATA\holos-tts\exports"
& "$env:LOCALAPPDATA\HolosTTS\holos-tts.exe"
```

Типово інсталятор ставить застосунок у `%LOCALAPPDATA%\HolosTTS\` (якщо під час
встановлення обрано інший каталог — підставте свій шлях). На Windows варто явно
задати `HOLOS_EXPORT_DIR`: типовий `/tmp/holos-exports` там означає
`C:\tmp\holos-exports`, куди звичайний користувач може не мати права писати.

**AppImage** — разово з термінала:

```bash
HOLOS_MAX_TEXT_CHARS=200000 \
HOLOS_MAX_NONSTREAM_CHARS=200000 \
HOLOS_EXPORT_DIR="$HOME/.local/share/holos-tts-core/exports" \
./holos-tts-core-0.8.10-x86_64.AppImage
```

Щоб діяло при запуску з меню/ярлика, створіть `~/.config/environment.d/90-holos.conf`
(системи із systemd):

```ini
HOLOS_MAX_TEXT_CHARS=200000
HOLOS_MAX_NONSTREAM_CHARS=200000
HOLOS_EXPORT_DIR=/home/ВАШ_КОРИСТУВАЧ/.local/share/holos-tts-core/exports
```

і перезайдіть у сеанс. Надійніша альтернатива без залежності від DE — невеликий
wrapper-скрипт:

```bash
#!/bin/sh
export HOLOS_MAX_TEXT_CHARS=200000
export HOLOS_MAX_NONSTREAM_CHARS=200000
export HOLOS_EXPORT_DIR="$HOME/.local/share/holos-tts-core/exports"
exec "$HOME/Applications/holos-tts-core-0.8.10-x86_64.AppImage" "$@"
```

Зробіть його виконуваним (`chmod +x`) і запускайте замість AppImage. Типовий
`/tmp/holos-exports` в AppImage зазвичай працює; змінюйте шлях, якщо `/tmp`
обмежений.

**Перевірка:** у Web UI лічильник покаже `Символів: 0 / 200000` або
`Символів: 0 (без ліміту)`; у логах sidecar буде рядок
`text limits (code points): stream=... nonstream=...` (Windows:
`%LOCALAPPDATA%\holos-tts\logs\sidecar.log`; AppImage:
`~/.local/share/holos-tts-core/logs/sidecar.log`).

## Перевірка

- Unit: `test_text_limits` + ctest 82/82 (3 golden skipped).
- Інтеграційні тести: 59/59 (REST/OpenAI/WS ліміти, експорт/Range, скасування, TTL).
- Env-тести: 23/23 (`100/20`, `0/0`, некоректні значення, права тек, очищення).
- Web UI у Chrome: лічильники, експорт і відтворення, діалог, скасування, без
  помилок консолі.
