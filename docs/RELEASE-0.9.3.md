# 🎙 v0.9.3 — `lilnormalizer-uk` v11 INT8 та виправлення вербалізатора

Головна зміна релізу — оновлення типового нейронного вербалізатора до
[`skypro1111/lilnormalizer-uk`](https://huggingface.co/skypro1111/lilnormalizer-uk)
**v11** (INT8-похідні в `Morkon/holos-native-models`) і злиття PR #25 із
виправленнями C++-обгортки вербалізатора.

## Що нового

- **Обгортка (`src/core/verbalizer_lil.cpp`)**: повний контекст без розрізання
  тексту на фрагменти (вибір `cls`/`reading_mode` із `spans.onnx`), виправлено
  втрату пробілів у `postfix`, `lower_first_utf8`, захист IBAN/емодзі/дат,
  знахідний відмінок дат; емодзі з нормалізованого виводу видаляються.
  Збережено пріоритет ручного `+`/U+0301 і `stress_user.txt`, dict/legacy-фолбек.
- **Два режими вербалізації**:
  - типовий **HolosTTS-режим** (`verbalize()`) — із вузьким винятком для
    ініціалів (`Т. Г.`) та римських чисел (`XVII`), при цьому `п. 3.2`
    вербалізується; URL без цифр лишається як є, URL із цифрами вербалізується;
  - **`--raw` / `verbalize_raw()`** (`holos-cli`) — без винятків обгортки,
    цільовий режим для паритету з Python-референсом. Різниця режимів
    задокументована в [ARCHITECTURE.md](ARCHITECTURE.md) і [CLI.md](CLI.md).
- **`lilnormalizer-uk` v11 INT8** (дефолт): 12,75M параметрів, словник 681,
  3 INT8-графи (`encoder`, `spans`, `decoder_step`), **14,10 МБ** (було 13,36 МБ
  у v10). Опційний high-parity варіант (2 FP32 + INT8 `decoder_step`) —
  **35,03 МБ**, `--with-lilnormalizer-parity` / `HOLOS_VERBALIZER_DIR`.
  Golden оновлено до граматично слушного «кімната сорок дві».
- **Ліцензії**: похідні INT8-ваги — Apache-2.0
  (`verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt`, `NOTICE.md` із SHA-256
  і деталями квантування); C++-порт та guardrails — MIT.

## Точність і перевірка

- Golden `tests/lil_verbalizer_golden.tsv`: **61/61** на v11 FP32 та обох
  INT8-варіантах; **23/23** нових регресійних кейсів; `ctest` **27/27**.
- На 2500 складних кандидатах із `splits/test.jsonl` (до PR #25 HolosTTS-режим
  давав 858/2500 точних збігів із референсом): v11 `verbalize()` — **1463/2500**,
  `verbalize_raw()` — **2069/2500** (FP32); INT8 відрізняється від FP32 лише на
  4/2500 (HolosTTS) і 9/2500 (`--raw`), high-parity — на 3/2500 і 6/2500.
- 50 000-символьний текст обробляється без обрізання.
- Коректного порівняльного бенчмарку швидкості INT8 vs FP32 не проводилось;
  одиничні виміри на CPU без AVX2/VNNI не є репрезентативними.
- CI для `v0.9.3` (`ci.yml`, `portable.yml`, `docker.yml`) — `success`.

## Оновлення

- **Docker**: `morkon06/holostts-core:0.9.3` (multi-arch `linux/amd64` +
  `linux/arm64`) і `latest`. Сервіс `downloader` оновить ваги вербалізатора до
  v11; наявні томи моделей і клонованих голосів сумісні.
- **Портативні збірки**: Linux `tar.gz`, AppImage, Windows `zip` і `setup.exe`,
  `SHA256SUMS` — в Assets цього релізу. Ключі кешу моделей у CI оновлено до `v7`.
- **Сумісність API**: усі наявні REST/OpenAI/WebSocket/MCP-ендпоінти збережено;
  додано CLI-прапорець `--raw` для `holos-cli`.
- **Відкат**: попередній образ `morkon06/holostts-core:0.9.2` і реліз
  [0.9.2](RELEASE-0.9.2.md) лишаються доступними; для відкату ваг можна задати
  `HOLOS_VERBALIZER_DIR` на каталог із FP32-вагами апстріму.
