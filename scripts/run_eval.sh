#!/usr/bin/env bash
# Run the baseline vs adapted evaluation on the dataset test split.
#
# Prerequisites:
#   - slotfill built (scripts/build.sh)
#   - llama.cpp built (llama-server)
#   - baseline GGUF:  models/gguf/qwen2.5-0.5b-instruct-q8_0.gguf
#   - adapted GGUF:   models/gguf/merged-qwen05b-invoice-v1-q8_0.gguf
#
# Usage: scripts/run_eval.sh
set -euo pipefail
cd "$(dirname "$0")/.."

SERVER="${LLAMA_SERVER:-../third_party/llama.cpp/build/bin/llama-server.exe}"
PORT="${PORT:-8090}"

run_one() {
  local gguf="$1" run_id="$2" model_id="$3"
  echo "== serving $gguf on :$PORT =="
  "$SERVER" -m "$gguf" --port "$PORT" -c 4096 --temp 0 --host 127.0.0.1 \
    >/dev/null 2>&1 &
  local server_pid=$!
  for _ in $(seq 1 60); do
    if curl -s "http://127.0.0.1:$PORT/health" | grep -q ok; then break; fi
    sleep 1
  done
  ./build/slotfill.exe extract --input data/eval/test_docs \
    --model "http://127.0.0.1:$PORT" --model-id "$model_id" --run-id "$run_id"
  kill $server_pid 2>/dev/null || true
  sleep 2
}

# baseline
if [ ! -f models/gguf/qwen2.5-0.5b-instruct-q8_0.gguf ]; then
  echo "error: baseline GGUF missing; run training/export_baseline_gguf.py" >&2
  exit 1
fi
run_one models/gguf/qwen2.5-0.5b-instruct-q8_0.gguf eval-baseline qwen2.5-0.5b-instruct

# adapted
if [ ! -f models/gguf/merged-qwen05b-invoice-v1-q8_0.gguf ]; then
  echo "error: adapted GGUF missing; run training/export_gguf.py" >&2
  exit 1
fi
run_one models/gguf/merged-qwen05b-invoice-v1-q8_0.gguf eval-adapted merged-qwen05b-invoice-v1

# reports
./build/slotfill.exe evaluate --dataset data/dataset/v1/documents.jsonl \
  --pred runs/eval-baseline/results.jsonl --report eval/baseline_report.json >/dev/null
./build/slotfill.exe evaluate --dataset data/dataset/v1/documents.jsonl \
  --pred runs/eval-adapted/results.jsonl --report eval/adapted_report.json \
  --compare runs/eval-baseline/results.jsonl >/dev/null
echo "reports: eval/baseline_report.json eval/adapted_report.json"
