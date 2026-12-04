# Architecture

Slotfill converts unstructured invoice text into validated, machine-readable
JSON records. This document walks the data flow end to end and explains the
engineering decisions that matter for correctness.

## Data flow

```
                 ┌──────────────┐
 raw .txt/.md ──▶│ Document     │──▶ raw text + id + provenance
                 │ adapter      │
                 └──────┬───────┘
                        ▼
                 ┌──────────────┐
                 │ Normalize    │──▶ canonical text + offset map + rule log
                 └──────┬───────┘
                        ▼
                 ┌──────────────┐
                 │ Prompt build │──▶ chat messages (schema contract + doc)
                 └──────┬───────┘
                        ▼
                 ┌──────────────┐
                 │ Model (IModel)│──▶ raw completion + latency + tokens
                 │  llama.cpp /  │
                 │  OpenAI-compat│
                 └──────┬───────┘
                        ▼
                 ┌──────────────┐
                 │ Parser       │──▶ typed ParsedFields + issues
                 │  JSON extract│    (repair tracked, never silent)
                 └──────┬───────┘
                        ▼
                 ┌──────────────┐
                 │ Validate     │──▶ business-rule issues
                 │  dates/arith │
                 └──────┬───────┘
                        ▼
     ┌──────────┐   ┌──────────────┐
     │ Evidence │◀──│ Confidence + │──▶ ok | needs_review | abstained
     │ spans    │   │ abstention   │
     └──────┬───┘   └──────────────┘
            ▼
     validated JSON record (results.jsonl) + raw output (raw.jsonl)
```

## Components

### Document adapter and normalization (`src/normalize.cpp`)

The adapter reads `.txt`, `.md` or JSON-envelope documents. Normalization
applies a fixed pipeline — unicode folding (dashes, smart quotes, currency
symbols, NBSP), CRLF collapse, zero-width stripping, blank-line collapse and
OCR numeric-confusion repair (`O→0`, `l/I→1` inside numeric tokens). Every
output character keeps a pointer to its source offset, so evidence spans
always point back at the original document, even after multi-byte folds.
Applied rules are recorded in the record so downstream consumers can see how
aggressively the text was touched.

### Typed schema (`src/schema.cpp`)

The invoice contract is explicit: eleven scalar fields with types (string,
date, money, number), required flags and descriptions, plus a line-item
object shape. The schema is the single source of truth for prompts,
validation and metrics — the same contract the training data is rendered
against (see `docs/training.md`).

### Model interface (`src/model.hpp`, `src/http_model.cpp`)

`IModel::chat(messages, options) → GenResult` is the entire model surface.
The primary backend is a local llama.cpp `llama-server` over its
OpenAI-compatible HTTP API; any other compatible endpoint (e.g. Ollama)
works through the same `OpenAICompatModel`. A `FixtureModel` provides
scripted responses for tests and offline pipeline verification; it is
clearly labeled `fixture` in every record's `meta.backend` and is never used
to produce evaluation numbers presented as model results.

Connection failures, HTTP errors and malformed completion responses are
surfaced as `MODEL_ERROR` issues that force abstention — a model outage can
never become a confident record.

### Structured output parser (`src/parser.cpp`)

Model output is untrusted input. The parser strips markdown fences and
prose, extracts the first balanced JSON object (string/escape aware), and
falls back to conservative repair: trailing-comma removal, smart-quote
folding, truncation closure. Repair is *tracked*: a repaired record is
capped below the "ok" confidence threshold so a human reviews it. Type
mismatches (e.g. `vendor_name` as an array) become `INVALID_TYPE` errors
instead of silent coercions.

### Validation (`src/validate.cpp`)

Two layers: schema validation (required fields, date parsing, currency
shape) and business rules — total = subtotal + tax, line item amount =
quantity × unit price, line items sum to subtotal, negative-value checks.
Small discrepancies are warnings; discrepancies beyond a configurable
fraction of the subtotal are errors that force abstention.

### Confidence and abstention (`src/confidence.cpp`)

Confidence is computed from observable evidence only: parse repair,
validation issues, required-field presence, and whether the value was
located in the source document. The record status is `ok` only when every
required field clears the threshold with no issues; otherwise
`needs_review` or `abstained`. There is no path that turns an uncertain
extraction into a confident value — missing required fields and error-level
issues hard-abstain.

### Evidence mapping (`src/evidence.cpp`)

For each field the extractor locates the value in the normalized document
using format-aware search (money in invoice formats, dates in common
printed forms, currency codes or their symbols). Each evidence span carries
normalized and original offsets, the 1-based line, and a quoted snippet, so
every extracted value is auditable against its source.

### Persistence (`src/store.cpp`)

Runs are append-only: `runs/<run_id>/run.json` (configuration, seed,
thresholds), `results.jsonl` (validated records) and `raw.jsonl` (the raw
model output plus normalized text for audits). Dataset manifests carry
SHA-256 hashes; run ids are sanitized.

### Evaluation (`src/metrics.cpp`, CLI `evaluate`)

Field-level exact match, precision, recall and F1 (money compared at 0.01
major units, dates normalized to ISO), line-item count accuracy, schema
validity rate, abstention quality (flagged-uncertain documents vs model
status), latency p50/p95 and throughput. Synthetic-only subsets are reported
separately (all documents in v1 are synthetic; the split machinery exists
for when real public documents are added).

## Concurrency and failure model

The CLI processes documents sequentially in a deterministic order; the
model call is the bottleneck and llama-server handles batching. Every
failure mode (unreadable input, model timeout, malformed output, rule
violation) resolves to an explicit abstained record rather than a crash or
a silently degraded extraction.
