# MCP (`/mcp` і `holos-mcp`)

`holos-server` надає **MCP-сервер** (Model Context Protocol) на
`POST http://127.0.0.1:8004/mcp`: stateless **Streamable HTTP**, JSON-RPC 2.0,
відповіді у JSON (без SSE-потоку й без сесій). Той самий сервер використовує
спільний пайплайн `holos::Pipeline`, що й REST/WS API та `holos-cli`.

Для MCP-клієнтів, які вміють лише stdio, призначений окремий проксі
**`holos-mcp`**: читає newline-delimited JSON-RPC зі stdin, пересилає кожне
повідомлення POST-ом на `/mcp` і друкує відповіді в stdout.

Де лежить:

| Збірка | Сервер `/mcp` | Проксі `holos-mcp` |
|---|---|---|
| Docker-образ | `http://<host>:8004/mcp` | `holos-mcp` у `PATH` (`/opt/holos/bin/holos-mcp`) |
| Linux tar.gz | `http://127.0.0.1:8004/mcp` | `bin/holos-mcp` |
| Windows portable ZIP | `http://127.0.0.1:8004/mcp` | `bin\holos-mcp.exe` |
| AppImage / NSIS | `http://127.0.0.1:<порт>/mcp` | у графічних бандлах проксі немає — доступний лише HTTP `/mcp` |
| Збірка з джерела | `http://127.0.0.1:<порт>/mcp` | `build/holos-mcp` |

Автентифікації немає — як і в решті API. Не відкривайте порт у публічну мережу
без reverse proxy; MCP-інструменти можуть створювати й видаляти клоновані голоси.

## HTTP-протокол

- Метод: лише `POST`; інші методи → `405` з `Allow: POST` і JSON
  `{"detail":"MCP endpoint: використовуйте POST /mcp"}`.
- Тіло: одне JSON-RPC 2.0 повідомлення (`jsonrpc: "2.0"`, `method`, опційно
  `id`, `params`), `Content-Type: application/json`.
- Відповідь: `application/json`, JSON-RPC 2.0 `result` або `error`. Заголовок
  `Accept` не перевіряється; `Mcp-Session-Id` не видається й не потрібен
  (сервер stateless). Запити `tools/list`/`tools/call` можна слати одразу, без
  `initialize` (але клієнти, що вимагають handshake, його проходять).
- **Нотифікації** (повідомлення без `id`, напр. `notifications/initialized`) →
  `202 Accepted` з порожнім тілом; відповіді JSON-RPC не надсилається.
- Некоректний JSON → `error.code = -32700` (`Parse error`) з `id: null`;
  не-обʼєкт або відсутність `jsonrpc: "2.0"`/`method` → `-32600` (`Invalid
  Request`); невідомий метод → `-32601` (`Method not found`).

### Версії протоколу

Підтримуються (від новішої до старішої):
`2026-07-28`, `2025-11-25`, `2025-06-18`, `2025-03-26`, `2024-11-05`.

`initialize` повертає запитану `protocolVersion`, якщо вона зі списку; інакше —
найновішу `2026-07-28`. `capabilities`: `{"tools":{"listChanged":false}}`,
`serverInfo`: `{"name":"holos-tts-core","version":"<версія>"}`.

### Методи

| Метод | Відповідь |
|---|---|
| `initialize` | `protocolVersion`, `capabilities.tools`, `serverInfo`, `instructions` |
| `ping` | порожній обʼєкт `{}` |
| `server/discover` | `resultType: "complete"`, `ttlMs: 0`, `cacheScope: "private"`, `supportedVersions`, `capabilities.tools`, `_meta["io.modelcontextprotocol/serverInfo"]`, `instructions` |
| `tools/list` | `resultType: "complete"`, `ttlMs: 0`, `cacheScope: "private"`, `tools: [...]` — 7 інструментів (нижче) |

Кожен успішний результат (включно з `initialize`, `tools/call` і `ping`) містить
`resultType: "complete"` згідно з ревізією `2026-07-28`; старіші клієнти
ігнорують це поле.
| `tools/call` | `params: {name, arguments?}` → результат інструмента |
| нотифікації | `202` без тіла |

Невідомий метод → JSON-RPC помилка `-32601`.

## Інструменти

Усі сім інструментів повертають MCP-результат
`{"content":[{"type":"text","text":"<JSON>"}, ...], "isError": false}`. Для
`synthesize` і `synthesize_dialogue` перший елемент `content` — аудіо:
`{"type":"audio","data":"<base64 WAV>","mimeType":"audio/wav"}` (24 кГц, mono,
PCM16), другий — метадані текстом (JSON). Структурованого `structuredContent`
немає — JSON лежить у `text`-елементі.

