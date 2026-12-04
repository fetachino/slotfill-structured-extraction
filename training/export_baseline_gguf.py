#!/usr/bin/env python
"""Convert the un-adapted base model to GGUF for the baseline evaluation.

This produces the baseline artifact: same base model, same quantization, no
LoRA merge. Keeping baseline and adapted artifacts symmetric (same base,
same quantization path) is what makes the comparison in eval/ meaningful.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

from huggingface_hub import snapshot_download


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-model", default="Qwen/Qwen2.5-0.5B-Instruct")
    ap.add_argument("--quant", default="q8_0")
    ap.add_argument("--out-dir", default="models/gguf")
    ap.add_argument("--llama-cpp", default=os.environ.get("LLAMA_CPP_DIR", "../third_party/llama.cpp"))
    args = ap.parse_args()

    llama_dir = Path(args.llama_cpp).resolve()
    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    local = snapshot_download(args.base_model)
    convert = llama_dir / "convert_hf_to_gguf.py"
    if not convert.exists():
        print(f"error: {convert} not found (clone llama.cpp)")
        return 1
    name = args.base_model.split("/")[-1].lower()
    f16 = out_dir / f"{name}-f16.gguf"
    if not f16.exists():
        cmd = [sys.executable, str(convert), local, "--outfile", str(f16), "--outtype", "f16"]
        print("running:", " ".join(cmd))
        subprocess.run(cmd, check=True)

    if args.quant != "f16":
        quantize = llama_dir / "build" / "bin" / "llama-quantize.exe"
        if not quantize.exists():
            quantize = llama_dir / "build" / "llama-quantize.exe"
        final = out_dir / f"{name}-{args.quant}.gguf"
        if not final.exists():
            subprocess.run([str(quantize), str(f16), str(final), args.quant], check=True)
    else:
        final = f16
    meta = {"base_model": args.base_model, "gguf": str(final), "quantization": args.quant,
            "adapted": False}
    (out_dir / f"{name}-{args.quant}.meta.json").write_text(json.dumps(meta, indent=2) + "\n")
    print(json.dumps(meta, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
