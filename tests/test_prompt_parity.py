#!/usr/bin/env python
"""Prompt parity test: the C++ pipeline prompt == the training prompt.

Runs `slotfill prompt` (built binary) on a dataset document and compares it
with the Python-rendered training messages byte for byte. Guards against the
two templates drifting apart, which would silently invalidate the adaptation.

Run from the repository root with the CLI built:
    python tests/test_prompt_parity.py
"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "training"))
from prompt_template import system_prompt, user_prompt  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "slotfill.exe"


def main() -> int:
    if not CLI.exists():
        print(f"error: {CLI} not found; build first (cmake --build build)")
        return 1
    docs = [
        (ROOT / "data" / "dataset" / "v1" / "documents.jsonl"),
    ]
    doc_path = docs[0]
    rows = [json.loads(l) for l in doc_path.read_text(encoding="utf-8").splitlines()[:5]]
    tmp = ROOT / "build" / "parity_doc.txt"
    ok = True
    for row in rows:
        tmp.write_text(row["text"], encoding="utf-8")
        out = subprocess.run(
            [str(CLI), "prompt", "--input", str(tmp)],
            capture_output=True, text=True, check=True, encoding="utf-8",
        ).stdout.strip()
        messages = json.loads(out)
        expected = [
            {"role": "system", "content": system_prompt()},
            {"role": "user", "content": user_prompt(row["text"])},
        ]
        if messages != expected:
            ok = False
            # show the first divergence
            for i, (a, b) in enumerate(zip(messages, expected)):
                if a != b:
                    ac, bc = a["content"], b["content"]
                    for j in range(min(len(ac), len(bc))):
                        if ac[j] != bc[j]:
                            print(f"divergence in message {i} at char {j}:")
                            print("  cpp:  ", repr(ac[max(0, j - 40):j + 40]))
                            print("  py:   ", repr(bc[max(0, j - 40):j + 40]))
                            break
                    else:
                        print(f"message {i} differs in length: cpp={len(ac)} py={len(bc)}")
            break
    print("PASS: training and inference prompts are byte-identical" if ok
          else "FAIL: prompts differ")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
