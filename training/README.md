# Training: parameter-efficient adaptation workflow

This directory contains the training side of Slotfill. The runtime, the CLI,
the evaluation harness and the tests are C++ (`src/`, `apps/`, `tests/`).
Training is the one component where a small Python adapter is used, and this
document explains exactly why, and what stays out of Python.

## Why a Python adapter (and only for training)

LoRA/QLoRA training for decoder LLMs is built on PyTorch + `transformers` +
`peft`. There is no mature, maintained C++ path for backpropagation-based
fine-tuning of transformer language models; llama.cpp explicitly targets
inference, not training. Rather than reimplement an optimizer, attention
backward pass, and checkpoint format in C++ (a research project, and a
maintenance liability), Slotfill keeps the industry-standard training stack
behind a thin, reproducible adapter:

- `prepare_dataset.py` validates the dataset and renders training rows using
  the **same prompt template the C++ pipeline builds** (see
  `src/pipeline.cpp`, `ExtractionPipeline::buildMessages`). Training and
  inference prompts are byte-identical by construction.
- `train_lora.py` runs a parameter-efficient (LoRA) adaptation with a
  captured seed and configuration.
- `export_gguf.py` merges the adapter, converts the merged model to GGUF via
  llama.cpp's own `convert_hf_to_gguf.py`, and quantizes it with
  `llama-quantize` for inference through the C++ `OpenAICompatModel`.

Everything else — prompt construction, inference, parsing, validation,
confidence, evidence, evaluation metrics, persistence, CLI — is C++ and links
no Python.

## Files

| File | Purpose |
| --- | --- |
| `generate_dataset.py` | Reproducible synthetic dataset generator (seeded) |
| `prepare_dataset.py` | Dataset validation, split checks, SFT row rendering |
| `train_lora.py` | LoRA training run with config + seed capture |
| `export_gguf.py` | Merge adapter -> GGUF conversion -> quantization |
| `configs/lora_qwen05b.yaml` | Training configuration (single source of truth) |

## Reproducing the training run

```bash
python -m venv .venv && .venv/Scripts/pip install -r training/requirements.txt
# 1. regenerate or validate the dataset
python training/generate_dataset.py --count 260
# 2. validate + render SFT rows
python training/prepare_dataset.py --dataset data/dataset/v1 --out data/sft/v1
# 3. train (needs a CUDA GPU; see config for hardware notes)
python training/train_lora.py --config training/configs/lora_qwen05b.yaml
# 4. merge + convert + quantize
python training/export_gguf.py --config training/configs/lora_qwen05b.yaml --quant q8_0
```

Artifacts land under `models/` (git-ignored) and the training run record is
written next to the adapter checkpoint (`training_run.json`), including the
config hash, seed, loss curve, and base-model id.

## Policy

- Synthetic data only (see `data/dataset/v1/manifest.json`).
- A training run is only claimed if `train_lora.py` completed and its
  `training_run.json` exists with a final loss. No results in this repository
  are attributed to fine-tuning without a recorded run.
