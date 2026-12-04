// Persistence for datasets, runs and extraction results.
//
// Slotfill persists everything as append-only JSON Lines plus small JSON
// metadata files under a runs/ directory:
//   runs/<run_id>/run.json      configuration, model info, timestamps, seeds
//   runs/<run_id>/results.jsonl one validated record per document
//   runs/<run_id>/raw.jsonl     raw model output per document (for audits)
#pragma once
#include <string>
#include <vector>

#include "model.hpp"
#include "nlohmann/json.hpp"

namespace slotfill {

struct RunStore {
  std::string root;  // directory that contains runs/

  static RunStore open(const std::string& root);

  // Creates runs/<runId>/ and writes run.json. Returns the run dir.
  std::string createRun(const nlohmann::json& runMeta);
  // Appends one validated record and one raw model response.
  void appendResult(const std::string& runDir, const nlohmann::json& record,
                    const nlohmann::json& raw) const;

  // Loads all validated records from a results file.
  static std::vector<nlohmann::json> loadResults(const std::string& resultsPath);
  // Loads one JSON object per line from any JSONL file.
  static std::vector<nlohmann::json> loadJsonl(const std::string& path);

  // Writes JSON (pretty) with parents created.
  static bool writeJson(const std::string& path, const nlohmann::json& j);
};

// SHA-256 helper used for dataset manifests and config capture.
std::string sha256Hex(const std::string& bytes);

}  // namespace slotfill
