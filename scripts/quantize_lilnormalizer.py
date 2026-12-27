#!/usr/bin/env python3
"""Reproduce the INT8 derivative of lilnormalizer-uk v10 ONNX graphs.

By default only `decoder_step.onnx` is quantized — this variant has 100%
exact-string parity with FP32 (61/61 golden, 0/4012 on adversarial + test corpus)
and reduces the 3-graph bundle from 52.15 MB to 34.81 MB.

Usage:
  pip install onnx onnxruntime
  python3 scripts/quantize_lilnormalizer.py --src /path/to/lilnormalizer-uk \
      --out /path/to/out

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
    ap.add_argument("--src", required=True, help="FP32 lilnormalizer-uk v10 dir")
    ap.add_argument("--out", required=True, help="Output dir for quantized graphs")
    ap.add_argument("--all", action="store_true",
                    help="Quantize all 3 graphs (smaller, but 0.15% text diffs)")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    targets = GRAPHS if args.all else ("decoder_step.onnx",)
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
        dec = os.path.join(args.out, "decoder_step.onnx")
        cfg["source_decoder_sha256"] = sha256_file(os.path.join(args.src, "decoder_step.onnx"))
        cfg["source_decoder_bytes"] = os.path.getsize(os.path.join(args.src, "decoder_step.onnx"))
        cfg["quantized_decoder_sha256"] = sha256_file(dec)
        cfg["quantized_decoder_bytes"] = os.path.getsize(dec)
        cfg["quantization"] = ("onnxruntime.quantization.quantize_dynamic, QUInt8, "
                               "per_channel=False, MatMulConstBOnly=True "
                               + ("(all 3 graphs)" if args.all else "(decoder_step.onnx only)"))
        with open(cfg_path, "w", encoding="utf-8") as f:
            json.dump(cfg, f, ensure_ascii=False, indent=2)
            f.write("\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
