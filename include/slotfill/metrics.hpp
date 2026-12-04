// Evaluation metrics comparing predictions against dataset labels.
#pragma once
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace slotfill {

struct MetricCounts {
  double predicted{0};   // non-empty predictions
  double actual{0};      // non-empty labels
  double correct{0};     // exact matches (money/date normalized)
};

struct FieldMetric {
  MetricCounts counts;
  double precision{0};
  double recall{0};
  double f1{0};
  double exactMatch{0};  // correct / max(actual,1) == recall for scalars
};

// Per-field metric computation (exact match with normalization-tolerant
// comparison; money compared at 0.01 major units, dates in ISO form).
FieldMetric computeFieldMetric(const std::vector<nlohmann::json>& labels,
                               const std::vector<nlohmann::json>& predictions,
                               const std::string& field);

struct EvalReport {
  // Aggregate
  double schemaValidityRate{0};   // records that parsed to valid typed fields
  double abstentionRate{0};
  double meanConfidence{0};
  long long latencyP50Ms{0};
  long long latencyP95Ms{0};
  double docsPerMinute{0};

  double throughputDocsPerMinute() const { return docsPerMinute; }
  FieldMetric lineItemCount;      // predicted vs actual line-item count

  nlohmann::json toJson() const;
};

// The dataset JSONL carries {"id", "text", "labels": {...}, "uncertain": bool,
// "synthetic": bool}. Prediction records come from the extraction pipeline.
EvalReport evaluate(const std::vector<nlohmann::json>& labels,
                    const std::vector<nlohmann::json>& predictions);

// Compare two reports (baseline vs adapted) into a summary table.
nlohmann::json compareReports(const EvalReport& baseline, const EvalReport& adapted);

}  // namespace slotfill
