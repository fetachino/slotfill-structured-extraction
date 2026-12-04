#include "slotfill/batch.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace slotfill {

namespace fs = std::filesystem;

std::vector<std::string> collectDocuments(const std::string& dirOrFile) {
  std::vector<std::string> files;
  fs::path p(dirOrFile);
  std::error_code ec;
  if (fs::is_directory(p, ec)) {
    for (const auto& entry : fs::directory_iterator(p, ec)) {
      if (!entry.is_regular_file()) continue;
      std::string ext = entry.path().extension().string();
      if (ext == ".txt" || ext == ".md" || ext == ".json") {
        files.push_back(entry.path().string());
      }
    }
  } else {
    files.push_back(dirOrFile);
  }
  std::sort(files.begin(), files.end());
  return files;
}

BatchResult runBatch(const std::vector<std::string>& files, ExtractionPipeline& pipeline,
                     RunStore& store) {
  BatchResult br;
  br.runId = pipeline.config().runId;

  nlohmann::json runMeta;
  runMeta["run_id"] = br.runId;
  runMeta["schema"] = pipeline.schema().name;
  runMeta["backend"] = pipeline.config().runId.empty() ? "" : "";
  runMeta["config"] = {
      {"temperature", pipeline.config().gen.temperature},
      {"max_tokens", pipeline.config().gen.maxTokens},
      {"seed", pipeline.config().gen.seed},
      {"timeout_ms", pipeline.config().gen.timeoutMs},
      {"ok_threshold", pipeline.config().confidence.okThreshold},
      {"needs_review_threshold", pipeline.config().confidence.needsReviewThreshold},
      {"money_tolerance", pipeline.config().validation.moneyTolerance},
      {"few_shot_examples", pipeline.config().fewShotExamples},
  };
  runMeta["documents"] = files;
  std::string runDir = store.createRun(runMeta);
  br.runMetaPath = runDir + "/run.json";
  br.resultsPath = runDir + "/results.jsonl";

  for (const auto& path : files) {
    Document doc;
    try {
      doc = loadDocumentFile(path);
    } catch (const std::exception& e) {
      // Unreadable input becomes an explicit abstained record, not a crash.
      nlohmann::json rec;
      rec["doc_id"] = path;
      rec["status"] = "abstained";
      rec["issues"] = nlohmann::json::array({nlohmann::json{
          {"field", ""}, {"code", "INPUT_ERROR"},
          {"severity", "error"}, {"message", e.what()}}});
      store.appendResult(runDir, rec, nlohmann::json({{"error", e.what()}}));
      ++br.abstained;
      ++br.processed;
      continue;
    }
    NormalizedDocument nd = normalize(doc);
    nlohmann::json rec;
    try {
      rec = pipeline.extract(nd);
    } catch (const std::exception& e) {
      // A pipeline-internal error must degrade to an explicit abstained
      // record, never crash the batch or fabricate a value.
      rec = {{"doc_id", doc.id},
             {"status", "abstained"},
             {"issues", nlohmann::json::array({nlohmann::json{
                 {"field", ""}, {"code", "INTERNAL_ERROR"},
                 {"severity", "error"},
                 {"message", std::string("extraction failed: ") + e.what()}}})},
             {"missing", nlohmann::json::array()}};
    }
    nlohmann::json raw = {{"doc_id", doc.id},
                          {"normalized_text", nd.text},
                          {"normalization_rules", nd.appliedRules}};
    store.appendResult(runDir, rec, raw);
    ++br.processed;
    std::string st = rec.value("status", "abstained");
    if (st == "ok") ++br.ok;
    else if (st == "needs_review") ++br.needsReview;
    else ++br.abstained;
  }
  return br;
}

}  // namespace slotfill
