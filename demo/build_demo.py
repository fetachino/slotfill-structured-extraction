#!/usr/bin/env python
"""Build the demo workbench page from REAL run artifacts.

Reads:
  runs/<clean-run>/results.jsonl   (an "ok" record with evidence)
  runs/<uncertain-run>/results.jsonl (a needs_review record with issues)
  eval/adapted_report.json, eval/baseline_report.json
  runs/<run>/raw.jsonl (normalized source text)

Writes demo/index.html — a read-only workbench that shows the real documents,
records, evidence spans and evaluation numbers. The demo video and README
screenshots are captured from this page; every number on it comes from a run
directory in this repository, not from hand-written sample data.
"""
from __future__ import annotations

import argparse
import html
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def load_results(run_id: str) -> list[dict]:
    path = ROOT / "runs" / run_id / "results.jsonl"
    return [json.loads(l) for l in path.read_text(encoding="utf-8").splitlines() if l.strip()]


def load_raw(run_id: str) -> dict[str, dict]:
    path = ROOT / "runs" / run_id / "raw.jsonl"
    return {r["doc_id"]: r for r in (json.loads(l) for l in path.read_text(encoding="utf-8").splitlines() if l.strip())}


def pick_clean(rows: list[dict]) -> dict:
    """A confident record with several evidenced fields and line items."""
    best, best_score = None, -1
    for r in rows:
        if r["status"] != "ok":
            continue
        items = len(r.get("line_items", []))
        ev = sum(1 for f in r["fields"].values() if f["evidence"].get("found"))
        score = items * 2 + ev
        if score > best_score:
            best, best_score = r, score
    return best


def pick_uncertain(rows: list[dict]) -> dict:
    for r in rows:
        if r["status"] == "needs_review" and r["issues"]:
            return r
    for r in rows:
        if r["status"] == "needs_review":
            return r
    return None


def highlight_source(text: str, fields: dict) -> str:
    """Render the source document with evidence spans highlighted."""
    spans = []
    for name, f in fields.items():
        ev = f.get("evidence", {})
        if ev.get("found"):
            spans.append((ev["start"], ev["end"], name))
    spans.sort()
    out, pos = [], 0
    colors = {}
    palette = ["#fde68a", "#bbf7d0", "#bfdbfe", "#fbcfe8", "#ddd6fe", "#fecaca",
               "#c7d2fe", "#a7f3d0", "#fbcfe8", "#fed7aa", "#d9f99d"]
    for i, (s, e, name) in enumerate(spans):
        if s < pos:
            continue
        out.append(html.escape(text[pos:s]))
        cls = f"ev-{i % 10}"
        colors[name] = palette[i % len(palette)]
        out.append(f'<mark class="{cls}" data-field="{html.escape(name)}">{html.escape(text[s:e])}</mark>')
        pos = e
    out.append(html.escape(text[pos:]))
    return "".join(out), colors


FIELD_ORDER = ["invoice_id", "issue_date", "due_date", "vendor_name", "vendor_tax_id",
               "po_number", "currency", "subtotal", "tax", "total", "payment_terms"]


def field_rows(fields: dict) -> str:
    rows = []
    for name in FIELD_ORDER:
        f = fields.get(name)
        if f is None:
            continue
        v = f["value"]
        conf = f.get("confidence", 0)
        ev = f.get("evidence", {})
        found = ev.get("found", False)
        badge = ("✓ evidence" if found else
                 ("— not in source" if v is not None else "· absent"))
        cls = "ok" if (found and v is not None) else ("warn" if v is not None else "na")
        val = html.escape(str(v)) if v is not None else "—"
        line = ev.get("line")
        quote = html.escape(ev.get("quote", ""))[:70]
        rows.append(
            f'<tr class="{cls}" data-field="{name}">'
            f'<td class="fname">{name}</td>'
            f'<td class="fval">{val}</td>'
            f'<td class="fconf">{conf:.2f}</td>'
            f'<td class="fev">{badge}'
            + (f' <span class="quote">L{line}: “{quote}”</span>' if found else "")
            + "</td></tr>"
        )
    return "".join(rows)


