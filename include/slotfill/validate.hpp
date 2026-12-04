// Schema and business-rule validation for parsed extractions.
#pragma once
#include <vector>

#include "parser.hpp"
#include "schema.hpp"
#include "types.hpp"

namespace slotfill {

struct ValidationOptions {
  // Tolerances for money comparison, in major units (e.g. dollars).
  double moneyTolerance{0.01};
  // Fraction of subtotal above which a discrepancy is escalated to an error.
  double errorFraction{0.05};
  // How much of the total must be explained by line items to pass.
  double lineItemsTolerance{0.01};
};

struct ValidationOutcome {
  std::vector<Issue> issues;
  bool ok() const {
    for (const auto& i : issues)
      if (i.severity == Severity::Error) return false;
    return true;
  }
};

// Validates types, required fields, dates, currency consistency and invoice
// arithmetic (line items -> subtotal -> total). Returns all issues found.
ValidationOutcome validate(const ParsedFields& fields, const Schema& schema,
                           const ValidationOptions& options = {});

}  // namespace slotfill