### `synthesize` — синтез тексту в WAV

| Аргумент | Тип | Опис |
|---|---|---|
| `text` | string (обовʼязково) | 10…`max_nonstream_chars` code points після trim (типово 10…50000) |
| `voice` | string | пресет, клонований голос або OpenAI-аліас; типово перший голос каталогу |
| `speed` | number | `0.25–4.0`, типово `1.0` |
| `raw_stress` | boolean | `true` — без автонаголосу (лише `+`/U+0301 з тексту); типово `false` |
| `auto_verbalize` | string | `neural` (типово), `rule`, `off`; legacy bool/int: `true`/`1` → `neural`, `false`/`0` → `off`; інші значення → помилка інструмента |

Метадані (JSON у `text`):

```json
{
  "format": "wav",
  "sample_rate": 24000,
  "duration_sec": 1.77,
  "voice": "Жіноче контральто · доросле · темне",
  "provider": "CPUExecutionProvider",
  "model_format": "bundle",
  "verbalized_text": "...",
  "timings": {
    "parts": 1, "vb_ms": 0, "phon_ms": 2.1, "ort_ms": 1450.2,
    "encode_ms": 0, "ttfb_ms": -1, "total_ms": 1460.4
  }
}
```

`ttfb_ms` для не-потокового синтезу завжди `-1`; `total_ms` заповнюється.

### `synthesize_dialogue` — діалог/поліфонія в один WAV

| Аргумент | Тип | Опис |
|---|---|---|
| `segments` | array (обовʼязково) | 1…200 обʼєктів-реплік |
| `segments[].text` | string (обовʼязково) | непорожній текст репліки (мінімум 10 символів не вимагається) |
| `segments[].voice` | string | голос репліки (типово перший пресет) |
| `segments[].speed` | number | `0.25–4.0` |
| `segments[].raw_stress` | boolean | без автонаголосу |
| `segments[].auto_verbalize` | string | `neural`/`rule`/`off` (та legacy bool/int, як у `synthesize`) |
| `segments[].start_offset_ms` | number | абсолютний початок репліки від початку аудіо, `0–600000` мс; без поля — послідовно за попередньою; перекриття змішуються |

Сумарний текст сегментів (після trim) — не більше `max_nonstream_chars`
(типово 50000) code points. Метадані:

```json
{
  "format": "wav", "sample_rate": 24000, "duration_sec": 3.52,
  "provider": "CPUExecutionProvider", "model_format": "bundle",
  "segments": [{
    "index": 0, "voice": "...", "speed": 1.0, "text": "...",
    "verbalized_text": "...", "duration_sec": 1.4,
    "start_offset_ms": 0, "raw_stress": false, "auto_verbalize": "neural"
  }],
  "timings": { "parts": 2, "vb_ms": 0, "phon_ms": 3.1, "ort_ms": 3100.0,
               "encode_ms": 0, "ttfb_ms": -1, "total_ms": 3120.5 }
}
```

`auto_verbalize` у відповіді — фактичний режим (`neural`, `rule` або `off`).

### `list_voices`

Аргументів немає. Повертає JSON-текст:

```json
{
  "voices": ["<усі голоси: пресети + клони>"],
  "presets": ["<пресети з бандла/voices.json>"],
  "custom": ["<клоновані голоси>"],
  "default": "<перший пресет>",
  "cloning": true
}
```

### `clone_voice`

| Аргумент | Тип | Опис |
|---|---|---|
| `name` | string (обовʼязково) | 1–40 символів: літери/цифри/пробіл/`_`/`-`; імʼя пресета заборонене |
| `audio_base64` | string (обовʼязково) | WAV у base64: PCM16/24/32 або float32, будь-яка частота/канали, ≤ 60 с і ≤ 16 МБ |

Результат — JSON-текст:

```json
{
  "status": "ok",
  "voice": "Мій голос",
  "overwritten": false,
  "sample_rate": 24000,
  "duration_sec": 5.0,
  "timings": { "parts": 0, "vb_ms": 0, "phon_ms": 0, "ort_ms": 850.0,
               "encode_ms": 0, "ttfb_ms": -1, "total_ms": 0 }
}
```

Повторне збереження з тим самим імʼям перезаписує клон (`overwritten: true`).
Потрібен `voice_encoder.onnx`; якщо його немає — помилка
«клонування голосу вимкнено…».