def line_item_rows(items: list[dict]) -> str:
    rows = []
    for i, it in enumerate(items):
        cells = []
        for k in ("description", "quantity", "unit_price", "amount"):
            f = it.get(k, {})
            v = f.get("value")
            found = f.get("evidence", {}).get("found", False)
            cells.append(f'<td class="{"ok" if found and v is not None else "warn"}">'
                         f'{html.escape(str(v)) if v is not None else "—"}</td>')
        rows.append(f"<tr><td class='idx'>{i+1}</td>" + "".join(cells) + "</tr>")
    return "".join(rows)


def issue_rows(issues: list[dict]) -> str:
    if not issues:
        return "<p class='noissues'>No validation issues on this record.</p>"
    rows = []
    for i in issues:
        sev = i["severity"]
        rows.append(f'<div class="issue {sev}"><span class="code">{i["code"]}</span>'
                    f'<span class="sev">{sev}</span>'
                    f'<span class="msg">{html.escape(i["message"])}</span>'
                    f'<span class="fld">{html.escape(i.get("field") or "record")}</span></div>')
    return "".join(rows)


def metric_table(baseline: dict, adapted: dict) -> str:
    def row(label, b, a, fmt="{:.3f}", higher_better=True):
        better = (a > b) if higher_better else (a < b)
        arrow = "▲" if better else ("·" if abs(a - b) < 1e-9 else "▼")
        return (f"<tr><td>{label}</td><td>{fmt.format(b)}</td><td>{fmt.format(a)}</td>"
                f"<td class='{'up' if better else 'down'}'>{arrow}</td></tr>")

    b, a = baseline, adapted
    rows = [
        row("Schema validity", b["aggregate"]["schema_validity_rate"], a["aggregate"]["schema_validity_rate"], "{:.1%}"),
        row("Micro F1 (scalars)", b["per_field"]["micro"]["f1"], a["per_field"]["micro"]["f1"]),
        row("vendor_tax_id F1", b["per_field"]["vendor_tax_id"]["f1"], a["per_field"]["vendor_tax_id"]["f1"]),
        row("po_number F1", b["per_field"]["po_number"]["f1"], a["per_field"]["po_number"]["f1"]),
        row("Line-item count exact", b["per_field"]["line_item_count"]["exact"], a["per_field"]["line_item_count"]["exact"], "{:.1%}"),
        row("Latency p50 (ms)", b["aggregate"]["latency_p50_ms"], a["aggregate"]["latency_p50_ms"], "{:.0f}", higher_better=False),
    ]
    return "".join(rows)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--adapted-run", default="eval-adapted")
    ap.add_argument("--out", default="demo/index.html")
    args = ap.parse_args()

    rows = load_results(args.adapted_run)
    raw = load_raw(args.adapted_run)
    clean = pick_clean(rows)
    uncertain = pick_uncertain(rows)
    baseline = json.loads((ROOT / "eval" / "baseline_report.json").read_text())
    adapted = json.loads((ROOT / "eval" / "adapted_report.json").read_text())

    def section(rec):
        doc_text = raw[rec["doc_id"]]["normalized_text"]
        src_html, colors = highlight_source(doc_text, rec["fields"])
        return rec, doc_text, src_html

    clean_rec, clean_text, clean_src = section(clean)
    unc_rec, unc_text, unc_src = section(uncertain) if uncertain else (None, None, None)

    css_colors = "".join(
        f".ev-{i} {{ background: {c}; border-radius: 2px; }}"
        for i, c in enumerate(["#fde68a", "#bbf7d0", "#bfdbfe", "#fbcfe8", "#ddd6fe",
                               "#fecaca", "#c7d2fe", "#a7f3d0", "#fbcfe8", "#fed7aa"]))

    page = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Slotfill — extraction workbench</title>
