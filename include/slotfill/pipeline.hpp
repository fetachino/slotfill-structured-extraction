// Extraction pipeline: prompt building, model call, parse, validate,
// confidence and evidence, assembled into a validated JSON record.
#pragma once
#include <memory>

#include "confidence.hpp"
#include "evidence.hpp"
#include "model.hpp"
#include "nlohmann/json.hpp"
#include "normalize.hpp"
#include "parser.hpp"
#include "schema.hpp"
#include "validate.hpp"

namespace slotfill {

struct PipelineConfig {
  std::string runId;            // run identifier for persistence
  GenOptions gen;
  ConfidenceOptions confidence;
  ValidationOptions validation;
  int fewShotExamples{0};       // count of few-shot pairs in the prompt
};

// The validated JSON record produced for one document (see docs/architecture).
nlohmann::json recordToJson(const std::string& docId,
                            const ParsedFields& parsed,
                            const ParseOutcome& parseOutcome,
                            const ValidationOutcome& validation,
                            const RecordConfidence& confidence,
                            const std::vector<FieldEvidence>& evidence,
                            const GenResult& gen,
                            const ModelInfo& modelInfo,
                            const PipelineConfig& config);

class ExtractionPipeline {
 public:
  ExtractionPipeline(Schema schema, IModel* model, PipelineConfig config);

  // Runs one extraction. Never throws; failures become Abstained records.
  nlohmann::json extract(const NormalizedDocument& doc) const;

  // Deterministic prompt construction (exposed for tests and training parity:
  // the training dataset uses exactly this prompt format).
  static std::vector<ChatMessage> buildMessages(const Schema& schema,
                                                const std::string& documentText,
                                                int fewShotExamples = 0);

  const PipelineConfig& config() const { return config_; }
  const Schema& schema() const { return schema_; }

 private:
  Schema schema_;
  IModel* model_;
  PipelineConfig config_;
};

}  // namespace slotfill
