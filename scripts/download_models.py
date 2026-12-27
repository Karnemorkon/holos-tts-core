#!/usr/bin/env python3
"""Download HolosTTS native models from the public HF repos.

Weights come from Morkon/holos-native-models. The voice catalog is always
fetched from the Morkon/holos-voices-uk-cc0 dataset (runtime path
onnx/voices.npz, 17 CC0 voices), so existing installs pick up catalog updates
even when the rest of the models is already present.

Default format is the multi-stage `holos-onnx` bundle:
  models/holos-onnx/{holos_onnx.json,encoder,prosody,decoder,decoder_window,source,voices.npz}
  models/stress.trie
  models/stress/lilstressor-int8/...   (контекстна модель наголосів, INT8, ~22.4 МБ)
  models/accentor-lite.onnx            (legacy fallback)
  models/voice_encoder.onnx
  models/verbalizer/lilnormalizer-uk/...   (3 INT8 ONNX-графи, ~13.4 МБ)

Legacy single-graph layout (`--format legacy`):
  models/holos_cpu_int8.onnx
  models/vocab.json
  models/voices.json   (generated from the dataset voices.npz)
  + stress.trie / accentor-lite.onnx / voice_encoder.onnx / verbalizer/...

Only files missing locally are fetched (adding a new model to the repo does
not re-download the rest); --force re-downloads everything. The default bundle
includes the lilnormalizer-uk verbalizer (3 INT8 ONNX graphs, v10, ~13.4 MB),
so a clean install starts with `verbalizer: "neural+rule"`. The 100%-parity
variant (2 FP32 + INT8 decoder, ~34.9 MB) is opt-in via
`--with-lilnormalizer-parity`; legacy Gemma and M2M100 verbalizers stay in the
repo for rollback (--with-gemma / --with-m2m100).

Verification is enabled by default: the bundle `SHA256SUMS` is checked (the
voices.npz line is rewritten after the catalog refresh), the INT8 SHA-256 digests
of `lilstressor-int8/model.onnx` and all quantized graphs in
`lilnormalizer-uk/` (and `-parity/`, if present) are checked against their
`config.json`, and the voice catalog is validated (17
unique names, 256 finite float32 values each) in both `voices.npz` and legacy
`voices.json`. Use --no-verify to skip, or --verify-only to check an existing
directory without downloading anything.

Usage:
  python3 scripts/download_models.py [--out DIR] [--repo REPO]
      [--format legacy|bundle] [--force] [--no-lilstressor] [--with-lilnormalizer-parity]
      [--with-gemma] [--with-m2m100]
      [--voices-url URL] [--verify | --no-verify] [--verify-only]

Requires: pip install huggingface_hub (not needed for --verify-only).
Public repos — no token needed.
"""

from __future__ import annotations

import argparse
import ast
import hashlib
import json
import math
import os
import shutil
import struct
import sys
import tempfile
import urllib.request
import zipfile

EXPECTED_VOICES = 17
VOICE_DIM = 256

# Voice catalog lives in a separate HF dataset. Only the runtime subdirectories
# (onnx/, onnx-int8/, mlx/) hold the current 17-voice file; the dataset root
# still contains the retired 29-voice files and must not be used.
DEFAULT_VOICES_URL = (
    "https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0/resolve/main/onnx/voices.npz"
)

# Legacy format: repo_path -> local_path (relative to --out)
FLAT_MAP = {
    "stress/stress.trie": "stress.trie",
    "tts/vocab.json": "vocab.json",
    "tts/holos_cpu_int8.onnx": "holos_cpu_int8.onnx",
    "accentor/accentor-lite.onnx": "accentor-lite.onnx",
    "tts/voice_encoder.onnx": "voice_encoder.onnx",
}

# Keep directory structure: repo_prefix -> local_prefix
TREE_PREFIXES = {
    "verbalizer/lilnormalizer-uk": "verbalizer/lilnormalizer-uk",
    "stress/lilstressor-int8": "stress/lilstressor-int8",
}

# 100%-parity lilnormalizer variant (2 FP32 + INT8 decoder): opt-in
PARITY_PREFIX = {"verbalizer/lilnormalizer-uk-parity": "verbalizer/lilnormalizer-uk-parity"}

# Legacy Gemma verbalizer (rollback / A-B): --with-gemma
GEMMA_PREFIX = {"verbalizer/gemma-int8": "verbalizer/gemma-int8"}

