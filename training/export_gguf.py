#!/usr/bin/env python
"""Merge the LoRA adapter and export a GGUF model for llama.cpp inference.

Steps:
 1. Load base + adapter, merge weights, save the merged HF model.
 2. Convert the merged model to GGUF using llama.cpp's convert_hf_to_gguf.py.
 3. Quantize with llama-quantize (default q8_0; q4_k_m also supported).

The llama.cpp repository location can be passed with --llama-cpp or the
LLAMA_CPP_DIR environment variable (default ../third_party/llama.cpp relative
to the repository root).
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

import torch
import yaml
from peft import PeftModel
from transformers import AutoModelForCausalLM, AutoTokenizer


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="training/configs/lora_qwen05b.yaml")
    ap.add_argument("--quant", default="q8_0", choices=["q8_0", "q4_k_m", "f16"])
    ap.add_argument("--llama-cpp", default=os.environ.get("LLAMA_CPP_DIR", "../third_party/llama.cpp"))
    args = ap.parse_args()

    cfg = yaml.safe_load(Path(args.config).read_text())
    adapter_dir = Path(cfg["output"]["adapter_dir"])
    merged_dir = Path(cfg["output"]["merged_dir"])
    gguf_dir = Path(cfg["output"]["gguf_dir"])
    llama_dir = Path(args.llama_cpp).resolve()
    run_record_path = Path(cfg["output"]["run_record"])

    if not (adapter_dir / "adapter_config.json").exists():
        print(f"error: adapter not found at {adapter_dir} (run train_lora.py first)")
        return 1
    run_record = json.loads(run_record_path.read_text()) if run_record_path.exists() else None
    if not run_record or not run_record.get("completed"):
        print("error: no completed training run record; refusing to export as fine-tuned")
        return 1

    # --- 1. merge ---
    if not (merged_dir / "config.json").exists():
        print("merging adapter into base model ...")
        model = AutoModelForCausalLM.from_pretrained(cfg["base_model"], torch_dtype=torch.float32)
        model = PeftModel.from_pretrained(model, str(adapter_dir))
        model = model.merge_and_unload()
        merged_dir.mkdir(parents=True, exist_ok=True)
        model.save_pretrained(str(merged_dir))
        tok = AutoTokenizer.from_pretrained(cfg["base_model"])
        tok.save_pretrained(str(merged_dir))
        print(f"merged model saved to {merged_dir}")
    else:
        print(f"merged model already present at {merged_dir}")

    # --- 2. convert to GGUF (f16) ---
    convert_script = llama_dir / "convert_hf_to_gguf.py"
    if not convert_script.exists():
        print(f"error: {convert_script} not found (clone llama.cpp)")
        return 1
    gguf_dir.mkdir(parents=True, exist_ok=True)
    f16_path = gguf_dir / f"{merged_dir.name}-f16.gguf"
    if not f16_path.exists():
        cmd = [sys.executable, str(convert_script), str(merged_dir), "--outfile", str(f16_path), "--outtype", "f16"]
        print("running:", " ".join(cmd))
        subprocess.run(cmd, check=True)

    # --- 3. quantize ---
    quantize_bin = llama_dir / "build" / "bin" / "llama-quantize.exe"
    if not quantize_bin.exists():
        quantize_bin = llama_dir / "build" / "llama-quantize.exe"
    final_path = gguf_dir / f"{merged_dir.name}-{args.quant}.gguf"
    if args.quant == "f16":
        final_path = f16_path
    elif not final_path.exists():
        if not quantize_bin.exists():
            print(f"error: llama-quantize not built (build llama.cpp)")
            return 1
        subprocess.run([str(quantize_bin), str(f16_path), str(final_path), args.quant], check=True)

    meta = {
        "base_model": cfg["base_model"],
        "adapter": str(adapter_dir),
        "config_hash": run_record["config_hash"],
        "training_run_record": str(run_record_path),
        "gguf": str(final_path),
        "quantization": args.quant,
    }
    (gguf_dir / f"{merged_dir.name}-{args.quant}.meta.json").write_text(json.dumps(meta, indent=2) + "\n")
    print(json.dumps(meta, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