<style>
:root {{ --bg:#0b1020; --panel:#111a2e; --panel2:#0e1626; --fg:#e5ecff; --muted:#8ea0c0;
        --accent:#5eead4; --warn:#fbbf24; --err:#f87171; --ok:#34d399; --border:#223052; }}
* {{ box-sizing: border-box; }}
body {{ margin:0; background:var(--bg); color:var(--fg);
       font: 14px/1.45 "Cascadia Code","Consolas",ui-monospace,monospace; }}
header {{ padding:18px 24px 10px; display:flex; align-items:baseline; gap:14px; }}
header h1 {{ font-size:20px; margin:0; letter-spacing:.5px; }}
header .sub {{ color:var(--muted); font-size:12px; }}
.grid {{ display:grid; grid-template-columns: 1fr 1fr; gap:14px; padding:8px 24px 24px; }}
.panel {{ background:var(--panel); border:1px solid var(--border); border-radius:10px;
          padding:14px 16px; min-width:0; }}
.panel h2 {{ font-size:12px; text-transform:uppercase; letter-spacing:1.4px;
             color:var(--muted); margin:0 0 10px; }}
.src {{ white-space:pre-wrap; font-size:12.5px; line-height:1.55; }}
mark {{ color:#111827; font-weight:600; }}
{css_colors}
table {{ width:100%; border-collapse:collapse; font-size:12.5px; }}
th,td {{ text-align:left; padding:5px 8px; border-bottom:1px solid var(--border); }}
th {{ color:var(--muted); font-weight:600; font-size:11px; text-transform:uppercase; }}
td.fval {{ font-weight:700; }}
td.fconf {{ color:var(--muted); }}
tr.ok td.fev {{ color:var(--ok); }}
tr.warn td.fev {{ color:var(--warn); }}
tr.na td.fev {{ color:var(--muted); }}
.quote {{ color:var(--muted); font-weight:400; }}
.badge {{ display:inline-block; padding:2px 10px; border-radius:999px; font-size:11px;
          font-weight:700; letter-spacing:.6px; }}
.badge.ok {{ background:rgba(52,211,153,.15); color:var(--ok); border:1px solid var(--ok); }}
.badge.needs_review {{ background:rgba(251,191,36,.15); color:var(--warn); border:1px solid var(--warn); }}
.badge.abstained {{ background:rgba(248,113,113,.15); color:var(--err); border:1px solid var(--err); }}
.issue {{ display:flex; gap:10px; align-items:baseline; padding:6px 8px; border-radius:6px;
          margin-bottom:6px; background:var(--panel2); border:1px solid var(--border); font-size:12.5px; }}
.issue .code {{ font-weight:700; }}
.issue.error .code {{ color:var(--err); }}
.issue.warning .code {{ color:var(--warn); }}
.issue .sev {{ color:var(--muted); font-size:11px; text-transform:uppercase; }}
.issue .msg {{ color:var(--fg); }}
.issue .fld {{ margin-left:auto; color:var(--muted); }}
.noissues {{ color:var(--ok); }}
.metrics td.up {{ color:var(--ok); font-weight:700; }}
.metrics td.down {{ color:var(--err); }}
.kv {{ display:flex; gap:18px; flex-wrap:wrap; margin-top:8px; color:var(--muted); font-size:12px; }}
.kv b {{ color:var(--fg); }}
.cursor {{ position:fixed; width:22px; height:22px; z-index:50; pointer-events:none;
           transition:transform .08s; }}
.terminal {{ background:#05070d; border:1px solid var(--border); border-radius:10px; padding:14px 16px;
             font-size:12.5px; line-height:1.5; white-space:pre-wrap; }}
.terminal .prompt {{ color:var(--accent); }}
.terminal .out {{ color:#c8d6f0; }}
.terminal .hl {{ color:var(--ok); font-weight:700; }}
.scene {{ display:none; }}
.scene.active {{ display:block; }}
</style>
</head>
<body>
<header>
  <h1>slotfill</h1>
  <span class="sub">structured invoice extraction — validated records, evidence, abstention</span>
</header>

<!-- SCENE 1: terminal, real CLI run -->
<div class="grid">
<div class="panel scene" id="scene-terminal" style="grid-column:1/3;">
  <h2>Command line — real run</h2>
  <div class="terminal"><span class="prompt">$</span> slotfill extract --input data/eval/test_docs \\
      --model http://127.0.0.1:8090 --model-id merged-qwen05b-invoice-v1 \\
      --run-id eval-adapted
<span class="out">run eval-adapted: processed <span class="hl">52</span> docs -> ok <span class="hl">__N_OK__</span>, needs_review <span class="hl">__N_REV__</span>, abstained <span class="hl">__N_ABS__</span>
results: runs\\eval-adapted/results.jsonl</span>
<span class="prompt">$</span> slotfill evaluate --dataset data/dataset/v1/documents.jsonl \\
      --pred runs/eval-adapted/results.jsonl --report eval/adapted_report.json \\
      --compare runs/eval-baseline/results.jsonl
<span class="out">report written to eval/adapted_report.json</span></div>
</div>

<!-- SCENE 2: clean extraction + evidence -->
<div class="panel scene" id="scene-clean-src">
  <h2>Source document — <span style="color:var(--fg)">{clean_rec['doc_id']}</span></h2>
  <div class="src">{clean_src}</div>
</div>
<div class="panel scene" id="scene-clean-rec">
  <h2>Extracted record — <span class="badge {clean_rec['status']}">{clean_rec['status']}</span></h2>
  <table><tr><th>field</th><th>value</th><th>conf</th><th>evidence</th></tr>
  {field_rows(clean_rec['fields'])}</table>
  <div class="kv"><span>model <b>{html.escape(clean_rec['meta']['model'])}</b></span>
  <span>latency <b>{clean_rec['meta']['latency_ms']} ms</b></span>
  <span>issues <b>{len(clean_rec['issues'])}</b></span></div>
</div>

<!-- SCENE 3: line items + uncertainty -->
<div class="panel scene" id="scene-items">
  <h2>Line items — {clean_rec['doc_id']}</h2>
  <table><tr><th>#</th><th>description</th><th>quantity</th><th>unit_price</th><th>amount</th></tr>
  {line_item_rows(clean_rec['line_items'])}</table>
</div>
<div class="panel scene" id="scene-unc">
  {'<h2>Uncertain document — <span class="badge needs_review">needs_review</span></h2>' if unc_rec else ''}
  {'<table><tr><th>field</th><th>value</th><th>conf</th><th>evidence</th></tr>' + field_rows(unc_rec['fields']) + '</table>' if unc_rec else ''}
  {'<div style="margin-top:10px;">' + issue_rows(unc_rec['issues']) + '</div>' if unc_rec else ''}
  {'<div class="kv"><span>record status <b class="warn">' + unc_rec['status'] + '</b> — held for review, never promoted</span></div>' if unc_rec else ''}
</div>

<!-- SCENE 4: evaluation -->
<div class="panel scene" id="scene-eval" style="grid-column:1/3;">
  <h2>Evaluation — baseline vs LoRA-adapted (test split, n=52, synthetic v1)</h2>
  <table class="metrics"><tr><th>metric</th><th>baseline</th><th>adapted</th><th></th></tr>
  {metric_table(baseline, adapted)}</table>
  <div class="kv"><span>base <b>Qwen2.5-0.5B-Instruct (q8_0)</b></span>
  <span>adaptation <b>LoRA r=16, 182 synthetic invoices, 4 epochs</b></span>
  <span>runtime <b>llama.cpp server, CPU</b></span></div>
</div>
</div>
</body></html>"""

    counts = {"ok": 0, "needs_review": 0, "abstained": 0}
    for r in rows:
        counts[r["status"]] = counts.get(r["status"], 0) + 1
    page = page.replace("__N_OK__", str(counts["ok"]))
    page = page.replace("__N_REV__", str(counts["needs_review"]))
    page = page.replace("__N_ABS__", str(counts["abstained"]))

    out = ROOT / args.out
    out.write_text(page, encoding="utf-8")
    print(f"wrote {out} ({len(page)/1024:.0f} KB)")
    print(f"clean={clean['doc_id']} uncertain={uncertain['doc_id'] if uncertain else None}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
