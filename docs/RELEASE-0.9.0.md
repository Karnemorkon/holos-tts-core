# 🎙 v0.9.0 — `lilnormalizer-uk` за замовчуванням і нова англійська транслітерація

Реліз 0.9.0 змінює типовий нейровербалізатор на `lilnormalizer-uk` v10, виправляє
читання років, відмінків, одиниць і латиниці та додає повноцінний rule-based
fallback для невідомих англійських слів.

> **Оновлення після релізу:** у дзеркалі ваг усі 3 графи замінено на
> INT8-похідні (52,2 → 13,4 МБ, 61/61 golden, 6/4012 = 0,150% розбіжностей
> із FP32). Опційний `verbalizer/lilnormalizer-uk-parity/` (2 FP32 + INT8
> `decoder_step`, 34,9 МБ) зберігає 0/4012 паритет із FP32.
> Див. `docs/BENCHMARKS.md`.

## Новий типовий вербалізатор — `lilnormalizer-uk` v10

Попередній типовий `neural`-вербалізатор Gemma-3-270M int8 замінено на
[`lilnormalizer-uk`](https://huggingface.co/skypro1111/lilnormalizer-uk) v10.
Інференс портовано на C++ і вбудовано в ядро (`src/core/verbalizer_lil.{h,cpp}`).

- **3 FP32 ONNX-графи**: `encoder.onnx`, `spans.onnx`, `decoder_step.onnx`
  (12.7M параметрів, ~50 МБ). C++-порт відтворює Python-референс: char-vocab із
  byte-fallback, CRF Viterbi (BIOES), вікна до 320 code points з overlap 64,
  батчований greedy-decode із KV-кешем.
- **Автовибір**: `make_neural_verbalizer` сам розпізнає `lilnormalizer-uk` за
  `config.json` + трьома ONNX-графами. Legacy Gemma та M2M100 лишаються
  доступними для відкату (`--with-gemma`, `--with-m2m100`).
- **Детерміновані guardrails** поверх моделі:
  - зберігають наголоси `U+0301` та ненумірові слова;
  - захищають латинські слова, e-mail і URL до етапу `TextPrep` (тому
    `Cadillac Coupe` не псується під час вербалізації);
  - prenormalize карток, дат і років (`1948 року` → `тисяча дев'ятсот сорок
    восьмого року`, а не `сорок вісім року`);
  - postfix `одна тисяча` → `тисяча`;
  - порожній/невдалий результат ніколи не замінює оригінал — цифри не губляться.
- **Ресурси**: RSS із типовим вербалізатором ~0.6 ГБ замість ~1.1 ГБ із Gemma;
  cold start вербалізатора ~0.95 с замість ~2.4 с; інференс ~0.1 с на речення
  (CPU, 4 потоки).
- **Моделі й завантаження**: файли `verbalizer/lilnormalizer-uk/{config.json,
  encoder.onnx, spans.onnx, decoder_step.onnx, LICENSE}` додано до
  `Morkon/holos-native-models` (ваги під Apache-2.0, текст ліцензії входить у
  завантаження). Оновлено `scripts/download_models.py`,
  `packaging/linux/download-models.sh`, `packaging/windows/download-models.ps1`
  і завантажувач десктопного застосунку Tauri. Уже наявні моделі не
  перезавантажуються — довантажуються лише відсутні файли (~50 МБ).
- **Типові шляхи оновлено**: Dockerfile, `docker-compose.yml`, Linux/Windows
  лаунчери, AppImage `AppRun`, Tauri sidecar і CI smoke. Лаунчери самі обирають
  `lilnormalizer-uk`, якщо він є, інакше відкочуються на legacy Gemma.
- **Golden-тест**: `tests/lil_verbalizer_golden.tsv` — 61/61.

### Виправлені приклади вербалізації (зокрема звернення #18)

| Вхід | Було (Gemma / rule) | Стало (`lilnormalizer-uk`) |
|---|---|---|
| `1948 року випуску` | `тисяча дев'ятсот сорок вісім року` (називний) | `тисяча дев'ятсот сорок восьмого року випуску` |
| `450 миль` | `450 мільйонів` | `чотириста п'ятдесят миль` |
| `Cadillac Coupe 1948 року` | латиниця псувалася (напр. «касеро дефіс») | `Cadillac Coupe тисяча дев'ятсот сорок восьмого року` (латиниця лишається для `TextPrep`) |
| `5 кг, 25%, 3 години` | — | `п'ять кілограмів, двадцять п'ять відсотків, три години` |

## Нова англійська транслітерація для невідомих слів

Транслітерацію винесено в окремий модуль `src/core/english_translit.{h,cpp}`;
`TextPrep::transliterate_english` делегує в `transliterate_english_text`.

- **Пріоритет словника `get_uk`**: відомі слова беруться з нього. Виправлено явно
  помилкові записи: `this` → `зіс`, `who` → `ху`, `finally` → `файналі`,
  `object` → `об'єкт`; додано `I` → `ай`.
- **Rule-based fallback** для невідомих слів: таблиця винятків (1257 записів,
  включно з контракціями) + загальні орфографічні правила.
- **Контракції**: ASCII-апостроф між літерами обробляється як частина слова
  (`don't`, `it's`, `I'm`, `we're` тощо). Для інших апострофних слів —
  сегментна транслітерація зі збереженням апострофа.
- **Абревіатури**: невідомі all-caps слова до 6 літер спеллюються по літерах;
  відомі абревіатури з `get_uk` зберігають пріоритет.
- **Токени з цифрами не змінюються**: `3D`, `4G`, `COVID-19`, `Windows 10`
  лишаються як є.
- **Розділювачі в чисто латинських токенах**: дефіси, слеші, `+`, `#`
  розбиваються на сегменти (`state-of-the-art` → `стейт-ов-зе-арт`,
  `e-mail` → `е-мейл`, `REST/JSON` → `рест/джей сан`); пунктуація й кирилиця
  зберігаються.
- **Приклади**:
  - `Cadillac Coupe` → `каділак купе`
  - `I don't think so.` → `ай донт сінк соу.`
  - `Finally, this works!` → `файналі, зіс воркс!`
  - `Who is there?` → `ху із зер?`
  - `4G and COVID-19` → `4G енд COVID-19`
- **Тести**: регресійні перевірки в `tests/test_text_prep.cpp` (61/61);
  C++-реалізація звірена з Python-прототипом на 2121 вході без розбіжностей.

## CI та інфраструктура

- Додано workflow `Cache warm` для прогріву release-кешів на `main` (vcpkg,
  моделі, ONNX Runtime), щоб теги збиралися швидше й стабільніше.
- Оновлено ключі кешів моделей (`holos-models-v4-bundle-*` для portable,
  `holos-models-v5-cc0-17` для Docker arm64 smoke) — кеш містить новий
  `lilnormalizer-uk`.
- Docker/portable CI smoke перевіряють роботу з `lilnormalizer-uk`.

## Перевірка

- `test_text_prep`: **61/61** (text-prep golden, транслітерація, ручні наголоси).
- `test_verbalizer_lil` / `lil_verbalizer_golden.tsv`: **61/61**.
- Інші проєктні ctest-тести проходять (єдина відома помилка — сторонній тест
  Drogon `CookieSameSite` без `server.crt`).
- CI PR #22 і #23 — усі обов'язкові перевірки зелені.
- Production перевірено: `/healthz` OK, `/api/verbalize` і `/api/synthesize`
  з українським текстом, роками, одиницями та англійськими словами.

## Оновлення

- **Docker**: `morkon06/holostts-core:0.9.0` (multi-arch `linux/amd64` +
  `linux/arm64`) або `latest`. Наявні томи моделей сумісні: downloader
  довантажить лише нові файли `verbalizer/lilnormalizer-uk/` (~50 МБ).
- **Портативні збірки**: Linux `tar.gz`, AppImage, Windows `zip` і `setup.exe`,
  `SHA256SUMS` — у розділі Assets цього релізу. Десктопні застосунки при
  першому запуску довантажують новий вербалізатор автоматично.
- **Відкат на legacy Gemma**: довантажте її
  (`python3 scripts/download_models.py --with-gemma` або відповідний пункт у
  скриптах) і задайте
  `HOLOS_VERBALIZER_DIR=/app/models/verbalizer/gemma-int8` (у Docker) або
  відповідний шлях у лаунчері. Якщо каталог `lilnormalizer-uk` відсутній,
  сервер автоматично переходить у `rule`-режим.