# Legacy backend (rollback / A-B): --with-m2m100
M2M100_PREFIX = {"verbalizer/onnx-int8": "verbalizer/onnx-int8"}

# Bundle format (holos-onnx-int8): repo_path -> local_path
BUNDLE_FLAT_MAP = {
    "holos-onnx-int8/holos_onnx.json": "holos-onnx/holos_onnx.json",
    "holos-onnx-int8/encoder.onnx": "holos-onnx/encoder.onnx",
    "holos-onnx-int8/prosody.onnx": "holos-onnx/prosody.onnx",
    "holos-onnx-int8/decoder.onnx": "holos-onnx/decoder.onnx",
    "holos-onnx-int8/decoder_window.onnx": "holos-onnx/decoder_window.onnx",
    "holos-onnx-int8/source.onnx": "holos-onnx/source.onnx",
    "holos-onnx-int8/SHA256SUMS": "holos-onnx/SHA256SUMS",
    "holos-onnx-int8/README.md": "holos-onnx/README.md",
}

# Bundle stress & accentor (same as legacy)
BUNDLE_FLAT_MAP_EXTRA = {
    "stress/stress.trie": "stress.trie",
    "accentor/accentor-lite.onnx": "accentor-lite.onnx",
    "tts/voice_encoder.onnx": "voice_encoder.onnx",
}


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def read_npy(path: str):
    """Minimal .npy reader (stdlib only). Returns (dtype, shape, data bytes)."""
    with open(path, "rb") as f:
        magic = f.read(6)
        if magic != b"\x93NUMPY":
            raise ValueError(f"{path}: not a .npy file")
        version = f.read(2)
        if len(version) != 2:
            raise ValueError(f"{path}: truncated .npy version")
        major = version[0]
        if major == 1:
            hlen = struct.unpack("<H", f.read(2))[0]
        elif major in (2, 3):
            hlen = struct.unpack("<I", f.read(4))[0]
        else:
            raise ValueError(f"{path}: unsupported .npy version {major}")
        header = f.read(hlen)
        try:
            meta = ast.literal_eval(header.decode("latin1"))
        except (SyntaxError, ValueError) as exc:
            raise ValueError(f"{path}: invalid .npy header: {exc}") from exc
        data = f.read()
    return meta.get("descr"), meta.get("shape"), data


def parse_unicode_npy(path: str, expected_shape: tuple[int, ...]) -> list[str]:
    dtype, shape, data = read_npy(path)
    if not isinstance(dtype, str) or not dtype.startswith(("<U", "|U")):
        raise ValueError(f"{path}: expected unicode dtype, got {dtype!r}")
    if tuple(shape) != expected_shape:
        raise ValueError(f"{path}: expected shape {expected_shape}, got {shape}")
    maxlen = int(dtype[2:])
    count = expected_shape[0]
    expected_bytes = count * maxlen * 4
    if len(data) != expected_bytes:
        raise ValueError(f"{path}: expected {expected_bytes} data bytes, got {len(data)}")
    out = []
    for i in range(count):
        chunk = data[i * maxlen * 4:(i + 1) * maxlen * 4]
        codepoints = struct.unpack(f"<{maxlen}I", chunk)
        out.append("".join(chr(cp) for cp in codepoints).split("\x00", 1)[0])
    return out


def parse_f32_npy(path: str, expected_shape: tuple[int, int]) -> list[list[float]]:
    dtype, shape, data = read_npy(path)
    if dtype not in ("<f4", "|f4"):
        raise ValueError(f"{path}: expected float32 dtype, got {dtype!r}")
    if tuple(shape) != expected_shape:
        raise ValueError(f"{path}: expected shape {expected_shape}, got {shape}")
    rows, cols = expected_shape
    expected_bytes = rows * cols * 4
    if len(data) != expected_bytes:
        raise ValueError(f"{path}: expected {expected_bytes} data bytes, got {len(data)}")
    flat = struct.unpack(f"<{rows * cols}f", data)
    values = [list(flat[i * cols:(i + 1) * cols]) for i in range(rows)]
    for r, row in enumerate(values):
        for v in row:
            if not math.isfinite(v):
                raise ValueError(f"{path}: non-finite value at row {r}")
    return values


