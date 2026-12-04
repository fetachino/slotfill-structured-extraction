// Evidence mapping: locate each extracted value in the source document.
#pragma once
#include <string>
#include <vector>

#include "normalize.hpp"
#include "parser.hpp"
#include "types.hpp"

namespace slotfill {

struct EvidenceSpan {
  int normalizedStart{0};
  int normalizedEnd{0};
  int originalStart{0};
  int originalEnd{0};
  int line{0};
  std::string quote;  // the source text (trimmed, <= 160 chars)
};

struct FieldEvidence {
  std::string field;     // e.g. "vendor_name", "line_items[2].amount"
  bool found{false};
  EvidenceSpan span;
  std::string matchedForm;  // how the value was formatted in the source
};

// Try to locate a string value in the document.
FieldEvidence locateString(const NormalizedDocument& doc, const std::string& field,
                           const std::string& value);

// Try to locate a money value by common invoice formats.
FieldEvidence locateMoney(const NormalizedDocument& doc, const std::string& field,
                          const Money& money);

// Try to locate a date value by common invoice formats.
FieldEvidence locateDate(const NormalizedDocument& doc, const std::string& field,
                         const std::string& isoDate);

// Build evidence for a whole parsed record.
std::vector<FieldEvidence> buildEvidence(const NormalizedDocument& doc,
                                         const struct ParsedFields& fields);

}  // namespace slotfill