### `delete_voice`

| Аргумент | Тип | Опис |
|---|---|---|
| `name` | string (обовʼязково) | назва клонованого голосу |

Результат: `{"status":"ok","voice":"<назва>"}`. Пресет видалити не можна;
невідомий голос → помилка інструмента.

### `verbalize`

| Аргумент | Тип | Опис |
|---|---|---|
| `text` | string (обовʼязково) | текст для розгортання цифр/дат/часу |
| `mode` | string | `neural` (типово), `rule`, `off`; legacy bool (`true` → `neural`, `false` → `off`) |

Результат:

```json
{ "text": "дві тисячі двадцять четвертий рік, пʼять відсотків",
  "changed": true, "mode": "rule" }
```

`mode` у відповіді — фактичний: `off` (текст без змін), `rule` (зокрема якщо
neural-модель недоступна) або `neural`. На відміну від REST `/api/verbalize`,
MCP-версія **строго** перевіряє `mode`: невідомий рядок → `isError: true`
(у REST невідомий режим тихо трактується як `neural`).

### `info`

Аргументів немає. Повертає JSON-текст зі станом сервера: `status`, `engine`,
`version`, `provider`, `threads`, `stress`, `voices`, `custom_voices`, `cloning`,
`max_text_chars`, `max_nonstream_chars`, `model_format` (`bundle`/`legacy`),
`verbalizer` (`neural+rule`/`rule`), `stress` (`dictionary-lilstressor`/
`dictionary-accentor`), `lilstressor_loaded`, шляхи `models_dir`, `onnx`,
`accentor`, `lilstressor`, `voice_encoder`, `speakers_dir`, `verbalizer_dir`;
для бандла також
`sample_rate`, `samples_per_frame`, `max_frames`, `streaming`; для legacy —
`streaming: false`.

## Помилки

- **Помилки протоколу** (JSON-RPC `error`): `-32700` parse error, `-32600`
  invalid request, `-32601` method not found, `-32602` невалідні params
  (`tools/call` без `name` або невідомий інструмент). Відповідь приходить з
  HTTP `200` і JSON-RPC конвертом.
- **Помилки інструмента** (HTTP `200`, JSON-RPC `result` з `isError: true`):
  закороткий/задовгий текст, невідомий голос, невалідний `speed`/`mode`/
  `start_offset_ms`, порожній `segments`, >200 сегментів, невалідний WAV чи
  base64, пресет у `clone_voice`/`delete_voice`, відсутній
  `voice_encoder.onnx`, збій синтезу. Текст помилки — у `content[0].text`
  українською.
- **Транспорт**: `405` на не-`POST`, `404` на інші шляхи; у `holos-mcp`
  помилка зʼєднання → JSON-RPC `error.code = -32000` (якщо в запиту був `id`) і
  рядок у `stderr`.

Приклад помилки інструмента:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "result": {
    "isError": true,
    "content": [{"type": "text", "text": "Текст закороткий (мінімум 10 символів)"}]
  }
}
```

## Приклади HTTP

### `initialize`, `tools/list`, `tools/call`

```bash
BASE=http://127.0.0.1:8004

curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","id":1,"method":"initialize",
  "params":{"protocolVersion":"2025-11-25","capabilities":{},
            "clientInfo":{"name":"curl","version":"1"}}}'

curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","method":"notifications/initialized"}' -o /dev/null -w '%{http_code}\n'
# 202

curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","id":2,"method":"tools/list"}' | python3 -m json.tool

curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","id":3,"method":"tools/call",
  "params":{"name":"synthesize","arguments":{
    "text":"Привіт, це тест MCP-синтезу.",
    "voice":"Жіноче контральто · доросле · темне",
    "auto_verbalize":"off"}}}' |
  python3 -c 'import sys,json,base64
r=json.load(sys.stdin)["result"]
a=[c for c in r["content"] if c["type"]=="audio"][0]
open("mcp.wav","wb").write(base64.b64decode(a["data"]))'
```

### `list_voices`, `verbalize`, `clone_voice`, `delete_voice`

```bash
curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","id":4,"method":"tools/call",
  "params":{"name":"verbalize","arguments":{"text":"У 2024 році 5%","mode":"rule"}}}'

# audio_base64 — вміст WAV у base64 (напр. згенерований вище mcp.wav)
python3 - <<'PY' > /tmp/clone.json
import base64, json
print(json.dumps({
  "jsonrpc": "2.0", "id": 5, "method": "tools/call",
  "params": {"name": "clone_voice", "arguments": {
    "name": "Мій MCP голос",
    "audio_base64": base64.b64encode(open("mcp.wav", "rb").read()).decode(),
  }}}))
