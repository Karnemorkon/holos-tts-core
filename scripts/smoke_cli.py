#!/usr/bin/env python3
"""Smoke test for holos-cli against a bundle with downloaded models.

Usage: python3 scripts/smoke_cli.py <holos-cli> <models-dir>

Перевіряє info/voices/phonemes/stress/verbalize, синтез WAV/PCM, --stream
(stdout PCM, WAV-файл із патчем розмірів, WAV у stdout), --chunk-frames,
--metrics, клонування голосу та delete-voice. Потребує лише stdlib.
"""
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

if len(sys.argv) < 3:
    sys.stderr.write("usage: smoke_cli.py <holos-cli> <models-dir>\n")
    sys.exit(2)

CLI = os.path.abspath(sys.argv[1])
MODELS = os.path.abspath(sys.argv[2])
TEXT = "Привіт, це тест синтезу."
EXPECT_ERRORS = []
# На Windows GitHub runners інколи падає свіжий процес під час завантаження
# моделей (0xC0000005/0xC0000409/bad allocation) — це флейк середовища, не
# відповідь CLI. У CI задаємо кількість повторів; на інших ОС не повторюємо.
SMOKE_RETRIES = int(os.environ.get("HOLOS_SMOKE_RETRIES", "0") or "0")

if not os.path.isfile(CLI):
    sys.stderr.write(f"holos-cli not found: {CLI}\n")
    sys.exit(2)
if not os.path.isdir(MODELS):
    sys.stderr.write(f"models dir not found: {MODELS}\n")
    sys.exit(2)

BASE_ENV = dict(os.environ)
# Чисте середовище: покладаємось на автопошук/явні аргументи, а не на
# змінні, успадковані від CI-кроку. HOLOS_ACCENTOR/HOLOS_VOICE_ENCODER
# лишаємо, якщо задані явно (для нестандартного розкладу models/).
for key in (
    "HOLOS_MODELS_DIR", "HOLOS_MODEL_FORMAT", "HOLOS_ONNX", "HOLOS_TRIE",
    "HOLOS_VOCAB", "HOLOS_VOICES", "HOLOS_VERBALIZER_DIR", "HOLOS_SPEAKERS_DIR",
    "HOLOS_THREADS", "HOLOS_STRESS_USER", "HOLOS_MAX_TEXT_CHARS",
    "HOLOS_MAX_NONSTREAM_CHARS",
):
    BASE_ENV.pop(key, None)
for key in ("HOLOS_ACCENTOR", "HOLOS_VOICE_ENCODER"):
    if key in BASE_ENV and not BASE_ENV[key]:
        BASE_ENV.pop(key, None)


def fail(msg, extra=""):
    print(f"FAIL: {msg} {extra}", flush=True)
    EXPECT_ERRORS.append(msg)


def check(ok, what, extra=""):
    if ok:
        print(f"ok: {what}", flush=True)
    else:
        fail(what, extra)


def is_transient_windows_failure(r):
    if r.returncode not in (0, 1, 2):
        return True
    err = (r.stderr or b"").lower()
    return r.returncode != 0 and (b"bad allocation" in err or b"out of memory" in err)


def run(args, env_extra=None, stdin=None, timeout=120):
    env = dict(BASE_ENV)
    if env_extra:
        env.update(env_extra)
    attempts = SMOKE_RETRIES + 1 if os.name == "nt" else 1
    for attempt in range(1, attempts + 1):
        try:
            r = subprocess.run([CLI] + args, input=stdin, capture_output=True,
                               env=env, timeout=timeout)
        except subprocess.TimeoutExpired:
            if attempt == attempts:
                raise
            print(f"retry {attempt}/{SMOKE_RETRIES} after {timeout}s timeout: "
                  f"{' '.join(args[:3])}", flush=True)
            continue
        if attempt == attempts or not is_transient_windows_failure(r):
            return r
        print(f"retry {attempt}/{SMOKE_RETRIES} after transient exit "
              f"{r.returncode}: {' '.join(args[:3])}", flush=True)
    return r


def dec(b):
    return b.decode("utf-8", "replace")


