# Training and adaptation

This document describes how Slotfill adapts a small open-weight model to
invoice slot filling and how the artifacts flow into inference. The runtime
and evaluation are C++; training is the one piece with a Python adapter
(rationale in `training/README.md`).

## The adaptation method

Parameter-efficient LoRA on top of `Qwen/Qwen2.5-0.5B-Instruct`:

- rank 16, alpha 32, dropout 0.05
- all attention projections (q, k, v, o) and MLP projections (gate, up, down)
- bf16, no QLoRA needed at this scale on a 16 GB GPU
- loss computed only on the assistant target (the JSON record), not the prompt
- config in `training/configs/lora_qwen05b.yaml` (single source of truth)

## Prompt/inference parity

Training rows and inference requests use the same prompt. The template is
implemented twice — once in C++ (`ExtractionPipeline::buildMessages`) and
once in Python (`training/prompt_template.py`) — and
`tests/test_prompt_parity.py` compares them byte-for-byte through the built
CLI. If either template changes without the other, this test fails.

## The run record

`train_lora.py` writes `training_run.json` next to the adapter checkpoint
with: base model id, full config, config hash, seed, row counts, the loss
curve, final train loss and framework versions. `export_gguf.py` refuses to
export a "fine-tuned" model without a completed run record. This is the
repository's anti-fabrication policy: no claim of fine-tuning without the
recorded run.

## Export path

1. `train_lora.py` → LoRA adapter (bf16, peft).
2. `export_gguf.py` → merge adapter into base weights, convert with
   llama.cpp's `convert_hf_to_gguf.py`, quantize with `llama-quantize`
   (q8_0 by default).
3. The baseline artifact (`export_baseline_gguf.py`) is the same base model
   through the same conversion and quantization with no adapter — so the
   evaluation comparison isolates the adaptation, not the pipeline.

## Serving

Run the exported GGUF with llama.cpp's server and point the C++ CLI at it:

```bash
third_party/llama.cpp/build/bin/llama-server \
  -m models/gguf/merged-qwen05b-invoice-v1-q8_0.gguf \
  --port 8080 -c 4096 --temp 0
./build/slotfill extract --input <doc-or-dir> \
  --model http://localhost:8080 --model-id merged-qwen05b-invoice-v1 \
  --run-id adapted-eval
```
