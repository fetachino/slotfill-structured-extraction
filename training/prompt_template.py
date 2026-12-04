#!/usr/bin/env python
"""Prompt template shared by training and export.

This is a byte-level mirror of the C++ prompt builder in
`src/pipeline.cpp :: ExtractionPipeline::buildMessages`. Training rows and
inference requests must use the same prompt, so this module renders the
template from the same invoice schema contract. A parity test compares the
output against the C++ builder (tests/test_prompt_parity.py).
"""
from __future__ import annotations

import json

SCALAR_FIELDS = [
    # (name, type_text, required, description)
    ("invoice_id", "string", True, "Unique invoice identifier as printed on the document"),
    ("issue_date", "date in YYYY-MM-DD format", True, "Date the invoice was issued (YYYY-MM-DD)"),
    ("due_date", "date in YYYY-MM-DD format", False, "Payment due date (YYYY-MM-DD), omit if absent"),
    ("vendor_name", "string", True, "Legal name of the vendor who issued the invoice"),
    ("vendor_tax_id", "string", False, "Vendor tax / VAT / EIN identifier, omit if absent"),
    ("po_number", "string", False, "Purchase order reference, omit if absent"),
    ("currency", "string", True, "ISO 4217 currency code of the amounts, e.g. USD, EUR, GBP"),
    ("subtotal", "number in major currency units", False, "Sum before tax in major units, omit if absent"),
    ("tax", "number in major currency units", False, "Tax or VAT amount in major units, omit if absent"),
    ("total", "number in major currency units", True, "Final amount due in major units"),
    ("payment_terms", "string", False, "Payment terms text, e.g. Net 30, omit if absent"),
]

LINE_ITEM_FIELDS = [
    ("description", "string", "Line item description"),
    ("quantity", "number", "Quantity ordered or delivered"),
    ("unit_price", "number in major currency units", "Price per unit in major units"),
    ("amount", "number in major currency units", "Line total (quantity x unit price)"),
]


def system_prompt() -> str:
    field_lines = ""
    for name, type_text, required, desc in SCALAR_FIELDS:
        req = "(required)" if required else "(optional, omit if not present)"
        field_lines += f'- "{name}": {type_text} {req} \u2014 {desc}\n'
    item_lines = ""
    for name, type_text, desc in LINE_ITEM_FIELDS:
        item_lines += f'    - "{name}": {type_text} \u2014 {desc}\n'
    return (
        "You are an invoice data extraction engine. You read invoice text and "
        "return one JSON object and nothing else.\n"
        "Rules:\n"
        "1. Output a single JSON object with the fields listed below.\n"
        "2. Omit a field entirely when it is not present in the document. Never "
        "guess or invent values.\n"
        "3. Use null only when the field must appear for schema reasons.\n"
        "4. Copy numbers exactly as printed. Do not convert currencies.\n"
        "5. Dates must be YYYY-MM-DD.\n\n"
        "Fields:\n" + field_lines +
        '\n"line_items" is an array of objects, one per invoice line, with:\n' +
        item_lines +
        '\nIf the document is not an invoice, or no invoice identifier and total '
        'can be found, return {"abstain": true, "reason": "..."}.'
    )


def user_prompt(document_text: str) -> str:
    return f"Invoice document:\n---\n{document_text}\n---\nReturn the JSON object now."


def target_from_labels(labels: dict) -> str:
    """Render the supervised target JSON from a dataset row's labels.

    Mirrors the schema: required fields always present, optional fields only
    when the document actually has them, line_items as objects without
    missing-key padding.
    """
    out: dict = {}
    required = ["invoice_id", "issue_date", "vendor_name", "currency", "total"]
    optional = ["due_date", "vendor_tax_id", "po_number", "subtotal", "tax", "payment_terms"]
    for k in required:
        if k in labels:
            out[k] = labels[k]
    for k in optional:
        if k in labels:
            out[k] = labels[k]
    items = []
    for it in labels.get("line_items", []):
        obj = {"description": it["description"]}
        if it.get("quantity") is not None:
            obj["quantity"] = it["quantity"]
        if it.get("unit_price") is not None:
            obj["unit_price"] = it["unit_price"]
        if it.get("amount") is not None:
            obj["amount"] = it["amount"]
        items.append(obj)
    out["line_items"] = items
    # key order: schema order for readability
    order = [k for k, *_ in SCALAR_FIELDS] + ["line_items"]
    return "{" + ", ".join(
        f'"{k}": {json.dumps(out[k], ensure_ascii=False)}' for k in order if k in out
    ) + "}"

