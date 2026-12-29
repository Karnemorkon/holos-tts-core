# HolosTTS Core

[![CI](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/ci.yml/badge.svg)](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/ci.yml)
[![Docker](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/docker.yml/badge.svg)](https://github.com/Karnemorkon/holos-tts-core/actions/workflows/docker.yml)
[![GitHub](https://img.shields.io/badge/source-GitHub-black)](https://github.com/Karnemorkon/holos-tts-core)
[![Release](https://img.shields.io/github/v/release/Karnemorkon/holos-tts-core)](https://github.com/Karnemorkon/holos-tts-core/releases/latest)

Production-ready **Ukrainian text-to-speech** service in a single container:
**C++20 + ONNX Runtime**, no Python and no PyTorch at runtime. REST API,
OpenAI-compatible endpoint, WebSocket streaming and a built-in Web UI with **voice cloning**,
**multi-speaker dialogue**, **contextual Ukrainian stress** (`lilstressor-uk` INT8)
and **English transliteration**. Current release: **0.9.3**.

> **Disclaimer:** independent community project, not an official product of the original
> neural network author ([patriotyk](https://github.com/patriotyk)). Model weights are
> MIT-licensed by the author. Provided as is, without warranty.

## Features

- Ukrainian speech synthesis, 24 kHz, **17 CC0 preset voices** with descriptive names
  (see [Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0))
- **Voice cloning** from a WAV sample (ONNX voice encoder)
- **INT8 ONNX generator** on CPU — no GPU required, x86-64 and ARM64
- **Automatic verbalization**: `lilnormalizer-uk` v11 (3 INT8 ONNX graphs, 14.1 MB, default; optional high-parity 2 FP32 + INT8 variant, 35.1 MB), legacy Gemma-3-270M int8, C++ rules (`rule`), or `off`
- **Stress accentuation**: contextual `lilstressor-uk` INT8 ONNX (22.4 MB, Apache-2.0) for
  homonyms/OOV with `stress.trie` + `accentor-lite` fallback — **97.75% accuracy** on
  `uk-stressbench` dev500 (vs 84.27% for the legacy chain); manual `+`/U+0301 and
  `stress_user.txt` always take priority
- **Streaming**: OpenAI-style chunked response and WebSocket (`/api/ws/synthesize`)
- **Multi-speaker dialogue**: `POST /api/synthesize_dialogue` — per-segment voices, speed and
  optional overlap offsets (polyphony); dialog editor in the Web UI
- **English transliteration**: dictionary + rule-based fallback for unknown words and
  contractions; English words and acronyms are pronounced in Ukrainian
- **API parity** with [HolosTTS-hybrid](https://github.com/Karnemorkon/HolosTTS-hybrid)
- **Native CLI** `holos-cli` (WAV/PCM synthesis, `--stream`, clone/delete voice, voices,
  verbalize, phonemes, stress, info) — no server or Python required
- **MCP server** `POST /mcp` (Streamable HTTP, JSON-RPC 2.0; 7 tools) and `holos-mcp`
  stdio proxy for MCP clients
- Multi-arch image: `linux/amd64`, `linux/arm64`; ~290 MB
- ~0.6 GB RAM with `lilnormalizer-uk` neural verbalizer (~470 MB in `rule` mode;
  ~1.1 GB with legacy Gemma)

## Voices

The built-in catalog contains **17 voices** with descriptive Ukrainian names. All
preset voices are released under **CC0-1.0** in
[Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0);
the model weights remain MIT-licensed. The catalog is shipped as `voices.npz`
(bundle) and generated into `voices.json` (legacy). The dataset root files are
the retired 29-voice set; use the runtime subdirectories.

Upgrading from 0.8.x: the retired `Speaker_*` names are no longer part of the
catalog and return `404`. See the
[migration guide](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/MIGRATION.md)
for the 17-voice table, the 12 removed voices, OpenAI aliases and rollback.

## Quick start

The image **does not bundle models**. Clone the repository to get the compose file and
the model-downloader script, then use the published image instead of building:

```bash
git clone https://github.com/Karnemorkon/holos-tts-core.git
cd holos-tts-core
# in docker-compose.yml replace the `build:` block with:
#   image: morkon06/holostts-core:0.9.3
docker compose up -d
```

Minimal compose (the full version with resource limits and healthcheck is in the repository):

```yaml
services:
  holos-core:
    image: morkon06/holostts-core:0.9.3
    container_name: holos-core
    ports:
      - "8004:8004"
    environment:
      - HOLOS_MODELS_DIR=/app/models
      - HOLOS_VERBALIZER_DIR=/app/models/verbalizer/lilnormalizer-uk
      - HOLOS_PORT=8004
      - HOLOS_THREADS=0
      - HOLOS_SPEAKERS_DIR=/app/speakers
    volumes:
      - holos_core_models:/app/models:ro
      - holos_core_speakers:/app/speakers
    depends_on:
      downloader:
        condition: service_completed_successfully
    restart: unless-stopped

  downloader:
    image: python:3.11-slim
    working_dir: /work
    environment:
      - HF_HOME=/work/.hf_cache
    volumes:
      - .:/work
      - holos_core_models:/work/models
    command: >
      sh -c "pip install -q huggingface_hub &&
             python3 scripts/download_models.py --out models"

volumes:
  holos_core_models:
  holos_core_speakers:
```

The `downloader` fetches the public models (~0.7 GB, no token) on first start;
subsequent starts skip existing files. Then open **http://localhost:8004/** and check:

```bash
curl http://localhost:8004/healthz
# {"status":"ok","engine":"holos-tts-core-native","version":"0.9.3","cloning":true,...}
```

## Web UI and voice cloning

Upload a WAV (clean speech), enter a name, and the cloned voice becomes available
everywhere as a normal `voice` (REST, OpenAI API, WebSocket).

```bash
curl -X POST http://localhost:8004/api/voices \
  -H 'Content-Type: application/json' \
  -d '{"name":"My Voice","audio_base64":"<base64 WAV>"}'

curl http://localhost:8004/api/voices
curl -X DELETE http://localhost:8004/api/voices/My%20Voice
```

Cloned voices are stored as `speakers/*.npy` (numpy-compatible with HolosTTS-hybrid).
Do not clone voices without consent.

## API

Custom JSON endpoint:

```bash
curl -X POST http://localhost:8004/api/synthesize \
  -H 'Content-Type: application/json' \
  -d '{"text":"Привіт, це HolosTTS.","voice":"Жіноче контральто · доросле · темне"}'
# -> JSON with duration_sec, verbalized_text and audio_base64 (WAV)
```

Multi-speaker dialogue:

```bash
curl -X POST http://localhost:8004/api/synthesize_dialogue \
  -H 'Content-Type: application/json' \
  -d '{"segments":[{"text":"Привіт, я Олена.","voice":"Жіноче контральто · доросле · темне"},
                   {"text":"Привіт, я Іван.","voice":"Чоловічий баритон · зрілий · теплий","start_offset_ms":1200}]}'
# -> JSON with per-segment offsets and a mixed audio_base64 (WAV)
```

OpenAI-compatible endpoint:

```bash
curl -X POST http://localhost:8004/v1/audio/speech \
  -H 'Content-Type: application/json' \
  -d '{"model":"tts-1","input":"Привіт!","voice":"Жіноче контральто · доросле · темне","response_format":"wav"}' \
  -o speech.wav
```

`response_format`: `wav` or `pcm`; `stream: true` enables chunked transfer.
WebSocket: `/api/ws/synthesize` (PCM16 chunks). No authentication.

MCP endpoint: `POST /mcp` (stateless Streamable HTTP, JSON-RPC 2.0) with tools
`synthesize`, `synthesize_dialogue`, `list_voices`, `clone_voice`, `delete_voice`,
`verbalize`, `info`. For stdio MCP clients use `holos-mcp` (in `PATH` in the image)
with `HOLOS_MCP_URL` (default `http://127.0.0.1:8004/mcp`). The image also ships
`holos-cli` for `docker compose exec holos-core holos-cli info`.

## Configuration

| Variable | Default | Description |
|---|---|---|
| `HOLOS_PORT` | `8004` | HTTP port |
| `HOLOS_HOST` | `0.0.0.0` | Bind address (portable builds use `127.0.0.1`) |
| `HOLOS_MODELS_DIR` | `/app/models` | Models directory (read-only) |
| `HOLOS_VERBALIZER_DIR` | `""` / image: `lilnormalizer-uk` | Neural verbalizer dir; empty = `rule` only |
| `HOLOS_SPEAKERS_DIR` | `/app/speakers` | Cloned voices (`speakers/*.npy`) |
| `HOLOS_THREADS` | `0` | ONNX threads, `0` = 80% of available cores (cgroup quota aware) |
| `HOLOS_METRICS` | `0` | Per-request timings in logs/responses |
| `HOLOS_MAX_TEXT_CHARS` | `50000` | Max text length in Unicode code points for streaming paths (WS, `/v1/audio/speech` with `stream: true`); `0` = unlimited |
| `HOLOS_MAX_NONSTREAM_CHARS` | `50000` | Max text length in code points for in-memory WAV/base64 paths (`/api/synthesize`, dialogue, non-stream OpenAI); `0` = unlimited |
| `HOLOS_EXPORT_DIR` | `/tmp/holos-exports` | Temporary WAV files for Web UI `export: true` (large texts; TTL 6 h) |

> `HOLOS_VERBALIZER_DIR` defaults to `lilnormalizer-uk` in the image; if those files
> are absent the server falls back to `rule`. Legacy `gemma-int8` stays in the model
> repo for rollback (`download_models.py --with-gemma`). The contextual stress model
> is auto-detected at `$HOLOS_MODELS_DIR/stress/lilstressor-int8/model.onnx`
> (`HOLOS_LILSTRESSOR` to override, `HOLOS_STRESS_BACKEND=legacy|off` to roll back).

## Image tags

- `latest` — latest release
- `0.9.3` — pinned release
- Published only from `v*` tags; there are no `sha-*` tags.
- Both tags are multi-arch manifests (`linux/amd64` + `linux/arm64`); the ARM64 image
  passes a runtime smoke test (healthz, synthesis, clone) before publication.

## Documentation

- Source and full docs: https://github.com/Karnemorkon/holos-tts-core
- [API](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/API.md) ·
  [Configuration](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/CONFIGURATION.md) ·
  [Models](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/MODELS.md) ·
  [Migration 0.8.9](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/MIGRATION.md) ·
  [Release 0.9.3](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/RELEASE-0.9.3.md) ·
  [Release 0.9.2](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/RELEASE-0.9.2.md) ·
  [Release 0.9.1](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/RELEASE-0.9.1.md) ·
  [CLI](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/CLI.md) ·
  [MCP](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/MCP.md) ·
  [Benchmarks](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/BENCHMARKS.md) ·
  [Portable builds](https://github.com/Karnemorkon/holos-tts-core/blob/main/docs/PORTABLE.md)
- Releases: https://github.com/Karnemorkon/holos-tts-core/releases
- Original models: https://huggingface.co/patriotyk
- Model mirror used by the image: https://huggingface.co/Morkon/holos-native-models

## License

Project code: see [LICENSE](https://github.com/Karnemorkon/holos-tts-core/blob/main/LICENSE).
Built-in voices are CC0-1.0
([Morkon/holos-voices-uk-cc0](https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0)).
Model weights remain under their original licenses: TTS bundle weights are MIT;
`verbalizer/lilnormalizer-uk` and derived `stress/lilstressor-int8` weights (from
[skypro1111/lilstressor-uk](https://huggingface.co/skypro1111/lilstressor-uk)) are
Apache-2.0; legacy `gemma-int8` is under Gemma Terms of Use. See the model repo README for details.
