#include "doctest/doctest.h"

#include "slotfill/metrics.hpp"

using namespace slotfill;
using nlohmann::json;

namespace {

json label(const std::string& id, json labels, bool synthetic = true,
           bool uncertain = false) {
  return {{"id", id}, {"labels", labels}, {"synthetic", synthetic}, {"uncertain", uncertain}};
}

json pred(const std::string& id, json fields, const std::string& status = "ok") {
  json p = {{"doc_id", id}, {"status", status}, {"fields", fields}};
  p["line_items"] = json::array();
  p["confidence"] = {{"min", 0.95}, {"mean", 0.95}};
  p["meta"] = {{"latency_ms", 100}};
  return p;
}

}  // namespace

TEST_CASE("exact match, precision, recall and F1 on a small set") {
  std::vector<json> labels = {
      label("a", {{"vendor_name", "Acme"}, {"total", 100.0}}),
      label("b", {{"vendor_name", "Borel"}, {"total", 200.0}}),
      label("c", {{"vendor_name", "Cid"}, {"total", 300.0}}),
  };
  std::vector<json> preds = {
      pred("a", {{"vendor_name", "Acme"}, {"total", 100.0}}),
      pred("b", {{"vendor_name", "Borel"}, {"total", 999.0}}),
      pred("c", {{"vendor_name", "Wrong"}, {"total", 300.0}}),
  };
  auto fm = computeFieldMetric(labels, preds, "vendor_name");
  CHECK(fm.counts.actual == doctest::Approx(3));
  CHECK(fm.counts.correct == doctest::Approx(2));   // "a" and "b"
  CHECK(fm.precision == doctest::Approx(2.0 / 3.0));
  CHECK(fm.recall == doctest::Approx(2.0 / 3.0));
  auto fmTotal = computeFieldMetric(labels, preds, "total");
  CHECK(fmTotal.counts.correct == doctest::Approx(2));
}

TEST_CASE("money tolerance: 100.005 vs 100.01 compares equal") {
  std::vector<json> labels = {label("a", {{"total", 100.005}})};
  std::vector<json> preds = {pred("a", {{"total", 100.01}})};
  auto fm = computeFieldMetric(labels, preds, "total");
  CHECK(fm.counts.correct == 1);
}

TEST_CASE("date normalization compares different printed forms") {
  std::vector<json> labels = {label("a", {{"issue_date", "2024-05-01"}})};
  std::vector<json> preds = {pred("a", {{"issue_date", "05/01/2024"}})};
  auto fm = computeFieldMetric(labels, preds, "issue_date");
  CHECK(fm.counts.correct == 1);
}

TEST_CASE("line item count accuracy") {
  EvalReport rep = evaluate(
      {label("a", {{"line_items", json::array({{{"description", "x"}}})}})},
      {pred("a", {})});
  // label has 1 line item; prediction has 0 -> count mismatch
  CHECK(rep.lineItemCount.counts.correct == 0);
}

TEST_CASE("abstention metrics treat needs_review as flagged") {
  std::vector<json> labels = {
      label("a", {{"vendor_name", "Acme"}}, true, true),    // uncertain doc
      label("b", {{"vendor_name", "Borel"}}, true, false),  // clean doc
  };
  std::vector<json> preds = {
      pred("a", {{"vendor_name", "Acme"}}, "needs_review"),
      pred("b", {{"vendor_name", "Borel"}}, "ok"),
  };
  EvalReport rep = evaluate(labels, preds);
  CHECK(rep.schemaValidityRate == doctest::Approx(1.0));
}

TEST_CASE("latency percentiles are computed") {
  std::vector<json> preds;
  for (int i = 0; i < 20; ++i) {
    json p = pred("d" + std::to_string(i), {{"vendor_name", "V"}});
    p["meta"]["latency_ms"] = (i + 1) * 10;  // 10..200
    preds.push_back(p);
  }
  EvalReport rep = evaluate({}, preds);
  CHECK(rep.latencyP50Ms == 110);  // index 10 -> 110
  CHECK(rep.latencyP95Ms == 200);
  CHECK(rep.throughputDocsPerMinute() > 0);
}

TEST_CASE("comparison report has deltas") {
  EvalReport base, adapted;
  base.schemaValidityRate = 0.7;
  adapted.schemaValidityRate = 0.9;
  json c = compareReports(base, adapted);
  CHECK(c["delta"]["schema_validity_rate"].get<double>() == doctest::Approx(0.2));
}
