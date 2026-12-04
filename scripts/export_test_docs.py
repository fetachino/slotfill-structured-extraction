#!/usr/bin/env python
"""Export dataset test-split documents as individual text files for the C++
extract pipeline (the CLI reads one document per file).

Usage: python scripts/export_test_docs.py [--dataset data/dataset/v1]
       [--out data/eval/test_docs]
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", default="data/dataset/v1")
    ap.add_argument("--out", default="data/eval/test_docs")
    ap.add_argument("--split", default="test")
    args = ap.parse_args()

    rows = [json.loads(l)
            for l in (Path(args.dataset) / "documents.jsonl").read_text(encoding="utf-8").splitlines()
            if l.strip()]
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    n = 0
    for r in rows:
        if r.get("split") != args.split:
            continue
        (out_dir / f"{r['id']}.txt").write_text(r["text"], encoding="utf-8", newline="\n")
        n += 1
    print(f"wrote {n} {args.split} documents to {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
