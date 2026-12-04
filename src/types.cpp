#include "slotfill/types.hpp"

namespace slotfill {

const char* recordStatusName(RecordStatus s) {
  switch (s) {
    case RecordStatus::Ok: return "ok";
    case RecordStatus::NeedsReview: return "needs_review";
    case RecordStatus::Abstained: return "abstained";
  }
  return "unknown";
}

const char* severityName(Severity s) {
  switch (s) {
    case Severity::Info: return "info";
    case Severity::Warning: return "warning";
    case Severity::Error: return "error";
  }
  return "unknown";
}

Severity severityFromString(const std::string& s) {
  if (s == "error") return Severity::Error;
  if (s == "warning") return Severity::Warning;
  return Severity::Info;
}

}  // namespace slotfill
