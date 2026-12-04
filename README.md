# Slotfill

<p align="center">
  <img src="demo/assets/workbench.png" alt="Slotfill extraction workbench — source document with evidence highlights beside the validated record" width="900">
</p>

Slotfill converts unstructured invoice text into **validated, machine-readable
JSON records**. Every extracted value carries three things most extractors
throw away: a **confidence score**, its **evidence in the source document**
(line number and character span), and the **business-rule checks** it passed.
When confidence is low, the record is flagged `needs_review` or `abstained` —
an uncertain extraction is never silently promoted to a confident value.

The core is C++17. Inference runs on a local [llama.cpp](https://github.com/ggml-org/llama.cpp)
server; model adaptation is a reproducible LoRA workflow with a small,
well-fenced Python adapter.

**Demo video** (88 s, narrated): [`demo/slotfill-demo.mp4`](demo/slotfill-demo.mp4)

| | |
| --- | --- |
| Real CLI run | ![CLI run](demo/assets/cli-run.png) |

## Why this exists

I kept running into extraction demos that stop at "prompt a model, get JSON,
hope it's right". Slotfill is the engineering I actually want around that
problem:

- **Model output is untrusted input.** The parser strips prose and markdown
  fences, extracts the first balanced JSON object, and performs conservative
  repair (trailing commas, smart quotes, truncated output) — with the repair
  *tracked*, so a repaired record is capped below the "ok" confidence
  threshold and routed to review.
- **Business rules are checked, not assumed.** Total = subtotal + tax, line
  item amount = quantity × unit price, line items sum to subtotal, date and
  currency validity. Small discrepancies are warnings; meaningful ones force
  abstention.
- **Evidence is preserved.** Normalization keeps an offset map back to the
  original text, so even after unicode folding and OCR repair, every field
  points at the exact characters it came from.
- **Abstention is a feature.** Unreadable documents, model timeouts, missing
  required fields and rule violations all resolve to an explicit `abstained`
  record — never a crash, never a fabricated value.

## Architecture

```
raw .txt/.md/.json ─▶ document adapter ─▶ normalization (offset-preserving)
      ─▶ prompt builder (typed schema) ─▶ model (llama.cpp / OpenAI-compatible)
      ─▶ structured output parser ─▶ schema + business-rule validation
      ─▶ field confidence + abstention policy ─▶ evidence mapping
      ─▶ validated JSON record ─▶ runs/<run_id>/results.jsonl
```

Details in [docs/architecture.md](docs/architecture.md). Components:

| Component | Location | Notes |
| --- | --- | --- |
| Document adapter + normalization | `src/normalize.cpp` | Unicode folding, CRLF, OCR numeric repair; byte-level offset map back to source |
| Typed extraction schema | `src/schema.cpp` | 11 scalar fields + line-item shape; single source of truth for prompts, validation, metrics |
| Inference interface | `src/model.hpp`, `src/http_model.cpp` | `IModel`; llama.cpp `llama-server` (OpenAI-compatible) primary backend; scripted `FixtureModel` for tests |
| Output parser | `src/parser.cpp` | Defensive JSON extraction + tracked repair |
| Validation | `src/validate.cpp` | Schema + invoice arithmetic with configurable tolerances |
| Confidence + abstention | `src/confidence.cpp` | Evidence-based scores; hard abstention triggers |
| Evidence mapping | `src/evidence.cpp` | Format-aware location of values in the source |
| Persistence | `src/store.cpp` | Run metadata, results JSONL, raw model output, SHA-256 manifests |
| Evaluation | `src/metrics.cpp`, CLI `evaluate` | Field P/R/F1, validity, abstention quality, latency percentiles |
| CLI | `apps/slotfill_cli.cpp` | `extract`, `evaluate`, `bench`, `dataset-check`, `prompt`, `validate` |

## Repository layout

```
include/slotfill/   public headers
src/                core implementation
apps/               slotfill CLI
tests/              doctest unit + integration tests, prompt-parity test
training/           dataset generator, SFT prep, LoRA training, GGUF export
data/dataset/v1/    versioned synthetic dataset + manifest (SHA-256)
data/sft/v1/        prepared supervised-fine-tuning rows
eval/               evaluation reports, benchmark, training run record
demo/               workbench page, video, screenshots
docs/               architecture, training, data policy
scripts/            build, dependency fetch, evaluation runner
```

## Building

Requirements: CMake ≥ 3.16, a C++17 compiler (MSVC, GCC/MinGW or Clang),
Git. The C++ dependencies (nlohmann/json, cpp-httplib, doctest) are fetched
from pinned release archives with SHA-256 verification.

```bash
git clone https://github.com/fetachino/slotfill-structured-extraction
cd slotfill-structured-extraction

# if CMake's downloader has TLS trouble, pre-fetch the pinned archives:
scripts/fetch_deps.sh

cmake -B build -DCMAKE_BUILD_TYPE=Release $( [ -d deps_cache ] && echo -DDEPS_CACHE_DIR=deps_cache )
cmake --build build -j
ctest --test-dir build --output-on-failure
```

or simply `scripts/build.sh`. On Windows the binaries link the C++ runtime
statically, so no MinGW DLLs are needed to run them.

## Running extraction

Start a llama.cpp server with any chat-tuned GGUF (I use Qwen2.5-0.5B
artifacts produced by the training workflow below):

```bash
llama-server -m models/gguf/merged-qwen05b-invoice-v1-q8_0.gguf \
             --port 8090 -c 4096 --temp 0
```

Then extract a file or a directory:

```bash
./build/slotfill extract --input data/eval/test_docs \
    --model http://127.0.0.1:8090 \
    --model-id merged-qwen05b-invoice-v1 \
    --run-id my-first-run
```

Each document produces one validated record in `runs/my-first-run/results.jsonl`:

```json
{
  "doc_id": "syn-0058",
  "status": "ok",
  "fields": {
    "total": {
      "value": 8440.72,
      "confidence": 0.98,
      "evidence": { "found": true, "line": 20,
                    "start": 664, "end": 672, "quote": "8,440.72" }
    }
  },
  "issues": [],
  "missing": [],
  "meta": { "backend": "llama.cpp", "run_id": "eval-adapted", "temperature": 0.0 }
}
```

Statuses: `ok` (confident and validated), `needs_review` (usable, but
something lowered confidence — repaired JSON, rule warning, value not found
in the source), `abstained` (no trustworthy extraction).

`slotfill prompt --input <doc>` prints the exact chat messages the pipeline
sends — the same bytes the training data uses (enforced by a parity test).

## Dataset and data policy

`data/dataset/v1` contains **260 synthetic invoices** (182 train / 26 val /
52 test) generated by a seeded script, with deliberate variation: four
layouts, five date formats, three amount formats, three currencies, missing
fields, tax rates from 0% to 20%, 1–8 line items, OCR damage, and 38
documents marked `uncertain` (damaged or missing totals, rule violations).

Everything is synthetic — vendors, tax IDs and amounts are invented — so the
repository carries no personal or confidential data. The manifest records the
seed, generator version and SHA-256 of the dataset; `prepare_dataset.py`
verifies that hash before training. See
[docs/data-policy.md](docs/data-policy.md).

```bash
python training/generate_dataset.py --count 260        # regenerate (seeded)
./build/slotfill dataset-check --dataset data/dataset/v1/documents.jsonl
```

## Training (LoRA adaptation)

The runtime is C++; training is the one component with a Python adapter,
because backpropagation-based fine-tuning of transformer LLMs has no mature
C++ path (llama.cpp targets inference). The adapter is deliberately narrow:
[training/README.md](training/README.md) explains the boundary.

```bash
python -m venv .venv && .venv/Scripts/pip install -r training/requirements.txt
python training/prepare_dataset.py --dataset data/dataset/v1 --out data/sft/v1
python training/train_lora.py --config training/configs/lora_qwen05b.yaml
python training/export_gguf.py --config training/configs/lora_qwen05b.yaml --quant q8_0
python training/export_baseline_gguf.py --quant q8_0   # un-adapted baseline artifact
```

Key properties:

- Training rows are rendered with the **same prompt template as C++
  inference**; `tests/test_prompt_parity.py` compares them byte-for-byte
  through the built CLI.
- Loss is computed only on the assistant target (the JSON record), not the
  prompt.
- The run writes `training_run.json` (config hash, seed, loss curve, framework
  versions) — committed at [`eval/training_run.json`](eval/training_run.json).
  `export_gguf.py` refuses to export a "fine-tuned" model without a completed
  run record. I never claim fine-tuning without one.
- The baseline artifact is the same base model through the same conversion and
  quantization, so the comparison isolates the adaptation.

Configuration: LoRA rank 16, alpha 32, all attention + MLP projections,
4 epochs, bf16, on a single RTX 4080 (16 GB). See
[docs/training.md](docs/training.md).

## Evaluation methodology

`scripts/run_eval.sh` serves each artifact (baseline, adapted) on llama.cpp
and runs the C++ pipeline over the 52-document test split, then writes
reports to `eval/`. Metrics, computed by `src/metrics.cpp`:

- **Field-level exact match / precision / recall / F1** — money compared at
  0.01 major units, dates normalized to ISO, strings trimmed
  case-insensitively.
- **Schema validity rate** — records that produced a typed, non-abstained
  extraction.
- **Line-item count accuracy** — exact count match per document.
- **Abstention quality** — documents the dataset flags `uncertain` vs the
  records the pipeline refuses to mark `ok`.
- **Latency p50/p95 and throughput** — per-record wall time from the model
  call (CPU-only serving; GPU was used for training only).

Raw predictions, run configuration and reports are committed:
`runs/eval-baseline/`, `runs/eval-adapted/`, `eval/*_report.json`.

## Measured results (test split, n=52, synthetic v1, CPU inference)

| Metric | Baseline | LoRA-adapted |
| --- | --- | --- |
| Schema validity | 55.8% | **94.2%** |
| Micro F1 (scalar fields) | 0.744 | **0.987** |
| Micro precision / recall | 0.906 / 0.631 | 0.991 / 0.983 |
| Line-item count exact | 0.0% | **98.1%** |
| Abstention precision / recall | 0.09 / 0.60 | 0.36 / 0.80 |
| Latency p50 / p95 | 3.6 s / 4.5 s | 8.0 s / 13.5 s |
| Throughput (dedicated bench) | — | 6.4 docs/min |

| Field (F1) | Baseline | Adapted |
| --- | --- | --- |
| invoice_id | 0.960 | 1.000 |
| issue_date | 0.900 | 1.000 |
| due_date | 0.545 | 0.901 |
| vendor_name | 0.762 | 1.000 |
| vendor_tax_id | 0.000 | 1.000 |
| po_number | 0.000 | 1.000 |
| currency | 0.884 | 1.000 |
| subtotal | 0.800 | 1.000 |
| tax | 0.762 | 1.000 |
| total | 0.816 | 0.960 |
| payment_terms | 0.846 | 0.982 |

Training run: final train loss **0.0109** (eval loss 0.0010), 44 optimizer
steps, 44 minutes on the RTX 4080. Both GGUF artifacts are 531 MB (q8_0);
merging the LoRA adapter adds nothing to inference cost.

**Honest reading of these numbers:**

- The gains are real but measured on synthetic data with the same generator
  that produced the training rows; treat them as a pipeline demonstration,
  not a business-ready accuracy claim. The split machinery exists for real
  public documents (rows carry a `synthetic` flag and reports separate them);
  none are included yet.
- Adapted inference is ~2× slower than baseline: it now writes complete
  records including every line item, while the baseline often emitted short,
  incomplete JSON. Latency is CPU-bound (single llama.cpp server); a CUDA
  build would change this.
- Abstention precision is modest (0.36). Most `needs_review` flags come from
  the strict evidence policy (a value with no locatable source span is never
  `ok`), which errs on the side of review rather than silence. I prefer that
  bias, but it is visible in the numbers.
- The micro-F1 of 0.987 on the adapted model benefits from the training and
  test data sharing a generator. The vendor pool is small (13 names), so
  vendor_name F1 is partly memorization.

| Uncertainty handling | ![Uncertainty](demo/assets/uncertainty.png) |
| --- | --- |
| Baseline vs adapted | ![Evaluation](demo/assets/evaluation.png) |

## Tests

59 test cases / 224 assertions, all passing:

```bash
ctest --test-dir build --output-on-failure
# or: ./build/slotfill_tests.exe
```

Coverage includes: normalization offset round-trips and OCR repair, malformed
JSON (fences, trailing commas, truncation, garbage), typed field errors,
invalid dates and currencies, total/subtotal/line-item arithmetic, negative
amounts, evidence location, confidence/abstention policy (including the
never-promote rule), model failure paths (timeouts, connection errors),
prompt parity, SHA-256 vectors, and run-store path sanitization.

## Limitations

- **Synthetic-only evaluation.** Same-generator test data inflates absolute
  numbers; relative baseline-vs-adapted comparison is the meaningful part.
- **CPU-only inference build.** llama.cpp was built without CUDA (no CUDA
  toolkit on the build machine at build time); latency figures reflect that.
  Training used the GPU via PyTorch's bundled CUDA runtime.
- **Small base model.** 0.5B parameters keeps the demo self-contained; larger
  bases would improve robustness on genuinely noisy real-world documents.
- **English, invoice-shaped documents only.** Unsupported layouts abstain by
  design; there is no layout-detection front end.
- **Single-model, sequential CLI.** No concurrent batch scheduling; the
  model call is the bottleneck and llama-server handles one request at a
  time per connection.

## Technology stack

- **C++17** — core pipeline, CLI, evaluation, persistence (nlohmann/json,
  cpp-httplib, doctest; fetched with pinned SHA-256)
- **llama.cpp** — local inference runtime (OpenAI-compatible server)
- **Python (training only)** — PyTorch, Transformers, PEFT, Datasets,
  llama.cpp GGUF conversion/quantization
- **CMake + Ninja** — build; **ffmpeg + Windows TTS** — demo production

## License

Apache-2.0 — see [LICENSE](LICENSE).
