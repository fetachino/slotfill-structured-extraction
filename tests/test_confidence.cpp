#include "doctest/doctest.h"

#include "slotfill/confidence.hpp"

using namespace slotfill;

namespace {

ParseOutcome cleanParse() {
  ParseOutcome po;
  po.fields.parsed = true;
  po.fields.invoice_id = "INV-1";
  po.fields.issue_date = "2024-05-01";
  po.fields.vendor_name = "Acme";
  po.fields.currency = "USD";
  po.fields.has_total = true;
  po.fields.total = Money{129600, 2, "USD"};
  return po;
}

std::vector<FieldEvidence> evidenceAllFound() {
  std::vector<FieldEvidence> ev;
  for (const char* f : {"invoice_id", "issue_date", "vendor_name", "currency", "total"}) {
    FieldEvidence e;
    e.field = f;
    e.found = true;
    ev.push_back(e);
  }
  return ev;
}

}  // namespace

TEST_CASE("clean confident record is Ok") {
  auto po = cleanParse();
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  RecordConfidence rc = recordConfidence(po, v, evidenceAllFound(), {});
  CHECK(rc.status == RecordStatus::Ok);
  CHECK(rc.minConfidence >= 0.9);
}

TEST_CASE("missing required field forces abstention") {
  auto po = cleanParse();
  po.fields.invoice_id.clear();
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  RecordConfidence rc = recordConfidence(po, v, {}, {});
  CHECK(rc.status == RecordStatus::Abstained);
}

TEST_CASE("error-level validation issue forces abstention") {
  auto po = cleanParse();
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  v.issues.push_back({"total", "TOTAL_MISMATCH", Severity::Error, "off"});
  RecordConfidence rc = recordConfidence(po, v, evidenceAllFound(), {});
  CHECK(rc.status == RecordStatus::Abstained);
}

TEST_CASE("warning lowers confidence to needs_review") {
  ConfidenceOptions opt;
  opt.okThreshold = 0.90;
  opt.issueWarningPenalty = 0.15;
  auto po = cleanParse();
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  v.issues.push_back({"total", "TOTAL_MISMATCH", Severity::Warning, "off"});
  RecordConfidence rc = recordConfidence(po, v, evidenceAllFound(), opt);
  CHECK(rc.status == RecordStatus::NeedsReview);
  CHECK(rc.minConfidence < 0.90);
}

TEST_CASE("missing evidence lowers confidence") {
  ConfidenceOptions opt;
  opt.okThreshold = 0.90;
  auto po = cleanParse();
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  RecordConfidence rc = recordConfidence(po, v, {}, opt);  // no evidence at all
  CHECK(rc.status == RecordStatus::NeedsReview);
  CHECK(rc.minConfidence < 0.90);
}

TEST_CASE("parse failure always abstains") {
  ParseOutcome po;  // not parsed
  ValidationOutcome v;
  RecordConfidence rc = recordConfidence(po, v, {}, {});
  CHECK(rc.status == RecordStatus::Abstained);
  CHECK(rc.minConfidence == 0.0);
}

TEST_CASE("repaired json caps confidence below ok") {
  ConfidenceOptions opt;
  opt.okThreshold = 0.90;
  opt.repairedPenalty = 0.05;
  auto po = cleanParse();
  po.fields.repaired = true;
  ValidationOutcome v = validate(po.fields, invoiceSchema());
  RecordConfidence rc = recordConfidence(po, v, evidenceAllFound(), opt);
  CHECK(rc.status == RecordStatus::NeedsReview);
  CHECK(rc.minConfidence < 0.90);
}
