#!/usr/bin/env bash
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../.." && pwd)"

BUNDLE="${1:?usage: make-appimage.sh <bundle-dir> <models-dir> [output]}"
MODELS="${2:?usage: make-appimage.sh <bundle-dir> <models-dir> [output]}"
VERSION="${VERSION:-$("$BUNDLE/bin/holos-cli" version)}"
OUT="${3:-$REPO_ROOT/dist/holos-tts-core-${VERSION}-x86_64.AppImage}"
APPDIR="${APPDIR:-$REPO_ROOT/build/appimage/AppDir}"
APPIMAGETOOL="${APPIMAGETOOL:-$REPO_ROOT/build/appimage/appimagetool-x86_64.AppImage}"
APPIMAGETOOL_URL="${APPIMAGETOOL_URL:-https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage}"

for exe in holos-server holos-cli holos-mcp; do
    [ -x "$BUNDLE/bin/$exe" ] || { echo "missing $BUNDLE/bin/$exe" >&2; exit 1; }
done

required=(
    holos-onnx/holos_onnx.json
    holos-onnx/encoder.onnx
    holos-onnx/prosody.onnx
    holos-onnx/decoder.onnx
    holos-onnx/decoder_window.onnx
    holos-onnx/source.onnx
    holos-onnx/voices.npz
    voice_encoder.onnx
    stress.trie
    stress/lilstressor-int8/config.json
    stress/lilstressor-int8/model.onnx
    stress/lilstressor-int8/LICENSE-APACHE-2.0.txt
    stress/lilstressor-int8/NOTICE.md
    accentor-lite.onnx
    verbalizer/lilnormalizer-uk/config.json
    verbalizer/lilnormalizer-uk/encoder.onnx
    verbalizer/lilnormalizer-uk/spans.onnx
    verbalizer/lilnormalizer-uk/decoder_step.onnx
    verbalizer/lilnormalizer-uk/LICENSE
    verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt
    verbalizer/lilnormalizer-uk/NOTICE.md
)
for f in "${required[@]}"; do
    [ -s "$MODELS/$f" ] || { echo "missing model: $MODELS/$f" >&2; exit 1; }
done

[ -f "$REPO_ROOT/LICENSE" ] || { echo "missing $REPO_ROOT/LICENSE" >&2; exit 1; }

rm -rf "$APPDIR"
mkdir -p \
    "$APPDIR/usr/bin" \
    "$APPDIR/usr/lib" \
    "$APPDIR/usr/share/holos-tts/models" \
    "$APPDIR/usr/share/applications" \
    "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
    "$APPDIR/usr/share/doc/holos-tts"

cp -a "$BUNDLE/bin/." "$APPDIR/usr/bin/"
cp -a "$BUNDLE/lib/." "$APPDIR/usr/lib/"
cp -a "$MODELS/." "$APPDIR/usr/share/holos-tts/models/"
find "$APPDIR/usr/share/holos-tts/models" -type f -name '*.part' -delete
# Шаблон словника користувача (у AppImage моделі read-only; AppRun копіює
# його у DATA_DIR при першому запуску).
[ -f "$APPDIR/usr/share/holos-tts/models/stress_user.txt" ] || \
    cp "$REPO_ROOT/packaging/stress_user.txt" "$APPDIR/usr/share/holos-tts/models/stress_user.txt"

cp "$HERE/AppRun" "$APPDIR/AppRun"
chmod +x "$APPDIR/AppRun"
cp "$HERE/holos-tts.desktop" "$APPDIR/holos-tts.desktop"
cp "$HERE/holos-tts.desktop" "$APPDIR/usr/share/applications/holos-tts.desktop"
cp "$HERE/holos-tts.png" "$APPDIR/holos-tts.png"
cp "$HERE/holos-tts.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/holos-tts.png"
ln -sf holos-tts.png "$APPDIR/.DirIcon"

cp "$REPO_ROOT/LICENSE" "$APPDIR/usr/share/doc/holos-tts/LICENSE"
cp "$MODELS/verbalizer/lilnormalizer-uk/LICENSE" "$APPDIR/usr/share/doc/holos-tts/LILNORMALIZER-UK-LICENSE"
cp "$MODELS/verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt" "$APPDIR/usr/share/doc/holos-tts/LILNORMALIZER-UK-LICENSE-APACHE-2.0.txt"
cp "$MODELS/verbalizer/lilnormalizer-uk/NOTICE.md" "$APPDIR/usr/share/doc/holos-tts/LILNORMALIZER-UK-NOTICE.md"
cp "$MODELS/stress/lilstressor-int8/LICENSE-APACHE-2.0.txt" "$APPDIR/usr/share/doc/holos-tts/LILSTRESSOR-UK-LICENSE-APACHE-2.0.txt"
cp "$MODELS/stress/lilstressor-int8/NOTICE.md" "$APPDIR/usr/share/doc/holos-tts/LILSTRESSOR-UK-NOTICE.md"

if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$APPDIR/holos-tts.desktop"
fi

"$HERE/check-glibc.sh" "$APPDIR" 2.35

if [ ! -x "$APPIMAGETOOL" ]; then
    mkdir -p "$(dirname "$APPIMAGETOOL")"
    echo "downloading appimagetool 1.9.1..."
    curl -fL --retry 3 --retry-delay 2 -o "$APPIMAGETOOL" "$APPIMAGETOOL_URL"
    chmod +x "$APPIMAGETOOL"
fi

mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
ARCH=x86_64 VERSION="$VERSION" APPIMAGE_EXTRACT_AND_RUN=1 \
    "$APPIMAGETOOL" --no-appstream "$APPDIR" "$OUT"

echo
echo "AppImage: $OUT"
du -h "$OUT"
sha256sum "$OUT"
