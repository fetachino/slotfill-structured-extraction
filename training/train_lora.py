#!/usr/bin/env python
"""LoRA adaptation of a small instruct model for invoice slot filling.

Reads the YAML config (single source of truth), trains a LoRA adapter on the
prepared SFT rows, and writes a run record (training_run.json) next to the
checkpoint capturing config hash, seed, hyperparameters and the loss curve.
The run record is the evidence that an actual training run happened; the
repository's policy is to never claim fine-tuning without it.

Loss is computed only on the assistant target (the JSON extraction), not on
the prompt, so the adaptation learns to emit the record rather than to model
invoice text.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import sys
from pathlib import Path

import torch
import yaml
from datasets import Dataset
from peft import LoraConfig, get_peft_model
from transformers import (
    AutoModelForCausalLM,
    AutoTokenizer,
    Trainer,
    TrainerCallback,
    TrainingArguments,
)


def config_hash(cfg: dict) -> str:
    return hashlib.sha256(json.dumps(cfg, sort_keys=True).encode()).hexdigest()[:16]


class PadCollator:
    """Pads input_ids/attention_mask/labels; label pads are masked to -100."""

    def __init__(self, pad_token_id: int):
        self.pad_token_id = pad_token_id

    def __call__(self, features):
        maxlen = max(len(f["input_ids"]) for f in features)
        batch = {"input_ids": [], "attention_mask": [], "labels": []}
        for f in features:
            ids = list(f["input_ids"])
            labels = list(f["labels"])
            attn = list(f["attention_mask"])
            pad = maxlen - len(ids)
            batch["input_ids"].append(ids + [self.pad_token_id] * pad)
            batch["attention_mask"].append(attn + [0] * pad)
            batch["labels"].append(labels + [-100] * pad)
        return {k: torch.tensor(v) for k, v in batch.items()}


class CurveCallback(TrainerCallback):
    """Collects the loss curve from trainer logs for the run record."""

    def __init__(self, history: list):
        self.history = history

    def on_log(self, args, state, control, logs=None, **kwargs):
        if logs:
            keep = {k: v for k, v in logs.items()
                    if k in ("loss", "eval_loss", "learning_rate")}
            if keep:
                self.history.append({"step": state.global_step, **keep})


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="training/configs/lora_qwen05b.yaml")
    args = ap.parse_args()

    cfg = yaml.safe_load(Path(args.config).read_text())
    seed = cfg["training"]["seed"]
    random.seed(seed)
    torch.manual_seed(seed)

    dataset_dir = Path(cfg["dataset_dir"])
    train_rows = [json.loads(l) for l in (dataset_dir / f"{cfg['train_split']}.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    val_rows = [json.loads(l) for l in (dataset_dir / f"{cfg['val_split']}.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    print(f"train rows: {len(train_rows)}  val rows: {len(val_rows)}")

    tokenizer = AutoTokenizer.from_pretrained(cfg["base_model"])
    if tokenizer.pad_token is None:
        tokenizer.pad_token = tokenizer.eos_token
    model = AutoModelForCausalLM.from_pretrained(
        cfg["base_model"],
        torch_dtype=torch.bfloat16 if cfg["training"]["bf16"] else torch.float32,
        attn_implementation="sdpa",
    )

    lora_cfg = LoraConfig(
        r=cfg["lora"]["r"],
        lora_alpha=cfg["lora"]["alpha"],
        lora_dropout=cfg["lora"]["dropout"],
        target_modules=cfg["lora"]["target_modules"],
        task_type="CAUSAL_LM",
    )
    model = get_peft_model(model, lora_cfg)
    model.print_trainable_parameters()

    max_length = cfg["training"]["max_length"]

    def tokenize(r):
        full = tokenizer.apply_chat_template(
            r["messages"], tokenize=False, add_generation_prompt=False)
        prompt = tokenizer.apply_chat_template(
            r["messages"][:2], tokenize=False, add_generation_prompt=True)
        full_ids = tokenizer(full, add_special_tokens=False,
                             truncation=True, max_length=max_length)["input_ids"]
        prompt_ids = tokenizer(prompt, add_special_tokens=False)["input_ids"]
        plen = min(len(prompt_ids), len(full_ids))
        lab = [-100] * plen + list(full_ids[plen:])
        return {
            "input_ids": full_ids,
            "labels": lab,
            "attention_mask": [1] * len(full_ids),
        }

    train_ds = Dataset.from_list(train_rows).map(tokenize, batched=False,
                                                 remove_columns=["messages", "id"])
    val_ds = Dataset.from_list(val_rows).map(tokenize, batched=False,
                                             remove_columns=["messages", "id"])

    out_adapter = Path(cfg["output"]["adapter_dir"])
    out_adapter.mkdir(parents=True, exist_ok=True)
    run_record_path = Path(cfg["output"]["run_record"])

    # transformers 5.x removed warmup_ratio; convert the configured ratio to
    # warmup steps against the total optimizer steps.
    import math
    steps_per_epoch = math.ceil(
        len(train_ds) / (cfg["training"]["per_device_train_batch_size"] *
                         cfg["training"]["gradient_accumulation_steps"]))
    warmup_steps = int(steps_per_epoch * cfg["training"]["epochs"] *
                       cfg["training"]["warmup_ratio"])

    targs = TrainingArguments(
        output_dir=str(out_adapter / "trainer"),
        seed=seed,
        data_seed=seed,
        num_train_epochs=cfg["training"]["epochs"],
        learning_rate=cfg["training"]["learning_rate"],
        lr_scheduler_type=cfg["training"]["lr_scheduler"],
        warmup_steps=warmup_steps,
        per_device_train_batch_size=cfg["training"]["per_device_train_batch_size"],
        gradient_accumulation_steps=cfg["training"]["gradient_accumulation_steps"],
        bf16=cfg["training"]["bf16"],
        optim=cfg["training"]["optim"],
        logging_steps=cfg["training"]["logging_steps"],
        save_strategy=cfg["training"]["save_strategy"],
        eval_strategy=cfg["training"]["eval_strategy"],
        per_device_eval_batch_size=cfg["training"]["per_device_train_batch_size"],
        report_to=[],
        load_best_model_at_end=True,
        metric_for_best_model="eval_loss",
        # Liger kernels require Triton, which is not available on Windows;
        # use the standard PyTorch implementations.
        use_liger_kernel=False,
    )

    history: list = []
    trainer = Trainer(
        model=model,
        args=targs,
        train_dataset=train_ds,
        eval_dataset=val_ds,
        data_collator=PadCollator(tokenizer.pad_token_id),
        callbacks=[CurveCallback(history)],
    )

    result = trainer.train()
    trainer.save_model(str(out_adapter))
    tokenizer.save_pretrained(str(out_adapter))

    import peft
    import transformers
    run_record = {
        "base_model": cfg["base_model"],
        "config": cfg,
        "config_hash": config_hash(cfg),
        "seed": seed,
        "method": "LoRA (peft)",
        "lora": cfg["lora"],
        "train_rows": len(train_rows),
        "val_rows": len(val_rows),
        "epochs": cfg["training"]["epochs"],
        "final_train_loss": result.metrics.get("train_loss"),
        "loss_curve": history,
        "completed": True,
        "framework_versions": {
            "torch": torch.__version__,
            "transformers": transformers.__version__,
            "peft": peft.__version__,
        },
    }
    run_record_path.parent.mkdir(parents=True, exist_ok=True)
    run_record_path.write_text(json.dumps(run_record, indent=2) + "\n")
    print(json.dumps({k: run_record[k] for k in ("base_model", "config_hash", "seed", "final_train_loss")}, indent=2))
    print(f"run record written to {run_record_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