def wav_info(path):
    with wave.open(path, "rb") as w:
        return w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()


def make_wav(path, rate=16000, sec=5, freq=220):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        frames = bytearray()
        for i in range(rate * sec):
            frames += struct.pack("<h", int(12000 * math.sin(2 * math.pi * freq * i / rate)))
        w.writeframes(bytes(frames))


def main():
    work = tempfile.mkdtemp(prefix="holos-cli-smoke-")
    try:
        # --- version / help / usage errors ---
        r = run(["version"])
        check(r.returncode == 0 and dec(r.stdout).strip(), "version exit 0", dec(r.stderr))
        cli_version = dec(r.stdout).strip()

        for args, what in (
            (["--help"], "--help"),
            (["-h"], "-h"),
            (["help", "synth"], "help synth"),
            (["help"], "help"),
        ):
            r = run(args)
            check(r.returncode == 0 and dec(r.stdout).strip(), f"{what} exit 0")

        r = run(["synth", "--bogus"])
        check(r.returncode == 2 and "Невідомий параметр" in dec(r.stderr),
              "unknown option -> exit 2", dec(r.stderr))
        r = run(["synth", "--speed", "9", "Привіт"])
        check(r.returncode == 2 and "0.25-4.0" in dec(r.stderr),
              "bad --speed -> exit 2", dec(r.stderr))
        r = run(["synth", "--format", "ogg", "Привіт"])
        check(r.returncode == 2, "bad --format -> exit 2")
        r = run(["synth", "--chunk-frames", "10", "Привіт"])
        check(r.returncode == 2 and "--stream" in dec(r.stderr),
              "--chunk-frames без --stream -> exit 2")
        r = run(["nope"])
        check(r.returncode == 2 and "Невідома команда" in dec(r.stderr),
              "unknown command -> exit 2")
        r = run([])
        check(r.returncode == 2, "no args -> exit 2")

        # --- info / voices ---
        r = run(["info", "--json", "--models-dir", MODELS])
        check(r.returncode == 0, "info --json exit 0", dec(r.stderr))
        info = {}
        try:
            info = json.loads(dec(r.stdout))
        except Exception as e:
            fail("info --json parse", e)
        check(info.get("version") == cli_version, "info version matches `version`")
        check(info.get("model_format") == "bundle", "info model_format=bundle",
              info.get("model_format"))
        check(info.get("streaming") is True, "info streaming=true")
        check(str(info.get("provider", "")).startswith("CPU"), "info CPU provider",
              info.get("provider"))
        presets_count = int(info.get("voices", 0))
        check(presets_count > 0, "info voices > 0", presets_count)
        max_cf = int(info.get("chunk_frames_max", 0) or 0)
        check(max_cf > 0, "info chunk_frames_max > 0", max_cf)
        check(info.get("cloning") is True, "info cloning=true")

        r = run(["voices", "--json", "--models-dir", MODELS])
        check(r.returncode == 0, "voices --json exit 0", dec(r.stderr))
        vj = json.loads(dec(r.stdout))
        presets = vj.get("presets", [])
        check(len(presets) == presets_count and len(presets) > 0, "voices presets count",
              f"{len(presets)} vs {presets_count}")
        check(vj.get("default") == presets[0], "voices default == first preset")
        r = run(["voices", "--models-dir", MODELS])
        check(r.returncode == 0 and "presets (" in dec(r.stdout), "voices human output")
        first_voice = presets[0] if presets else ""

        # --- phonemes / stress / verbalize ---
        r = run(["phonemes", "--models-dir", MODELS, "Привіт, світ!"])
        check(r.returncode == 0 and dec(r.stdout).strip(), "phonemes", dec(r.stderr))
        check(not dec(r.stdout).startswith("Помилка"), "phonemes is not an error")
        r = run(["phonemes", "--raw-stress", "--models-dir", MODELS, "Привіт, світ!"])
        check(r.returncode == 0 and dec(r.stdout).strip(), "phonemes --raw-stress")
        r = run(["stress", "--models-dir", MODELS, "Привіт, світ!"])
        check(r.returncode == 0 and "\u0301" in dec(r.stdout), "stress has U+0301",
              dec(r.stdout))
        r = run(["verbalize", "--mode", "rule", "У 2024 році 5%"])
        check(r.returncode == 0 and "дві тисячі" in dec(r.stdout), "verbalize rule",
              dec(r.stdout))
        r = run(["verbalize", "--mode", "off", "123"])
        check(r.returncode == 0 and dec(r.stdout).strip() == "123", "verbalize off")
        r = run(["verbalize", "--mode", "bogus", "123"])
        check(r.returncode == 2, "verbalize bad mode -> exit 2")

        # --- synth: WAV ---
        a_wav = os.path.join(work, "a.wav")
        r = run(["synth", "--models-dir", MODELS, "--out", a_wav, TEXT])
        check(r.returncode == 0 and os.path.exists(a_wav), "synth wav", dec(r.stderr))
        ch, sw, fr, nf = wav_info(a_wav)
        check(ch == 1 and sw == 2 and fr == 24000 and nf > 1000,
              "synth wav params (24k mono PCM16)", f"{ch},{sw},{fr},{nf}")
        raw = open(a_wav, "rb").read()
        check(raw[:4] == b"RIFF" and raw[8:12] == b"WAVE", "synth wav RIFF/WAVE")
        check(struct.unpack("<I", raw[4:8])[0] == len(raw) - 8, "synth wav RIFF size exact")
        check(struct.unpack("<I", raw[40:44])[0] == len(raw) - 44, "synth wav data size exact")
        nonstream_frames = nf

        # --- synth: stdout / text-file / errors ---
        r = run(["synth", "--models-dir", MODELS, "--out", "-", TEXT])
        check(r.returncode == 0 and r.stdout[:4] == b"RIFF", "synth --out - (wav)")
        r = run(["synth", "--models-dir", MODELS, "--format", "pcm", "--out", "-", TEXT])
        check(r.returncode == 0 and len(r.stdout) > 1000 and len(r.stdout) % 2 == 0 and
              r.stdout[:4] != b"RIFF", "synth --format pcm --out - (raw PCM)")

        tf = os.path.join(work, "text.txt")
        with open(tf, "w", encoding="utf-8") as f:
            f.write(TEXT)
        r = run(["synth", "--models-dir", MODELS, "--text-file", tf, "--out", a_wav])
        check(r.returncode == 0, "synth --text-file", dec(r.stderr))
        r = run(["synth", "--models-dir", MODELS, "--text-file", tf, "--text", TEXT,
                 "--out", a_wav])
        check(r.returncode == 2, "synth --text + --text-file -> exit 2")
        r = run(["synth", "--models-dir", MODELS, "--voice", "Немає такого голосу", TEXT])
        check(r.returncode == 1 and "Невідомий голос" in dec(r.stderr),
              "synth unknown voice -> exit 1", dec(r.stderr))

        # --- --stream: stdout raw PCM ---
        r = run(["synth", "--models-dir", MODELS, "--stream", "--metrics", TEXT])
        check(r.returncode == 0, "stream pcm stdout exit 0", dec(r.stderr))
        pcm = r.stdout
        err = dec(r.stderr)
        check(len(pcm) > 1000 and len(pcm) % 2 == 0 and pcm[:4] != b"RIFF",
              "stream stdout is raw PCM16", f"len={len(pcm)}")
        check("stream:" in err and "stdout" in err, "stream summary goes to stderr")
        check("[metrics]" in err and "ttfb_ms=" in err and "rtf=" in err,
              "stream --metrics in stderr")
        stream_stdout_len = len(pcm)

        # --- --stream: WAV file (sizes patched at the end) ---
        c_wav = os.path.join(work, "c.wav")
        r = run(["synth", "--models-dir", MODELS, "--stream", "--out", c_wav, TEXT])
        check(r.returncode == 0 and os.path.exists(c_wav), "stream wav file", dec(r.stderr))
        ch, sw, fr, nf = wav_info(c_wav)
        check(ch == 1 and sw == 2 and fr == 24000 and nf > 1000,
              "stream wav params", f"{ch},{sw},{fr},{nf}")
        raw = open(c_wav, "rb").read()
        check(struct.unpack("<I", raw[4:8])[0] == len(raw) - 8,
              "stream wav RIFF size patched")
        check(struct.unpack("<I", raw[40:44])[0] == len(raw) - 44,
              "stream wav data size patched")
        check(abs(nf - nonstream_frames) < 24000 * 0.25,
              "stream wav duration close to non-stream", f"{nf} vs {nonstream_frames}")

        # --- --stream: WAV to stdout (unknown sizes) ---
        r = run(["synth", "--models-dir", MODELS, "--stream", "--format", "wav", TEXT])
        check(r.returncode == 0 and len(r.stdout) > 1000, "stream wav stdout",
              dec(r.stderr))
        out = r.stdout
        check(out[:4] == b"RIFF" and out[8:12] == b"WAVE", "stream wav stdout header")
        check(struct.unpack("<I", out[4:8])[0] == 0xFFFFFFFF,
              "stream wav stdout RIFF size 0xFFFFFFFF")
        check(struct.unpack("<I", out[40:44])[0] == 0xFFFFFFFF,
              "stream wav stdout data size 0xFFFFFFFF")
        check((len(out) - 44) % 2 == 0, "stream wav stdout payload aligned")

        # --- --stream: PCM to file (by --out *.pcm and by --format pcm) ---
        x_pcm = os.path.join(work, "x.pcm")
        r = run(["synth", "--models-dir", MODELS, "--stream", "--out", x_pcm, TEXT])
        check(r.returncode == 0 and os.path.getsize(x_pcm) > 1000 and
              open(x_pcm, "rb").read(4) != b"RIFF", "stream pcm file (.pcm)")
        y_pcm = os.path.join(work, "y.bin")
        r = run(["synth", "--models-dir", MODELS, "--stream", "--format", "pcm",
                 "--out", y_pcm, TEXT])
        check(r.returncode == 0 and os.path.getsize(y_pcm) > 1000 and
              open(y_pcm, "rb").read(4) != b"RIFF", "stream pcm file (--format pcm)")

        # --- --chunk-frames validation against manifest ---
        if max_cf > 0:
            r = run(["synth", "--models-dir", MODELS, "--stream", "--chunk-frames",
                     str(max_cf + 1), TEXT])
            check(r.returncode == 2 and str(max_cf) in dec(r.stderr),
                  "--chunk-frames > manifest max -> exit 2", dec(r.stderr))
            r = run(["synth", "--models-dir", MODELS, "--stream", "--chunk-frames", "0", TEXT])
            check(r.returncode == 2, "--chunk-frames 0 -> exit 2")
            r = run(["synth", "--models-dir", MODELS, "--stream", "--chunk-frames", "abc", TEXT])
            check(r.returncode == 2, "--chunk-frames abc -> exit 2")
            r_max = run(["synth", "--models-dir", MODELS, "--stream", "--chunk-frames",
                         str(max_cf), TEXT])
            small = max(1, max_cf // 2)
            r_small = run(["synth", "--models-dir", MODELS, "--stream", "--chunk-frames",
                           str(small), TEXT])
            check(r_max.returncode == 0 and r_small.returncode == 0,
                  "--chunk-frames valid values exit 0", dec(r_max.stderr) + dec(r_small.stderr))
            check(len(r_max.stdout) == len(r_small.stdout) and len(r_max.stdout) > 1000,
                  "--chunk-frames deterministic length",
                  f"{len(r_max.stdout)} vs {len(r_small.stdout)}")
            check(len(r_max.stdout) == stream_stdout_len,
                  "--chunk-frames max matches default stream",
                  f"{len(r_max.stdout)} vs {stream_stdout_len}")

        # --- clone / delete-voice ---
        speaker_dir = os.path.join(work, "speakers")
        os.makedirs(speaker_dir, exist_ok=True)
        sample = os.path.join(work, "sample.wav")
        make_wav(sample)
        name = "Smoke Voice"
        npy = os.path.join(speaker_dir, name + ".npy")
        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", name, sample])
        check(r.returncode == 0 and os.path.exists(npy), "clone wav", dec(r.stderr))
        if os.path.exists(npy):
            check(os.path.getsize(npy) == 128 + 256 * 4, "clone npy size (float32[256])",
                  os.path.getsize(npy))
            check(open(npy, "rb").read(6) == b"\x93NUMPY", "clone npy magic")

        r = run(["voices", "--json", "--models-dir", MODELS],
                env_extra={"HOLOS_SPEAKERS_DIR": speaker_dir})
        vj2 = json.loads(dec(r.stdout))
        check(name in vj2.get("custom", []) and name in vj2.get("voices", []),
              "voices lists cloned voice", vj2.get("custom"))

        cloned_wav = os.path.join(work, "cloned.wav")
        r = run(["synth", "--models-dir", MODELS, "--voice", name, "--out", cloned_wav,
                 "Клонований голос працює."],
                env_extra={"HOLOS_SPEAKERS_DIR": speaker_dir})
        check(r.returncode == 0 and wav_info(cloned_wav)[3] > 100, "synth cloned voice",
              dec(r.stderr))

        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", name, sample])
        check(r.returncode == 1 and "уже існує" in dec(r.stderr),
              "clone duplicate -> exit 1", dec(r.stderr))
        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", name, "--force", sample])
        check(r.returncode == 0 and "перезаписано" in dec(r.stderr), "clone --force",
              dec(r.stderr))
        if first_voice:
            r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                     "--name", first_voice, "--force", sample])
            if re.fullmatch(r"[\w \-]{1,40}", first_voice):
                check(r.returncode != 0 and "пресет" in dec(r.stderr),
                      "clone preset conflict rejected", dec(r.stderr))
            else:
                # Офіційні назви пресетів містять «·», тож не проходять валідацію
                # імені клонованого голосу ще до перевірки конфлікту з пресетом.
                check(r.returncode == 2 and "Некоректна назва" in dec(r.stderr),
                      "clone preset name rejected", dec(r.stderr))

        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", "Stdin Voice", "-"], stdin=open(sample, "rb").read())
        check(r.returncode == 0 and os.path.exists(
            os.path.join(speaker_dir, "Stdin Voice.npy")), "clone from stdin (-)",
            dec(r.stderr))
        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", "../evil", sample])
        check(r.returncode == 2, "clone invalid name -> exit 2")
        bad = os.path.join(work, "bad.wav")
        with open(bad, "wb") as f:
            f.write(b"not a wav")
        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", "Bad Voice", bad])
        check(r.returncode == 1 and "WAV" in dec(r.stderr), "clone bad WAV -> exit 1",
              dec(r.stderr))
        r = run(["clone", "--models-dir", MODELS, "--speakers-dir", speaker_dir, sample])
        check(r.returncode == 2, "clone missing --name -> exit 2")

        r = run(["delete-voice", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", name])
        check(r.returncode == 0 and not os.path.exists(npy), "delete-voice", dec(r.stderr))
        r = run(["delete-voice", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                 "--name", name])
        check(r.returncode == 1 and "невідомий" in dec(r.stderr),
              "delete-voice missing -> exit 1", dec(r.stderr))
        if first_voice:
            r = run(["delete-voice", "--models-dir", MODELS, "--speakers-dir", speaker_dir,
                     "--name", first_voice])
            check(r.returncode == 1 and "пресет" in dec(r.stderr),
                  "delete-voice preset rejected", dec(r.stderr))
        r = run(["delete-voice", "--models-dir", MODELS, "--speakers-dir", speaker_dir])
        check(r.returncode == 2, "delete-voice missing --name -> exit 2")
    finally:
        shutil.rmtree(work, ignore_errors=True)


main()

if EXPECT_ERRORS:
    print(f"\n{len(EXPECT_ERRORS)} FAILURE(S):", flush=True)
    for e in EXPECT_ERRORS:
        print("  -", e, flush=True)
    sys.exit(1)
print("CLI SMOKE PASSED", flush=True)
