# 🛠 v0.8.12 — виправлено UI десктопного застосунку (Tauri)

## Виправлено регресію v0.8.11 у десктопних збірках

У v0.8.11 у десктопному застосунку (Linux AppImage і Windows setup.exe) UI не
запускався: список голосів був порожній, вкладки «Діалог» і «Наголоси» не
перемикалися. У браузері (Docker, Linux tar.gz, Windows zip) усе працювало.

**Причина.** Tauri 2 до виконання скриптів сторінки визначає `window.isTauri`
як non-configurable властивість. Доданий у v0.8.11 у вбудований UI-скрипт
`const isTauri = ...` отримував
`SyntaxError: Identifier 'isTauri' has already been declared`, тому весь
скрипт не виконувався.

**Виправлення.** Хелпер перейменовано з `isTauri` на `inTauri`; логіка
збереження WAV не змінювалася. Додано регресійний тест
`tests/ui_script_tauri_check.js`, який компілює inline-скрипт із
`server/src/main.cpp` у Node VM із non-configurable `isTauri`,
`__TAURI_INTERNALS__` і `__TAURI__`, та відповідний крок у CI.

**Перевірка.**

- jsdom-відтворення: v0.8.11 із `window.isTauri` → `SyntaxError`, 0 голосів,
  вкладки не перемикаються; після фіксу голоси завантажуються, вкладки
  перемикаються, помилок немає (і в Tauri-режимі, і у звичайному браузері).
- `node tests/ui_script_tauri_check.js` — успішно.
- CI: `build` (ctest) і `tauri cargo check` — успішно.

## Що залишилося з v0.8.11

- Виправлення періодичних клацань у стрімінгу (єдиний фіксований gain на
  потік, fade-in/fade-out по 5 мс на межах фонемних частин).
- Вибір місця збереження WAV у браузері й Tauri та кнопка «Показати в папці».

## Оновлення

- **Docker**: `morkon06/holostts-core:0.8.12` (multi-arch amd64/arm64) або
  `latest`; моделі й каталог голосів сумісні з 0.8.11.
- **Портативні збірки** (Linux tar.gz, AppImage, Windows zip/setup) — у
  розділі Assets цього релізу.
- Користувачам десктопних збірок v0.8.11 (AppImage, setup.exe) варто
  оновитися до v0.8.12.
