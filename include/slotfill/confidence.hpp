// Field-level confidence and record-level abstention policy.
//
// Confidence is derived from observable evidence only: parse repair, validation
// issues, required-field presence, and whether the value was located in the
// source document. The system never promotes an uncertain value to confident:
// any error-level issue or missing required field forces NeedsReview or
// Abstained at the record level.
#pragma once
#include <string>
#include <vector>

#include "evidence.hpp"
#include "parser.hpp"
#include "types.hpp"
#include "validate.hpp"

namespace slotfill {

struct ConfidenceOptions {
  double okThreshold{0.90};        // record Ok requires >= this
  double needsReviewThreshold{0.50};
  double issueErrorPenalty{0.40};
  double issueWarningPenalty{0.15};
  double noEvidencePenalty{0.10};
  double repairedPenalty{0.05};
  double baseline{0.98};
};

// Confidence for a single scalar or line-item field, in [0, 1].
double fieldConfidence(const std::string& field,
                       const std::vector<Issue>& issues,
                       bool valuePresent,
                       bool evidenceFound,
                       const ConfidenceOptions& options = {});

struct RecordConfidence {
  double minConfidence{0.0};     // min over required fields
  double meanConfidence{0.0};
  RecordStatus status{RecordStatus::Abstained};
};

// Applies the abstention policy to a full record.
RecordConfidence recordConfidence(const ParseOutcome& parse,
                                  const ValidationOutcome& validation,
                                  const std::vector<FieldEvidence>& evidence,
                                  const ConfidenceOptions& options = {});

}  // namespace slotfill
