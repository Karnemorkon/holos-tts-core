#!/usr/bin/env bash
# Download the default HolosTTS model set (multi-stage holos-onnx bundle,
# ~0.7 GB; INT8 lilstressor-uk + INT8 lilnormalizer-uk v10) from Hugging Face.
# No Python required; only curl and sha256sum. Already present files are
# skipped, but the INT8 SHA-256 digests from config.json are always verified.
# Set HOLOS_WITH_LILNORMALIZER_PARITY=1 to also fetch the 100%-parity variant
# (2 FP32 + INT8 decoder_step, ~34.9 MB).
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${HOLOS_MODELS_DIR:-$DIR/models}"
REPO="${HOLOS_HF_REPO:-Morkon/holos-native-models}"
BASE="https://huggingface.co/$REPO/resolve/main"
# Voice catalog is a separate dataset (runtime path onnx/voices.npz, 17 CC0 voices).
VOICES_URL="${HOLOS_VOICES_URL:-https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0/resolve/main/onnx/voices.npz}"

FILES=(
    "holos-onnx-int8/holos_onnx.json holos-onnx/holos_onnx.json"
    "holos-onnx-int8/encoder.onnx holos-onnx/encoder.onnx"
    "holos-onnx-int8/prosody.onnx holos-onnx/prosody.onnx"
    "holos-onnx-int8/decoder.onnx holos-onnx/decoder.onnx"
    "holos-onnx-int8/decoder_window.onnx holos-onnx/decoder_window.onnx"
    "holos-onnx-int8/source.onnx holos-onnx/source.onnx"
    "stress/stress.trie stress.trie"
    "stress/lilstressor-int8/config.json stress/lilstressor-int8/config.json"
    "stress/lilstressor-int8/model.onnx stress/lilstressor-int8/model.onnx"
    "stress/lilstressor-int8/LICENSE-APACHE-2.0.txt stress/lilstressor-int8/LICENSE-APACHE-2.0.txt"
    "stress/lilstressor-int8/NOTICE.md stress/lilstressor-int8/NOTICE.md"
    "accentor/accentor-lite.onnx accentor-lite.onnx"
    "tts/voice_encoder.onnx voice_encoder.onnx"
    "verbalizer/lilnormalizer-uk/config.json verbalizer/lilnormalizer-uk/config.json"
    "verbalizer/lilnormalizer-uk/encoder.onnx verbalizer/lilnormalizer-uk/encoder.onnx"
    "verbalizer/lilnormalizer-uk/spans.onnx verbalizer/lilnormalizer-uk/spans.onnx"
    "verbalizer/lilnormalizer-uk/decoder_step.onnx verbalizer/lilnormalizer-uk/decoder_step.onnx"
    "verbalizer/lilnormalizer-uk/LICENSE verbalizer/lilnormalizer-uk/LICENSE"
    "verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt"
    "verbalizer/lilnormalizer-uk/NOTICE.md verbalizer/lilnormalizer-uk/NOTICE.md"
)

if [ "${HOLOS_WITH_LILNORMALIZER_PARITY:-0}" = "1" ]; then
    FILES+=(
        "verbalizer/lilnormalizer-uk-parity/config.json verbalizer/lilnormalizer-uk-parity/config.json"
        "verbalizer/lilnormalizer-uk-parity/encoder.onnx verbalizer/lilnormalizer-uk-parity/encoder.onnx"
        "verbalizer/lilnormalizer-uk-parity/spans.onnx verbalizer/lilnormalizer-uk-parity/spans.onnx"
        "verbalizer/lilnormalizer-uk-parity/decoder_step.onnx verbalizer/lilnormalizer-uk-parity/decoder_step.onnx"
        "verbalizer/lilnormalizer-uk-parity/LICENSE verbalizer/lilnormalizer-uk-parity/LICENSE"
        "verbalizer/lilnormalizer-uk-parity/LICENSE-APACHE-2.0.txt verbalizer/lilnormalizer-uk-parity/LICENSE-APACHE-2.0.txt"
        "verbalizer/lilnormalizer-uk-parity/NOTICE.md verbalizer/lilnormalizer-uk-parity/NOTICE.md"
    )
fi

echo "  voices.npz will be fetched from: $VOICES_URL"
command -v curl >/dev/null 2>&1 || {
    echo "Потрібен curl. Встановіть його (apt install curl) і повторіть." >&2
    exit 1
}

mkdir -p "$OUT"

for entry in "${FILES[@]}"; do
    src="${entry%% *}"
    dst="${entry#* }"
    out="$OUT/$dst"

    if [ -s "$out" ]; then
        echo "  skip  $dst"
        continue
    fi

    mkdir -p "$(dirname "$out")"
    echo "  fetch $dst"
    curl -fL --retry 3 --retry-delay 2 -o "$out.part" "$BASE/$src"
    mv "$out.part" "$out"
done

# The voice catalog is always refreshed (cheap, ~21 KB) so existing installs
# pick up dataset updates.
voices_out="$OUT/holos-onnx/voices.npz"
mkdir -p "$(dirname "$voices_out")"
echo "  fetch voices.npz  (from $VOICES_URL)"
curl -fL --retry 3 --retry-delay 2 -o "$voices_out.part" "$VOICES_URL"
mv "$voices_out.part" "$voices_out"

# Verify INT8 derivative weights against quantized_*_sha256 in config.json.
verify_quantized() {
    local dir="$1" cfg="$1/config.json" stem expected actual file
    [ -s "$cfg" ] || return 0
    if ! command -v sha256sum >/dev/null 2>&1; then
        echo "  sha256sum not found — skipping INT8 verification" >&2
        return 0
    fi
    while read -r stem expected; do
        [ -n "$stem" ] || continue
        if [ "$stem" = "decoder" ]; then file="decoder_step.onnx"; else file="$stem.onnx"; fi
        actual="$(sha256sum "$dir/$file" | cut -d' ' -f1)"
        if [ "${actual,,}" != "${expected,,}" ]; then
            echo "ERROR: SHA-256 mismatch for $dir/$file (expected $expected, got $actual)" >&2
            return 1
        fi
        echo "  OK  $dir/$file  INT8 SHA-256"
    done < <(sed -n 's/.*"quantized_\([a-z_]*\)_sha256"[[:space:]]*:[[:space:]]*"\([0-9a-fA-F]\{64\}\)".*/\1 \2/p' "$cfg")
}

verify_quantized "$OUT/stress/lilstressor-int8"
verify_quantized "$OUT/verbalizer/lilnormalizer-uk"
[ ! -s "$OUT/verbalizer/lilnormalizer-uk-parity/config.json" ] || \
    verify_quantized "$OUT/verbalizer/lilnormalizer-uk-parity"

echo
echo "Готово. Запуск: $DIR/holos-tts.sh"
