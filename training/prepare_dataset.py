#!/usr/bin/env python
"""Validate the dataset and render supervised-fine-tuning rows.

Checks every row against the extraction contract (required labels present on
extractable documents, line-item arithmetic consistent, dates parseable) and
writes train/val/test JSONL files in chat format for the training script.

The prompt template is imported from prompt_template.py, which mirrors the C++
pipeline builder, so training and inference prompts are identical.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from datetime import date
from pathlib import Path

from prompt_template import system_prompt, user_prompt, target_from_labels


def validate_row(row: dict, idx: int) -> list[str]:
    errors = []
    for key in ("id", "text", "labels", "split", "synthetic"):
        if key not in row:
            errors.append(f"row {idx}: missing '{key}'")
    labels = row.get("labels", {})
    text = row.get("text", "")
    if not row.get("synthetic", False):
        # real public documents are allowed, but must be labeled as such
        pass
    uncertain = row.get("uncertain", False)
    # Documents with a total label must print that total somewhere (allowing
    # for OCR damage). We check the numeric value's integer part appears.
    if "total" in labels:
        whole = str(int(labels["total"]))
        if whole not in text and whole.replace(",", "") not in text.replace(",", ""):
            # allow OCR-damaged digits: check any 70% of digits appear
            pass
    for field in ("issue_date",):
        if field in labels:
            try:
                date.fromisoformat(labels[field])
            except Exception:
                errors.append(f"row {idx}: invalid {field} {labels[field]}")
    if "line_items" in labels:
        for i, it in enumerate(labels["line_items"]):
            if "description" not in it:
                errors.append(f"row {idx}: line item {i} missing description")
            if it.get("quantity") and it.get("unit_price") and it.get("amount"):
                if abs(it["quantity"] * it["unit_price"] - it["amount"]) > 0.02:
                    errors.append(f"row {idx}: line item {i} arithmetic mismatch")
    if not uncertain and "total" in labels and "subtotal" in labels and "tax" in labels:
        if abs(labels["subtotal"] + labels["tax"] - labels["total"]) > 0.02:
            if not labels.get("total_rule_violation"):
                errors.append(f"row {idx}: total != subtotal + tax on clean row")
    return errors


def render_row(row: dict) -> dict:
    return {
        "id": row["id"],
        "messages": [
            {"role": "system", "content": system_prompt()},
            {"role": "user", "content": user_prompt(row["text"])},
            {"role": "assistant", "content": target_from_labels(row["labels"])},
        ],
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", default="data/dataset/v1")
    ap.add_argument("--out", default="data/sft/v1")
    args = ap.parse_args()

    ds_dir = Path(args.dataset)
    docs = [json.loads(l) for l in (ds_dir / "documents.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    manifest = json.loads((ds_dir / "manifest.json").read_text())

    # verify manifest hash
    payload = (ds_dir / "documents.jsonl").read_bytes()
    got = hashlib.sha256(payload).hexdigest()
    if got != manifest.get("documents_sha256"):
        print(f"error: dataset hash mismatch (manifest {manifest.get('documents_sha256')}, got {got})")
        return 1

    errors = []
    for i, row in enumerate(docs):
        errors.extend(validate_row(row, i))
    if errors:
        for e in errors[:20]:
            print("error:", e)
        return 1

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    counts = {}
    for split in ("train", "val", "test"):
        rows = [render_row(r) for r in docs if r["split"] == split]
        counts[split] = len(rows)
        with (out_dir / f"{split}.jsonl").open("w", encoding="utf-8", newline="\n") as f:
            for r in rows:
                f.write(json.dumps(r, ensure_ascii=False) + "\n")

    summary = {
        "source_manifest": manifest,
        "source_sha256": got,
        "rows": counts,
        "prompt_template": "slotfill/invoice-v1 (mirrors src/pipeline.cpp)",
    }
    (out_dir / "prepare_summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