def verify_voices_npz(path: str) -> None:
    if not os.path.isfile(path):
        raise FileNotFoundError(f"missing voices.npz: {path}")
    with zipfile.ZipFile(path) as zf, tempfile.TemporaryDirectory() as tmp_dir:
        names = set(zf.namelist())
        if names != {"names.npy", "values.npy"}:
            raise ValueError(
                f"{path}: expected exactly names.npy and values.npy, got {sorted(names)}"
            )
        zf.extract("names.npy", tmp_dir)
        zf.extract("values.npy", tmp_dir)
        voice_names = parse_unicode_npy(os.path.join(tmp_dir, "names.npy"),
                                        (EXPECTED_VOICES,))
        parse_f32_npy(os.path.join(tmp_dir, "values.npy"),
                      (EXPECTED_VOICES, VOICE_DIM))
    if len(set(voice_names)) != len(voice_names):
        raise ValueError(f"{path}: duplicate voice names")
    print(f"  OK {path}: {EXPECTED_VOICES} voices x {VOICE_DIM} float32")


def verify_voices_json(path: str) -> None:
    if not os.path.isfile(path):
        raise FileNotFoundError(f"missing voices.json: {path}")
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    if not isinstance(data, dict):
        raise ValueError(f"{path}: expected a JSON object")
    if len(data) != EXPECTED_VOICES:
        raise ValueError(f"{path}: expected {EXPECTED_VOICES} voices, got {len(data)}")
    for name, arr in data.items():
        if not isinstance(arr, list) or len(arr) != VOICE_DIM:
            raise ValueError(f"{path}: voice {name!r} must have {VOICE_DIM} floats")
        for v in arr:
            if not isinstance(v, (int, float)) or not math.isfinite(v):
                raise ValueError(f"{path}: voice {name!r} has a non-finite value")
    print(f"  OK {path}: {EXPECTED_VOICES} voices x {VOICE_DIM} floats")


def verify_sha256sums(manifest: str, base_dir: str) -> None:
    if not os.path.isfile(manifest):
        raise FileNotFoundError(f"missing SHA256SUMS: {manifest}")
    checked = 0
    with open(manifest, encoding="utf-8") as f:
        for lineno, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) != 2:
                raise ValueError(f"{manifest}:{lineno}: expected '<sha256>  <file>'")
            digest, name = parts
            path = os.path.join(base_dir, name)
            if not os.path.isfile(path):
                raise FileNotFoundError(f"{manifest}: missing listed file {name}")
            actual = sha256_file(path)
            if actual != digest.lower():
                raise ValueError(
                    f"{path}: SHA256 mismatch (expected {digest}, got {actual})"
                )
            checked += 1
    if checked == 0:
        raise ValueError(f"{manifest}: no checksums found")
    print(f"  OK {manifest}: {checked} file(s)")


def update_sha256sums_voices(manifest: str, voices_path: str) -> None:
    """Rewrite the voices.npz line in an existing SHA256SUMS manifest."""
    digest = sha256_file(voices_path)
    lines: list[str] = []
    replaced = False
    if os.path.isfile(manifest):
        with open(manifest, encoding="utf-8") as f:
            for line in f:
                stripped = line.strip()
                if stripped and not stripped.startswith("#"):
                    parts = stripped.split()
                    if len(parts) == 2 and parts[1] == "voices.npz":
                        lines.append(f"{digest}  voices.npz\n")
                        replaced = True
                        continue
                lines.append(line if line.endswith("\n") else line + "\n")
    if not replaced:
        lines.append(f"{digest}  voices.npz\n")
    with open(manifest, "w", encoding="utf-8") as f:
        f.writelines(lines)


