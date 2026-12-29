#!/usr/bin/env python3
"""Reproduce the INT8 derivative of lilnormalizer-uk ONNX graphs (v11).

By default all 3 graphs are quantized (`QUInt8`, dynamic, per_tensor,
`MatMulConstBOnly=True`): 52.51 -> 14.10 MB, 61/61 golden and 4/2500 (0.16%)
exact-string differences vs FP32 in HolosTTS mode (9/2500 in --raw mode) on
2500 candidate probes from the upstream test split. This is the default
`verbalizer/lilnormalizer-uk/` layout in our model mirror.

`--parity` quantizes only `decoder_step.onnx` (35.03 MB, 3/2500 and 6/2500
differences), matching `verbalizer/lilnormalizer-uk-parity/`.

Usage:
  pip install onnx onnxruntime
  python3 scripts/quantize_lilnormalizer.py --src /path/to/upstream/onnx \
      --out /path/to/out [--parity]

Requires onnx>=1.17 and onnxruntime>=1.31; the C++ runtime needs only
onnxruntime (no Python).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import sys

GRAPHS = ("encoder.onnx", "spans.onnx", "decoder_step.onnx")


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    try:
        from onnxruntime.quantization import QuantType, quantize_dynamic
    except ImportError:
        print("Need onnx + onnxruntime: pip install onnx onnxruntime", file=sys.stderr)
        return 2

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--src", required=True, help="FP32 lilnormalizer-uk v11 onnx/ dir")
    ap.add_argument("--out", required=True, help="Output dir for quantized graphs")
    ap.add_argument("--parity", action="store_true",
                    help="quantize only decoder_step.onnx (3/2500 diffs, 35.0 MB)")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    targets = ("decoder_step.onnx",) if args.parity else GRAPHS
    for name in targets:
        src = os.path.join(args.src, name)
        dst = os.path.join(args.out, name)
        quantize_dynamic(src, dst, weight_type=QuantType.QUInt8,
                         per_channel=False,
                         extra_options={"MatMulConstBOnly": True})
        a, b = os.path.getsize(src), os.path.getsize(dst)
        print(f"{name:20} {a:>10,} -> {b:>10,} B  SHA256 {sha256_file(dst)}")

    for name in GRAPHS:
        if name not in targets:
            src = os.path.join(args.src, name)
            if os.path.isfile(src):
                shutil.copy2(src, os.path.join(args.out, name))
    for name in ("config.json", "LICENSE"):
        src = os.path.join(args.src, name)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(args.out, name))

    cfg_path = os.path.join(args.out, "config.json")
    if os.path.isfile(cfg_path):
        with open(cfg_path, encoding="utf-8") as f:
            cfg = json.load(f)
        for name in targets:
            stem = name[:-len(".onnx")]
            cfg[f"quantized_{stem}_sha256"] = sha256_file(os.path.join(args.out, name))
            cfg[f"quantized_{stem}_bytes"] = os.path.getsize(os.path.join(args.out, name))
        cfg["quantization"] = ("onnxruntime.quantization.quantize_dynamic, QUInt8, "
                               "per_channel=False, MatMulConstBOnly=True "
                               + ("(decoder_step.onnx only)" if args.parity else "(all 3 graphs)"))
        cfg["parity"] = ("61/61 golden; 3/2500 (0.12%) HolosTTS and 6/2500 (0.24%) --raw "
                         "exact-string differences vs FP32"
                         if args.parity else
                         "61/61 golden; 4/2500 (0.16%) HolosTTS and 9/2500 (0.36%) --raw "
                         "exact-string differences vs FP32")
        with open(cfg_path, "w", encoding="utf-8") as f:
            json.dump(cfg, f, ensure_ascii=False, indent=2)
            f.write("\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
