#!/usr/bin/env python
"""Generate the versioned synthetic invoice extraction dataset (v1).

Every document in this dataset is synthetic: vendors, tax IDs, addresses and
amounts are generated, never sampled from real invoices. This keeps the
repository free of personal or confidential data while still exercising the
variation that matters for extraction: layouts, missing fields, totals,
dates, vendor names, line items, tax, currencies, and OCR noise.

Output (data/dataset/v1/):
  documents.jsonl  one row per document:
    {"id", "text", "labels": {...}, "synthetic": true, "uncertain": bool,
     "split": "train|val|test", "variant": "<layout>", "seed": n}
  manifest.json    counts, seed, generator version, sha256 of documents.jsonl

Usage:
  python training/generate_dataset.py [--out data/dataset/v1] [--count 260] [--seed 20260207]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import sys
from datetime import date, timedelta
from pathlib import Path

GENERATOR_VERSION = "1.0.0"

VENDORS = [
    ("Northwind Components", "US-EIN-04-2109845"),
    ("Delta Fabrication Group", "US-EIN-04-2237188"),
    ("Acme Industrial Supply", "US-EIN-04-2304567"),
    ("Vertex Materials Co", "US-EIN-04-2412765"),
    ("Pinnacle Office Systems", "US-EIN-04-2528134"),
    ("Cobalt Machine Works", "US-EIN-04-2639721"),
    ("Summit Software Labs", "US-EIN-04-2741685"),
    ("Granite Logistics LLC", "US-EIN-04-2857196"),
    ("Horizon Analytics Inc", "US-EIN-04-2963847"),
    ("Atlas Packaging Corp", "US-EIN-04-3074918"),
    ("Meridian Tools Ltd", "GB-VAT-GB-789456123"),
    ("Thornfield Electrical Ltd", "GB-VAT-GB-812345678"),
    ("Bright Water Services Ltd", "GB-VAT-GB-923456789"),
]

CURRENCIES = [
    ("USD", "$", 1.0),
    ("EUR", "EUR ", 1.0),
    ("GBP", "GBP ", 1.0),
]

ITEM_NOUNS = [
    "Steel bracket set", "Hex bolts M8 (box of 100)", "Router bit 12mm",
    "Industrial hose 10m", "Circuit breaker 32A", "LED panel light 60cm",
    "Precision shaft 20mm", "Filter cartridge", "Cable gland pack",
    "Hydraulic fitting", "Bearing assembly", "Control valve 1/2in",
    "Terminal block strip", "Air compressor filter", "Gear motor 250W",
    "Insulation tape roll", "Steel conduit 2m", "Pressure gauge 0-10bar",
    "Safety gloves (pair)", "Diagnostic tool kit",
]

PAYMENT_TERMS = ["Net 30", "Net 15", "Net 45", "Net 60", "Due on receipt", "Net 10"]

PO_PREFIXES = ["PO-2024-", "SO-", "WO-"]


def money(value: float) -> float:
    return round(value, 2)


def fmt_amount(value: float, symbol: str, style: str) -> str:
    """Print an amount in one of several invoice styles."""
    if style == "us":
        return f"{symbol}{value:,.2f}"
    if style == "eu":
        return f"{value:,.2f}".replace(",", " ").replace(".", ",") + f" {symbol.strip()}"
    if style == "plain":
        return f"{value:.2f}"
    return f"{symbol}{value:,.2f}"


def fmt_date(d: date, style: str) -> str:
    if style == "iso":
        return d.isoformat()
    if style == "us":
        return f"{d.month:02d}/{d.day:02d}/{d.year}"
    if style == "eu":
        return f"{d.day:02d}.{d.month:02d}.{d.year}"
    if style == "long":
        return d.strftime("%B %d, %Y")
    if style == "long_uk":
        return d.strftime("%d %B %Y")
    return d.isoformat()


def maybe_ocr(text: str, rng: random.Random) -> str:
    """Inject light OCR damage: confusable glyphs, split lines, stray marks."""
    out = []
    for ch in text:
        r = rng.random()
        if ch.isdigit() and r < 0.006 and ch in "0158":
            out.append(rng.choice({"0": ["O"], "1": ["l"], "5": ["S"], "8": ["B"]}[ch]))
        elif ch == "l" and r < 0.003:
            out.append("I")
        else:
            out.append(ch)
    s = "".join(out)
    if rng.random() < 0.5:
        # stray separator noise, like scanner artifacts
        s = s.replace("\n\n", "\n|\n", 1)
    return s


def build_document(rng: random.Random, index: int) -> tuple[str, dict, dict]:
    """Returns (text, labels, meta)."""
    vendor, tax_id = rng.choice(VENDORS)
    symbol, _, _ = rng.choice(CURRENCIES)
    cur_code = {v[0]: v[0] for v in CURRENCIES}
    currency = rng.choice([c[0] for c in CURRENCIES])
    symbol = dict((c[0], c[1]) for c in CURRENCIES)[currency]

    inv_no = f"INV-{rng.randint(1000, 9999)}-{index}"
    issue = date(2024, 1, 1) + timedelta(days=rng.randint(0, 340))
    due = issue + timedelta(days=rng.choice([0, 7, 15, 30, 45, 60]))
    style = rng.choice(["us", "plain", "iso"])
    date_style = rng.choice(["iso", "us", "eu", "long", "long_uk"])
    terms = rng.choice(PAYMENT_TERMS)

    n_items = rng.randint(1, 8)
    items = []
    for i in range(n_items):
        qty = rng.choice([1, 2, 3, 4, 5, 6, 10, 12, 24, 0.5])
        unit = money(rng.uniform(3.0, 250.0))
        amount = money(qty * unit)
        items.append({
            "description": f"{rng.choice(ITEM_NOUNS)} #{100 + i}",
            "quantity": qty,
            "unit_price": unit,
            "amount": amount,
        })
    subtotal = money(sum(i["amount"] for i in items))
    tax_rate = rng.choice([0.0, 0.05, 0.0625, 0.08, 0.08, 0.08, 0.2])
    tax = money(subtotal * tax_rate)
    total = money(subtotal + tax)

    po = rng.choice(PO_PREFIXES) + str(rng.randint(10000, 99999)) if rng.random() < 0.55 else None

    # Field dropout makes the dataset representative of real business docs.
    drop = set()
    if rng.random() < 0.25: drop.add("tax")          # tax-exempt / not shown
    if rng.random() < 0.30: drop.add("due_date")
    if rng.random() < 0.35: drop.add("subtotal")
    if rng.random() < 0.45: drop.add("payment_terms")
    if po is None: drop.add("po_number")

    labels = {
        "invoice_id": inv_no,
        "issue_date": issue.isoformat(),
        "vendor_name": vendor,
        "vendor_tax_id": tax_id,
        "currency": currency,
        "total": total,
        "line_items": items,
    }
    if "due_date" not in drop: labels["due_date"] = due.isoformat()
    if "subtotal" not in drop: labels["subtotal"] = subtotal
    if "tax" not in drop: labels["tax"] = tax
    if "payment_terms" not in drop: labels["payment_terms"] = terms
    if po is not None: labels["po_number"] = po
    labels = {k: v for k, v in labels.items() if v is not None}

    variant = rng.choice(["classic", "terse", "table", "email"])
    text = render(variant, labels, items, symbol, style, date_style,
                  "tax" not in drop, po, vendor, tax_id, currency, rng)

    # ~18% of documents are deliberately "uncertain": a field the model must
    # not silently invent (OCR-damaged amounts, or a document with no total).
    uncertain = False
    roll = rng.random()
    if roll < 0.09:
        # Damage the total line with OCR confusions.
        text = text.replace(fmt_amount(total, symbol, style), ocr_total(total, symbol, style, rng))
        uncertain = True
    elif roll < 0.13:
        # No total on the document at all.
        text = remove_total(text, symbol, style, total)
        labels.pop("total", None)
        uncertain = True
    elif roll < 0.18:
        # Total inconsistent with subtotal+tax (a business-rule violation).
        bad_total = money(total + rng.choice([1.0, 5.0, 10.0, 100.0]))
        text = text.replace(fmt_amount(total, symbol, style),
                            fmt_amount(bad_total, symbol, style), 1)
        labels["total"] = bad_total
        labels["total_rule_violation"] = True
        uncertain = True

    if rng.random() < 0.35:
        text = maybe_ocr(text, rng)

    meta = {"variant": variant, "seed": rng.randrange(10**9)}
    return text, labels, meta, uncertain


def render(variant, labels, items, symbol, style, date_style, has_tax, po, vendor,
           tax_id, currency, rng) -> str:
    issue = date.fromisoformat(labels["issue_date"])
    due = date.fromisoformat(labels["due_date"]) if "due_date" in labels else None
    lines = []

    if variant == "classic":
        lines += [vendor, "=" * max(10, len(vendor)),
                  f"INVOICE {labels['invoice_id']}",
                  f"Invoice Date: {fmt_date(issue, date_style)}"]
        if due: lines.append(f"Due Date: {fmt_date(due, date_style)}")
        lines.append(f"Vendor Tax ID: {tax_id}")
        if labels.get("po_number"): lines.append(f"PO Number: {labels['po_number']}")
        lines += ["", "DESCRIPTION            QTY   UNIT PRICE     AMOUNT"]
        for it in items:
            lines.append(f"{it['description']:<22} {it['quantity']:>5} "
                         f"{fmt_amount(it['unit_price'], symbol, style):>14} "
                         f"{fmt_amount(it['amount'], symbol, style):>14}")
        lines.append("")
        if "subtotal" in labels: lines.append(f"Subtotal: {fmt_amount(labels['subtotal'], symbol, style)}")
        if has_tax: lines.append(f"Tax: {fmt_amount(labels['tax'], symbol, style)}")
        lines.append(f"Total: {fmt_amount(labels['total'], symbol, style)}")
        if labels.get("payment_terms"): lines.append(f"Payment Terms: {labels['payment_terms']}")

    elif variant == "terse":
        lines += [f"{vendor} - Invoice {labels['invoice_id']}"]
        lines.append(f"Date {fmt_date(issue, date_style)}")
        if due: lines.append(f"Due {fmt_date(due, date_style)}")
        if labels.get("po_number"): lines.append(f"Ref {labels['po_number']}")
        for it in items:
            lines.append(f"- {it['description']} x{it['quantity']} @ "
                         f"{fmt_amount(it['unit_price'], symbol, style)} = {fmt_amount(it['amount'], symbol, style)}")
        if "subtotal" in labels: lines.append(f"Subtotal {fmt_amount(labels['subtotal'], symbol, style)}")
        if has_tax: lines.append(f"Tax {fmt_amount(labels['tax'], symbol, style)}")
        lines.append(f"Total due {fmt_amount(labels['total'], symbol, style)}")
        if labels.get("payment_terms"): lines.append(f"Terms {labels['payment_terms']}")
        lines.append(f"Tax ID {tax_id}")

    elif variant == "table":
        lines += [f"VENDOR: {vendor}", f"TAX ID: {tax_id}",
                  f"INVOICE #: {labels['invoice_id']}",
                  f"ISSUED: {fmt_date(issue, date_style)}"]
        if due: lines.append(f"DUE: {fmt_date(due, date_style)}")
        if labels.get("po_number"): lines.append(f"PO: {labels['po_number']}")
        lines += ["-" * 64, "DESCRIPTION | QTY | UNIT | AMOUNT", "-" * 64]
        for it in items:
            lines.append(f"{it['description']} | {it['quantity']} | "
                         f"{fmt_amount(it['unit_price'], symbol, style)} | {fmt_amount(it['amount'], symbol, style)}")
        lines += ["-" * 64]
        if "subtotal" in labels: lines.append(f"SUBTOTAL {fmt_amount(labels['subtotal'], symbol, style)}")
        if has_tax: lines.append(f"VAT {fmt_amount(labels['tax'], symbol, style)}")
        lines.append(f"TOTAL {fmt_amount(labels['total'], symbol, style)}")
        if labels.get("payment_terms"): lines.append(f"TERMS {labels['payment_terms']}")

    else:  # email
        lines += ["From: billing@" + vendor.split()[0].lower() + ".example.com",
                  "Subject: Invoice " + labels['invoice_id'],
                  "",
                  f"Hello,",
                  f"Please find our invoice {labels['invoice_id']} dated "
                  f"{fmt_date(issue, date_style)} for services and parts."]
        if due: lines.append(f"Payment is due by {fmt_date(due, date_style)}.")
        if labels.get("po_number"): lines.append(f"Your PO reference: {labels['po_number']}.")
        lines.append("")
        for it in items:
            lines.append(f"* {it['description']}: {it['quantity']} x "
                         f"{fmt_amount(it['unit_price'], symbol, style)} = {fmt_amount(it['amount'], symbol, style)}")
        lines.append("")
        if "subtotal" in labels: lines.append(f"Subtotal: {fmt_amount(labels['subtotal'], symbol, style)}")
        if has_tax: lines.append(f"Tax: {fmt_amount(labels['tax'], symbol, style)}")
        lines.append(f"Amount due: {fmt_amount(labels['total'], symbol, style)}")
        if labels.get("payment_terms"): lines.append(f"Terms: {labels['payment_terms']}.")
        lines.append(f"Our VAT/EIN: {tax_id}")
        lines += ["", "Regards,", f"Accounts Team, {vendor}"]
    if style == "plain":
        # Plain-style amounts carry no currency marker; state it once like a
        # real invoice footer so every label is derivable from the document.
        lines.append(f"All amounts in {currency}.")
    return "\n".join(lines) + "\n"


def ocr_total(total, symbol, style, rng) -> str:
    s = fmt_amount(total, symbol, style)
    # confuse two digits with OCR-lookalikes
    digits = [i for i, c in enumerate(s) if c.isdigit()]
    for i in rng.sample(digits, min(2, len(digits))):
        c = s[i]
        s = s[:i] + {"0": "O", "1": "l", "5": "S", "8": "B", "3": "E"}.get(c, c) + s[i + 1:]
    return s


def remove_total(text, symbol, style, total):
    """Delete every occurrence of the total amount with its label line."""
    out = []
    target = fmt_amount(total, symbol, style)
    for line in text.splitlines():
        if target in line and any(k in line.upper() for k in ("TOTAL", "AMOUNT DUE", "TOTAL DUE")):
            continue
        out.append(line)
    return "\n".join(out) + ("\n" if text.endswith("\n") else "")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="data/dataset/v1")
    ap.add_argument("--count", type=int, default=260)
    ap.add_argument("--seed", type=int, default=20260207)
    args = ap.parse_args()

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    rng = random.Random(args.seed)
    rows = []
    for i in range(args.count):
        text, labels, meta, uncertain = build_document(rng, i)
        rows.append({
            "id": f"syn-{i:04d}",
            "text": text,
            "labels": labels,
            "synthetic": True,
            "uncertain": uncertain,
            "split": "train" if i % 10 < 7 else ("val" if i % 10 < 8 else "test"),
            "variant": meta["variant"],
            "seed": meta["seed"],
        })

    docs_path = out_dir / "documents.jsonl"
    with docs_path.open("w", encoding="utf-8", newline="\n") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    payload = docs_path.read_bytes()
    counts = {"train": 0, "val": 0, "test": 0}
    uncertain = 0
    for r in rows:
        counts[r["split"]] += 1
        if r["uncertain"]:
            uncertain += 1

    manifest = {
        "dataset": "slotfill-synthetic-invoices",
        "version": "v1",
        "generator_version": GENERATOR_VERSION,
        "seed": args.seed,
        "count": len(rows),
        "splits": counts,
        "uncertain_documents": uncertain,
        "all_synthetic": True,
        "documents_sha256": hashlib.sha256(payload).hexdigest(),
        "license_note": (
            "All documents are synthetically generated; vendor names, tax IDs, "
            "addresses and amounts are invented. No personal or confidential "
            "invoice data is included."
        ),
    }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                           encoding="utf-8")
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