PY
curl -s $BASE/mcp -H 'Content-Type: application/json' --data-binary @/tmp/clone.json

curl -s $BASE/mcp -H 'Content-Type: application/json' -d '{
  "jsonrpc":"2.0","id":6,"method":"tools/call",
  "params":{"name":"delete_voice","arguments":{"name":"Мій MCP голос"}}}'
```

## `holos-mcp` — stdio-проксі

```bash
holos-mcp --help
holos-mcp --version
holos-mcp                                 # HOLOS_MCP_URL або http://127.0.0.1:8004/mcp
holos-mcp --url http://127.0.0.1:9000/mcp
```

| Опція / змінна | Опис |
|---|---|
| `--url URL` | адреса MCP-ендпоінта (перевизначає `HOLOS_MCP_URL`) |
| `HOLOS_MCP_URL` | типово `http://127.0.0.1:8004/mcp` |
| `-h`, `--help` | довідка (stdout, exit 0) |
| `--version` | версія (stdout, exit 0) |
| невідомий аргумент / немає значення `--url` | повідомлення в stderr, exit 2 |

Підтримується лише `http://` (без TLS); для віддаленого сервера використовуйте
SSH-тунель або локальний reverse proxy. Проксі не буферизує повідомлення:
кожен рядок stdin (порожні рядки ігноруються, `\r`/`\n` обрізаються) — окремий
`POST` на `/mcp`; тіло відповіді друкується в stdout (з переведенням рядка) і
одразу скидається у буфер (`flush`). Порожня відповідь (напр. `202` на
нотифікацію) нічого не друкує. Усі логи — лише в `stderr`, щоб не ламати
stdio-транспорт MCP. На Windows stdin/stdout перемикаються в бінарний режим.

Якщо HTTP-запит не вдався (сервер не запущений, обрив зʼєднання) і в
повідомленні був `id`, проксі друкує JSON-RPC помилку
`{"jsonrpc":"2.0","id":...,"error":{"code":-32000,"message":"holos-mcp: ..."}}`.
Якщо сервер відповів HTTP ≥ 400, статус логується в `stderr`, а тіло (якщо є)
все одно передається в stdout.

### Підключення як MCP-сервер (stdio)

Типовий конфіг MCP-клієнта (Claude Desktop, Cursor, Cline тощо) — шлях до
`holos-mcp` має існувати, а `holos-server` має бути запущений:

```json
{
  "mcpServers": {
    "holos-tts": {
      "command": "/path/to/holos-tts-core/bin/holos-mcp",
      "args": ["--url", "http://127.0.0.1:8004/mcp"]
    }
  }
}
```

Windows:

```json
{
  "mcpServers": {
    "holos-tts": {
      "command": "C:\\path\\to\\holos-tts-core\\bin\\holos-mcp.exe",
      "args": ["--url", "http://127.0.0.1:8004/mcp"]
    }
  }
}
```

Docker (проксі всередині контейнера або на хості з опублікованим портом):

```json
{
  "mcpServers": {
    "holos-tts": {
      "command": "docker",
      "args": ["compose", "exec", "-i", "holos-core", "holos-mcp"]
    }
  }
}
```

Для клієнтів з нативною підтримкою Streamable HTTP достатньо вказати
`http://127.0.0.1:8004/mcp` (без проксі й без автентифікації).

## Ліміти й конфігурація

- `synthesize` і `synthesize_dialogue` обмежені `HOLOS_MAX_NONSTREAM_CHARS`
  (типово 50000 code points; `0` = без ліміту), бо повний WAV/base64
  повертається в памʼяті. `HOLOS_MAX_TEXT_CHARS` стосується потокових шляхів
  (WS/`/v1/audio/speech`), а не MCP-інструментів; обидва значення видно в
  `info`.
- Розмір тіла запиту обмежений 24 МБ (достатньо для WAV до 16 МБ у base64).
- Мінімум для `synthesize.text` — 10 code points після trim; для репліки
  діалогу мінімум лише непорожній текст.
- `holos-mcp` використовує невеликий власний HTTP/1.1-клієнт (сокети,
  POSIX/WinSock) без зовнішніх залежностей; підтримує `Content-Length` і
  `Transfer-Encoding: chunked`.

Див. також [CLI.md](CLI.md), [API.md](API.md),
[CONFIGURATION.md](CONFIGURATION.md).