def write_voices_json_from_npz(npz_path: str, json_path: str) -> None:
    """Generate legacy voices.json from any voices.npz (catalog-size agnostic)."""
    with zipfile.ZipFile(npz_path) as zf, tempfile.TemporaryDirectory() as tmp_dir:
        names = set(zf.namelist())
        if names != {"names.npy", "values.npy"}:
            raise ValueError(
                f"{npz_path}: expected exactly names.npy and values.npy, got {sorted(names)}"
            )
        zf.extract("names.npy", tmp_dir)
        zf.extract("values.npy", tmp_dir)
        _, values_shape, _ = read_npy(os.path.join(tmp_dir, "values.npy"))
        if (not isinstance(values_shape, tuple) or len(values_shape) != 2
                or values_shape[1] != VOICE_DIM):
            raise ValueError(
                f"{npz_path}: values.npy must have shape (N, {VOICE_DIM}), "
                f"got {values_shape}")
        count = values_shape[0]
        voice_names = parse_unicode_npy(os.path.join(tmp_dir, "names.npy"),
                                        (count,))
        values = parse_f32_npy(os.path.join(tmp_dir, "values.npy"),
                               (count, VOICE_DIM))
    data = {name: row for name, row in zip(voice_names, values)}
    with open(json_path, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
    print(f"  generated {json_path} ({len(data)} voices)")


def fetch_voices(url: str, out: str, fmt: str, verify: bool = True) -> None:
    """Download the current voice catalog and install it for the chosen format."""
    os.makedirs(out, exist_ok=True)
    print(f"Downloading voice catalog from {url} ...")
    fd, tmp_npz = tempfile.mkstemp(suffix=".npz")
    os.close(fd)
    try:
        urllib.request.urlretrieve(url, tmp_npz)
        if verify:
            verify_voices_npz(tmp_npz)
        if fmt == "bundle":
            dst = os.path.join(out, "holos-onnx", "voices.npz")
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if os.path.exists(dst):
                os.remove(dst)
            os.replace(tmp_npz, dst)
            tmp_npz = ""
            size_kb = os.path.getsize(dst) / 1024
            print(f"  {dst}  ({size_kb:.1f} KB)")
            update_sha256sums_voices(
                os.path.join(out, "holos-onnx", "SHA256SUMS"), dst)
        else:  # legacy
            write_voices_json_from_npz(tmp_npz, os.path.join(out, "voices.json"))
    finally:
        if tmp_npz and os.path.exists(tmp_npz):
            os.remove(tmp_npz)


def verify_lilstressor(out: str) -> None:
    """Check the INT8 lilstressor-uk weights against config.json (if present)."""
    d = os.path.join(out, "stress", "lilstressor-int8")
    model = os.path.join(d, "model.onnx")
    cfg_path = os.path.join(d, "config.json")
    if not os.path.isfile(model):
        raise FileNotFoundError(f"missing lilstressor model: {model}")
    if not os.path.isfile(cfg_path):
        raise FileNotFoundError(f"missing lilstressor config: {cfg_path}")
    with open(cfg_path, encoding="utf-8") as f:
        cfg = json.load(f)
    expected = cfg.get("quantized_model_sha256", "")
    if not expected:
        raise ValueError(f"{cfg_path}: missing quantized_model_sha256")
    actual = sha256_file(model)
    if actual != expected.lower():
        raise ValueError(f"{model}: SHA256 mismatch (expected {expected}, got {actual})")
    size = cfg.get("quantized_model_bytes")
    if size and os.path.getsize(model) != size:
        raise ValueError(f"{model}: size mismatch (expected {size}, got {os.path.getsize(model)})")
    print(f"  OK {model}: INT8 lilstressor-uk, {os.path.getsize(model) / 1048576:.2f} MB")


def verify_lilnormalizer_dir(d: str) -> None:
    """Check every quantized graph in a lilnormalizer-uk dir against config.json."""
    cfg_path = os.path.join(d, "config.json")
    if not os.path.isfile(cfg_path):
        return  # rollback layout without this verbalizer
    with open(cfg_path, encoding="utf-8") as f:
        cfg = json.load(f)
    entries = [(k[len("quantized_"):-len("_sha256")], v)
               for k, v in cfg.items()
               if k.startswith("quantized_") and k.endswith("_sha256")]
    if not entries:
        raise ValueError(f"{cfg_path}: missing quantized_*_sha256 entries")
    for stem, expected in entries:
        # Older parity configs name decoder_step as "decoder".
        fname = "decoder_step.onnx" if stem == "decoder" else stem + ".onnx"
        model = os.path.join(d, fname)
        if not os.path.isfile(model):
            raise FileNotFoundError(f"missing quantized graph: {model}")
        actual = sha256_file(model)
        if actual != str(expected).lower():
            raise ValueError(f"{model}: SHA256 mismatch (expected {expected}, got {actual})")
        size = cfg.get(f"quantized_{stem}_bytes")
        if size and os.path.getsize(model) != size:
            raise ValueError(f"{model}: size mismatch (expected {size}, got {os.path.getsize(model)})")
        print(f"  OK {model}: INT8 lilnormalizer-uk {stem}, "
              f"{os.path.getsize(model) / 1048576:.2f} MB")


def verify_lilnormalizer(out: str) -> None:
    verify_lilnormalizer_dir(os.path.join(out, "verbalizer", "lilnormalizer-uk"))
    verify_lilnormalizer_dir(os.path.join(out, "verbalizer", "lilnormalizer-uk-parity"))


def verify_layout(out: str, fmt: str, with_lilstressor: bool = True) -> None:
    print("Verifying model files ...")
    if fmt == "bundle":
        verify_sha256sums(os.path.join(out, "holos-onnx", "SHA256SUMS"),
                          os.path.join(out, "holos-onnx"))
        verify_voices_npz(os.path.join(out, "holos-onnx", "voices.npz"))
    voices_json = os.path.join(out, "voices.json")
    if os.path.isfile(voices_json):
        verify_voices_json(voices_json)
    verify_lilnormalizer(out)
    if with_lilstressor:
        verify_lilstressor(out)


def local_relpath(src_rel: str, flat_map: dict[str, str],
                  tree_prefixes: dict[str, str]) -> str | None:
    if src_rel in flat_map:
        return flat_map[src_rel]
    for src_prefix, dst_prefix in tree_prefixes.items():
        if src_rel.startswith(src_prefix + "/"):
            return os.path.join(dst_prefix, src_rel[len(src_prefix) + 1:])
    return None


def tree_remote_files(remote_files: list[str], prefix: str) -> list[str]:
    return [f for f in remote_files if f.startswith(prefix + "/")]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default="models")
    ap.add_argument("--repo", default="Morkon/holos-native-models")
    ap.add_argument("--token", default=os.environ.get("HF_TOKEN", ""))
    ap.add_argument("--force", action="store_true",
                    help="re-download even if models are already present")
    ap.add_argument("--with-lilnormalizer-parity", action="store_true",
                    help="also download 100%%-parity lilnormalizer-uk variant "
                         "(verbalizer/lilnormalizer-uk-parity, ~34.9 MB)")
    ap.add_argument("--with-gemma", action="store_true",
                    help="also download legacy Gemma verbalizer (verbalizer/gemma-int8)")
    ap.add_argument("--with-m2m100", action="store_true",
                    help="also download legacy M2M100 verbalizer (verbalizer/onnx-int8)")
    ap.add_argument("--no-lilstressor", action="store_true",
                    help="skip the contextual lilstressor-uk INT8 stress model")
    ap.add_argument("--format", choices=["legacy", "bundle"], default="bundle",
                    help="model format to download: legacy (single ONNX) or bundle (holos-onnx)")
    ap.add_argument("--verify", dest="verify", action="store_true", default=True,
                    help="verify SHA256SUMS and voice catalog (default)")
    ap.add_argument("--no-verify", dest="verify", action="store_false",
                    help="skip verification")
    ap.add_argument("--verify-only", action="store_true",
                    help="only verify an existing model directory; do not download")
    ap.add_argument("--voices-url",
                    default=os.environ.get("HOLOS_VOICES_URL") or DEFAULT_VOICES_URL,
                    help="voice catalog URL (default: Morkon/holos-voices-uk-cc0 onnx/voices.npz)")
    args = ap.parse_args()

    if args.verify_only and not args.verify:
        print("ERROR: --verify-only conflicts with --no-verify", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)

    if args.format == "legacy":
        flat_map = dict(FLAT_MAP)
        tree_prefixes = dict(TREE_PREFIXES)
        format_name = "legacy"
    else:  # bundle
        flat_map = {**BUNDLE_FLAT_MAP, **BUNDLE_FLAT_MAP_EXTRA}
        tree_prefixes = dict(TREE_PREFIXES)
        format_name = "bundle"

    if args.no_lilstressor:
        tree_prefixes.pop("stress/lilstressor-int8", None)
    if args.with_lilnormalizer_parity:
        tree_prefixes.update(PARITY_PREFIX)
    if args.with_gemma:
        tree_prefixes.update(GEMMA_PREFIX)
    if args.with_m2m100:
        tree_prefixes.update(M2M100_PREFIX)
        flat_map.pop("verbalizer/onnx-int8", None)

    if args.verify_only:
        try:
            verify_layout(args.out, args.format, not args.no_lilstressor)
        except Exception as exc:
            print(f"ERROR: verification failed: {exc}", file=sys.stderr)
            return 1
        print("Verification passed.")
        return 0

    try:
        from huggingface_hub import list_repo_files, snapshot_download
    except ImportError:
        print("ERROR: huggingface_hub not installed. Run: pip install huggingface_hub",
              file=sys.stderr)
        return 1

    token = args.token or None
    try:
        remote_files = list_repo_files(args.repo, token=token)
    except Exception as exc:
        print(f"ERROR: cannot list {args.repo}: {exc}", file=sys.stderr)
        return 1

    missing_flat: list[str] = []
    repo_missing: list[str] = []
    for src_rel, dst_rel in flat_map.items():
        if src_rel not in remote_files:
            repo_missing.append(src_rel)
            print(f"  MISSING in repo: {src_rel}", file=sys.stderr)
            continue
        dst = os.path.join(args.out, dst_rel)
        if args.force or not (os.path.isfile(dst) and os.path.getsize(dst) > 0):
            missing_flat.append(src_rel)

    missing_tree: list[str] = []
    tree_missing_files: list[str] = []
    for src_prefix, dst_prefix in tree_prefixes.items():
        files = tree_remote_files(remote_files, src_prefix)
        if not files:
            repo_missing.append(src_prefix + "/")
            print(f"  MISSING tree in repo: {src_prefix}", file=sys.stderr)
            continue
        need = False
        for src_rel in files:
            dst_rel = os.path.join(dst_prefix, src_rel[len(src_prefix) + 1:])
            dst = os.path.join(args.out, dst_rel)
            if args.force or not (os.path.isfile(dst) and os.path.getsize(dst) > 0):
                need = True
                tree_missing_files.append(src_rel)
        if need:
            missing_tree.append(src_prefix + "/*")

    if repo_missing:
        print(f"ERROR: {args.repo} is missing required paths: {', '.join(repo_missing)}",
              file=sys.stderr)
        return 1

    if not missing_flat and not missing_tree:
        print(f"Models ({format_name}) already present in {args.out} — "
              f"refreshing voice catalog only.")
    else:
        allow_patterns = missing_flat + missing_tree
        total = len(missing_flat) + len(tree_missing_files)
        print(f"Downloading {total} missing file(s) from {args.repo} "
              f"({format_name}) -> {args.out} ...")
        cache_dir = os.path.join(args.out, ".hf_cache")
        try:
            snapshot_download(
                repo_id=args.repo,
                local_dir=cache_dir,
                token=token,
                allow_patterns=allow_patterns,
            )
        except Exception as exc:
            print(f"ERROR: download failed: {exc}", file=sys.stderr)
            return 1

        def move(src_rel: str) -> None:
            dst_rel = local_relpath(src_rel, flat_map, tree_prefixes)
            if dst_rel is None:
                print(f"  SKIP unexpected file: {src_rel}", file=sys.stderr)
                return
            src = os.path.join(cache_dir, src_rel)
            dst = os.path.join(args.out, dst_rel)
            if not os.path.exists(src):
                print(f"  MISSING after download: {src_rel}", file=sys.stderr)
                return
            os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
            if os.path.exists(dst):
                os.remove(dst)
            os.replace(src, dst)
            size_mb = os.path.getsize(dst) / 1e6
            print(f"  {dst_rel}  ({size_mb:.1f} MB)")

        for src_rel in missing_flat + tree_missing_files:
            if not src_rel.endswith(".lock"):
                move(src_rel)

        shutil.rmtree(cache_dir, ignore_errors=True)

    # The voice catalog is refreshed from the dataset on every run, so existing
    # installs (and CI model caches) pick up catalog updates without --force.
    try:
        fetch_voices(args.voices_url, args.out, args.format, verify=args.verify)
    except Exception as exc:
        print(f"ERROR: voice catalog download failed: {exc}", file=sys.stderr)
        return 1

    if args.verify:
        try:
            verify_layout(args.out, args.format, not args.no_lilstressor)
        except Exception as exc:
            print(f"ERROR: verification failed: {exc}", file=sys.stderr)
            return 1

    out_abs = os.path.abspath(args.out)
    print("\nDone. Launch server with:")
    print(f"  HOLOS_MODELS_DIR={out_abs} \\")
    if args.format == "bundle":
        print(f"  HOLOS_ONNX={os.path.join(out_abs, 'holos-onnx')} \\")
    print(f"  HOLOS_VERBALIZER_DIR={os.path.join(out_abs, 'verbalizer', 'lilnormalizer-uk')} \\")
    print("  holos-server")
    if args.with_gemma:
        print(f"\nLegacy Gemma: HOLOS_VERBALIZER_DIR={os.path.join(out_abs, 'verbalizer', 'gemma-int8')}")
    if args.with_m2m100:
        print(f"\nLegacy M2M100: HOLOS_VERBALIZER_DIR={os.path.join(out_abs, 'verbalizer', 'onnx-int8')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
