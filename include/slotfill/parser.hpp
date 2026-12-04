// Structured output parser: turns raw model text into typed field values.
//
// The parser is defensive by design. Model output is untrusted: it may wrap
// the JSON in prose or markdown fences, use trailing commas or smart quotes,
// or be truncated. Every failure path produces a typed issue instead of a
// partially trusted record.
#pragma once
#include <string>
#include <vector>

#include "schema.hpp"
#include "types.hpp"

namespace slotfill {

// Parsed values in the schema's own vocabulary.
struct LineItem {
  std::string description;
  bool has_quantity{false};
  double quantity{0.0};
  bool has_unit_price{false};
  Money unit_price;
  bool has_amount{false};
  Money amount;
};

struct ParsedFields {
  bool parsed{false};
  bool repaired{false};   // true if JSON repair had to run
  std::string invoice_id;
  std::string issue_date;
  std::string due_date;
  std::string vendor_name;
  std::string vendor_tax_id;
  std::string po_number;
  std::string currency;
  bool has_subtotal{false}; Money subtotal;
  bool has_tax{false};      Money tax;
  bool has_total{false};    Money total;
  std::string payment_terms;
  std::vector<LineItem> line_items;
};

struct ParseOutcome {
  ParsedFields fields;
  std::vector<Issue> issues;
  bool ok() const {
    for (const auto& i : issues)
      if (i.severity == Severity::Error) return false;
    return true;
  }
};

// Parse raw model output into typed fields. Never throws.
ParseOutcome parseModelOutput(const std::string& raw, const Schema& schema);

// Exposed for tests: strip markdown fences / prose and return candidate JSON.
std::string extractJsonCandidate(const std::string& raw);

// Exposed for tests: conservative repair of common LLM JSON defects.
std::string repairJson(const std::string& candidate, bool* changed);

}  // namespace slotfill
