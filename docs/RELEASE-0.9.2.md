# 🎙 v0.9.2 — контекстний український наголос `lilstressor-uk` INT8

Головна зміна релізу — типовий рушій наголосу замінено на контекстну модель
[`skypro1111/lilstressor-uk`](https://huggingface.co/skypro1111/lilstressor-uk)
(ліцензія **Apache-2.0**), квантовану до INT8 та портовану на нативний C++/ONNX
Runtime. На відміну від старого ланцюжка `stress.trie` + `accentor-lite`, який
ставив наголос по ізольованому слову, модель бачить усе речення й розрізняє
омоніми за контекстом.

## Що нового

- **Контекстний наголос**: `src/core/lilstressor.{h,cpp}` — токенізатор UTF-8,
  FNV-1a хеші слів і 3–5-грам, 8 ONNX-входів, чанкування до 180 слів.
  INT8-ваги **22,42 МБ** (у 3,87 раза менші за FP32 86,71 МБ) з **100% збігом
  рішень із FP32** на `uk-stressbench` dev500.
- **Точність**: на dev500 (500 речень, 1246 цільових слів) повний ланцюжок
  наголосу піднявся з **84,27%** (1050/1246, legacy) до **97,75%** (1218/1246).
  C++-порт збігається з Python ORT **500/500** речень.
- **Пріоритет наголосів**: ручний `+`/U+0301 > `stress_user.txt` >
  `lilstressor-uk` > `stress.trie` + `accentor-lite` (фолбек). Ручний наголос
  і користувацький словник завжди перемагають модель.
- **Інтеграція**: `Phonemizer`, `Pipeline`, `holos-cli` (`info`, `stress`,
  `phonemes`), сервер (`/healthz`, стартовий лог, MCP `info`:
  `"stress": "dictionary-lilstressor"`), `stress-dump`, `download_models.py`
  (`--no-lilstressor`, перевірка SHA-256 INT8-ваг).
- **Відкат**: `HOLOS_STRESS_BACKEND=legacy|off`, явний шлях — `HOLOS_LILSTRESSOR`,
  пропустити завантаження — `scripts/download_models.py --no-lilstressor`.
- **Атрибуція**: похідні INT8-ваги лишаються Apache-2.0
  (`stress/lilstressor-int8/LICENSE-APACHE-2.0.txt`, `NOTICE.md` у репо ваг);
  C++-інтеграція — MIT.

## Зміни в завантажувачах моделей

Усі завантажувачі тепер дотягують `stress/lilstressor-int8/` (4 файли, ~23,5 МБ)
**лише за відсутності** — наявні файли не перезавантажуються:

- `scripts/download_models.py` (Docker, compose);
- `packaging/linux/download-models.sh` (Linux `tar.gz`, AppImage-збірка);
- `packaging/windows/download-models.ps1` (Windows `zip`/`setup.exe`);
- `desktop/tauri/src-tauri/src/models.rs` (десктопний застосунок Tauri).

`packaging/appimage/make-appimage.sh` перевіряє наявність INT8-моделі й додає
її ліцензію та NOTICE у `usr/share/doc/holos-tts/`.

## Тести

- Новий `tests/lilstressor_golden` (`tests/lilstressor_golden.tsv`, 500 рядків):
  паритет C++ ORT із Python ORT та перевірка пріоритету
  `stress_user.txt`/ручного U+0301; пропускається (код 77) без ваг.
- `ctest`: 27/27 зелених як без ваг, так і з INT8-моделлю.
- CI (`ci.yml`, `Cache warm`) для коміту релізу — `success`.

## Оновлення

- **Docker**: `morkon06/holostts-core:0.9.2` (multi-arch `linux/amd64` +
  `linux/arm64`) і `latest`. Сервіс `downloader` сам довантажить ~23,5 МБ
  контекстної моделі; наявні томи моделей і клонованих голосів сумісні.
- **Портативні збірки**: Linux `tar.gz`, AppImage, Windows `zip` і `setup.exe`,
  `SHA256SUMS` — в Assets цього релізу. Завантажувач у комплекті дотягує нові
  файли при першому запуску після оновлення.
- **Сумісність API**: усі наявні REST/OpenAI/WebSocket/MCP-ендпоінти збережено;
  `/healthz` і MCP `info` додатково повідомляють `lilstressor_loaded` і
  `lilstressor`.
- **Відкат**: попередній образ `morkon06/holostts-core:0.9.1` і реліз
  [0.9.1](RELEASE-0.9.1.md) лишаються доступними; у 0.9.2 старий наголос
  повертається через `HOLOS_STRESS_BACKEND=legacy`.
