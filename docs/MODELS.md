# Моделі

Ваги — у публічному HF-репозиторії
**[Morkon/holos-native-models](https://huggingface.co/Morkon/holos-native-models)**,
каталог голосів — в окремому датасеті
**[Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0)**
(токен не потрібен). Повний репозиторій ваг ~1.8 ГБ, типовий набір — ~0.7 ГБ;
fp32/legacy/CT2-бекапи вантажаться лише за потреби.

| Компонент | Шлях у репо | Застосунок |
|---|---|---|
| Багатоетапний бандл holos-onnx int8 (дефолт) | `holos-onnx-int8/` | генерація аудіо (encoder/prosody/decoder + streaming) |
| Каталог голосів (17 CC0) | датасет `holos-voices-uk-cc0/onnx/voices.npz` | пресети голосів |
| TTS ONNX int8 + vocab (legacy) | `tts/` | генерація аудіо одним графом; `voices.json` генерується з датасету |
| Voice encoder ONNX int8 (80 МБ) | `tts/voice_encoder.onnx` | клонування голосу (24 кГц → 256-dim) |
| Neural verbalizer `lilnormalizer-uk` v11 (дефолт, ~14,1 МБ) | `verbalizer/lilnormalizer-uk/` | цифри→слова/дати/роки (3 INT8 ONNX-графи, KV-cache, guardrails) |
| Neural verbalizer `lilnormalizer-uk` v11 parity (~35,1 МБ, опційно) | `verbalizer/lilnormalizer-uk-parity/` | 2 FP32 + INT8 `decoder_step`, 3/2500 (0,12%) розбіжностей із FP32 у HolosTTS-режимі (`--with-lilnormalizer-parity`) |
| Neural verbalizer Gemma-3-270M int8 (legacy) | `verbalizer/gemma-int8/` | відкат, `--with-gemma` |
| Neural verbalizer M2M100 int8 (legacy) | `verbalizer/onnx-int8/` | відкат, `--with-m2m100` |
| Neural verbalizer CT2 int8 (legacy) | `verbalizer/ct2-int8/` | той самий, CTranslate2 |
| Контекстний наголос `lilstressor-uk` INT8 (дефолт, 22,42 МБ) | `stress/lilstressor-int8/` | наголос омонімів/OOV за контекстом речення |
| Accentor (ONNX, single-file) | `accentor/` | нейро-фолбек наголосу (legacy) |
| Stress trie | `stress/stress.trie` | словниковий наголос / фолбек |

```bash
pip install huggingface_hub
python3 scripts/download_models.py --out models --format bundle   # дефолт у compose
python3 scripts/download_models.py --out models --format legacy  # старий однографовий
# high-parity вербалізатор (+20,9 МБ): --with-lilnormalizer-parity
# legacy Gemma (+226 МБ, для відкату): --with-gemma
# legacy M2M100 (+~0.7 ГБ, для відкату): --with-m2m100
# без контекстної моделі наголосу (економія 22,42 МБ): --no-lilstressor
# примусово перезавантажити: --force
# перевірити SHA256SUMS, INT8-SHA всіх графів і voices.npz/voices.json: --verify-only
# вимкнути перевірку (не рекомендується): --no-verify
```

Портативні завантажувачі (`packaging/linux/download-models.sh`,
`packaging/windows/download-models.ps1`, `desktop/tauri/src-tauri/src/models.rs`)
тягнуть ті самі INT8-ваги й ліцензії з `NOTICE.md`; перші два завжди
перевіряють INT8 SHA-256 із `config.json` і підтримують опційний parity-варіант
(`HOLOS_WITH_LILNORMALIZER_PARITY=1` / `-WithLilnormalizerParity`).

## Каталог голосів

Вбудований каталог — **17 CC0-голосів** з описовими українськими назвами.
Джерело істини — runtime-підкаталоги датасету
[Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0):

| Runtime | Файл | Формат |
|---|---|---|
| `onnx/` | `voices.npz` | 17 × 256 `float32`, ключі `names` + `values` |
| `onnx-int8/` | `voices.npz` | те саме |
| `mlx/` | `voices.npz` | те саме |
| `litert/` | `voices.bin` | сирі `float32` підряд, 17 × 256 |
| `litert/` | `holos_litert.json` | оновлений `voices.names` |

> **Увага:** файли в **корені** датасету (`voices.npz`, `voices.bin`,
> `voices.json`, `voices.pt`, `names.json`) — це застарілий 29-голосовий набір.
> Не використовуйте їх; завантажувач бере лише runtime-підкаталоги.

`voices.npz` містить рівно два масиви: `names.npy` (`<U…`) і `values.npy`
(`<f4`, shape `(17, 256)`); жодних `cv_uk_*` у рантаймі немає. Повний список і
міграція зі старого каталогу — [MIGRATION.md](MIGRATION.md).

`scripts/download_models.py` оновлює каталог голосів **завжди** (файл ~21 КБ),
навіть якщо решта моделей уже наявна, і переписує рядок `voices.npz` у
`holos-onnx/SHA256SUMS`. Desktop-застосунок (Tauri) робить те саме під час
запуску; офлайн він працює з локальною копією. Перевизначити джерело можна
через `--voices-url` або `HOLOS_VOICES_URL`.

## Формати моделей

`HOLOS_MODEL_FORMAT` (або `SynthesizerMode` у C++) вибирає рушій:

| Значення | Поведінка |
|---|---|
| `auto` (дефолт) | бандл, якщо в `HOLOS_ONNX` є `holos_onnx.json` (format_version 2); інакше legacy-граф |
| `bundle` | тільки багатоетапний бандл; помилка, якщо маніфесту немає |
| `legacy` | тільки старий однографовий `holos_cpu_int8.onnx` |

Бандл — це каталог `models/holos-onnx/` (задається `HOLOS_ONNX`):

```
holos-onnx/
  holos_onnx.json     # маніфест v2: етапи, sample_rate, samples_per_frame,
                      # max_frames, vocab, streaming{chunk,context,window_frames}
  encoder.onnx        # токени+голос+темп -> acoustic/prosodic/durations
  prosody.onnx        # -> f0, energy (2 значення на кадр)
  decoder.onnx        # exact-режим: повний кадровий ряд -> аудіо
  decoder_window.onnx # streaming: вікно кадрів (+ source) -> аудіо-чанк
  source.onnx         # f0 -> збудження для window-декодера
  voices.npz          # 17 CC0-голосів (names.npy + values.npy, 256-dim)
```

`voices.npz` читається нативно (ZIP64 + DEFLATE через zlib, `.npy`-парсер), без
конвертації у JSON. Для бандла голоси й фонемний словник беруться **з самого
бандла**, а не з `voices.json`/`vocab.json`: ембеддінги іншого voice-енкодера
дають іншу вимову й темп. `HOLOS_VOICES` впливає лише на legacy-режим; bundle
ігнорує цю змінну й читає `$HOLOS_ONNX/voices.npz`.

### Сумісність клонованих голосів

Клонований голос — це 256-dim ембеддінг від `voice_encoder.onnx`. Якщо енкодер
оновлювався (файл у `tts/voice_encoder.onnx`), старі `speakers/*.npy` стають
несумісними: голос звучатиме чужорідно. Такі голоси треба завантажити заново
через UI/`POST /api/voices`; пресети з бандла (`/api/voices`) завжди актуальні.

У Docker моделі лежать у volume `holos_core_models` (`/app/models`, read-only для
сервера); downloader у `docker-compose.yml` викликає той самий скрипт. Клоновані
голоси зберігаються окремо — у `HOLOS_SPEAKERS_DIR` (volume `holos_core_speakers`).

Шляхи всередині каталогу моделей можна перевизначити змінними `HOLOS_TRIE`,
`HOLOS_VOCAB`, `HOLOS_VOICES`, `HOLOS_ONNX`, `HOLOS_ACCENTOR`,
`HOLOS_VOICE_ENCODER`, `HOLOS_MODEL_FORMAT`, `HOLOS_LILSTRESSOR`,
`HOLOS_STRESS_BACKEND` — див. [CONFIGURATION.md](CONFIGURATION.md).

## Ліцензії

Ваги HolosTTS належать [patriotyk](https://github.com/patriotyk) і розповсюджуються за
MIT. Вбудовані голоси — **CC0-1.0**, датасет
[Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0).
Вербалізатор `lilnormalizer-uk` v11 — [skypro1111/lilnormalizer-uk](https://huggingface.co/skypro1111/lilnormalizer-uk),
ваги під Apache-2.0 (текст ліцензії — `verbalizer/lilnormalizer-uk/LICENSE`);
усі 3 ONNX-графи в дзеркалі — INT8-похідні з тією ж ліцензією
(`verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt`, `NOTICE.md`),
61/61 golden та 4/2500 (0,16%) розбіжностей із FP32 у HolosTTS-режимі
(9/2500 у `--raw`); C++-інтеграція та guardrails у holos-tts-core — MIT.
Опційний `lilnormalizer-uk-parity/` (2 FP32 + INT8 `decoder_step`) має
3/2500 (0,12%) та 6/2500 (0,24%) розбіжностей відповідно.
Коректного порівняльного бенчмарку швидкості INT8 vs FP32 не проводилось.
Відтворити квантування можна через `scripts/quantize_lilnormalizer.py`
(`--parity` для high-parity варіанта); для відкату на повний FP32 задайте
`HOLOS_VERBALIZER_DIR` на каталог із FP32-вагами апстріму. Legacy Gemma 3 270M — © Google,
[Gemma Terms of Use](https://ai.google.dev/gemma/terms); похідна —
[skypro1111/gemma-3-270m-uk-verbalizer](https://huggingface.co/skypro1111/gemma-3-270m-uk-verbalizer).
Legacy M2M100 — [Helsinki-NLP](https://huggingface.co/Helsinki-NLP) / [skypro1111](https://huggingface.co/skypro1111).
Контекстний наголос `lilstressor-uk` — [skypro1111/lilstressor-uk](https://huggingface.co/skypro1111/lilstressor-uk),
похідні INT8-ваги в `Morkon/holos-native-models` під **Apache-2.0**
(`stress/lilstressor-int8/LICENSE-APACHE-2.0.txt`, `NOTICE.md`); C++-порт у
holos-tts-core — MIT.
