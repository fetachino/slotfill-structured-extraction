// Batch processing over a directory or file list.
#pragma once
#include <string>
#include <vector>

#include "pipeline.hpp"
#include "store.hpp"

namespace slotfill {

struct BatchResult {
  std::string runId;
  int processed{0};
  int ok{0};
  int needsReview{0};
  int abstained{0};
  std::string resultsPath;
  std::string runMetaPath;
};

// Collect extractable document files from a directory (.txt, .md, .json),
// sorted by name for deterministic ordering.
std::vector<std::string> collectDocuments(const std::string& dirOrFile);

// Runs the pipeline over the documents and persists results + run metadata.
BatchResult runBatch(const std::vector<std::string>& files, ExtractionPipeline& pipeline,
                     RunStore& store);

}  // namespace slotfill
