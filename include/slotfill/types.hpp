// Slotfill core types shared across the extraction pipeline.
#pragma once
#include <string>
#include <vector>

namespace slotfill {

enum class Severity { Info, Warning, Error };

// A validation or parsing issue attached to a whole record or a single field.
struct Issue {
  std::string field;    // "" for record-level issues
  std::string code;     // e.g. MISSING_REQUIRED, TOTAL_MISMATCH
  Severity severity{Severity::Info};
  std::string message;
};

// Field lifecycle status for one extracted record.
enum class RecordStatus {
  Ok,           // parsed, validated, confident enough
  NeedsReview,  // parsed but low confidence or rule warnings
  Abstained,    // no trustworthy extraction: parse failure, missing required
                // fields, or error-level rule violations
};

const char* recordStatusName(RecordStatus s);

Severity severityFromString(const std::string& s);
const char* severityName(Severity s);

// Money is stored as an exact integer number of minor units plus currency.
struct Money {
  long long minorUnits{0};  // e.g. cents
  int scale{2};             // decimal digits implied by minorUnits
  std::string currency;     // ISO 4217 code, empty if unknown

  double major() const { return static_cast<double>(minorUnits) / pow10(scale); }
  static long long pow10(int e) {
    long long p = 1;
    for (int i = 0; i < e; ++i) p *= 10;
    return p;
  }
};

}  // namespace slotfill
