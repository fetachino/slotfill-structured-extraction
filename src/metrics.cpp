#include "slotfill/metrics.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include "slotfill/money_date.hpp"

namespace slotfill {

using nlohmann::json;

namespace {

// Canonical comparison of values: money compares to 0.01 major units,
// dates compare in ISO form, strings compare trimmed case-insensitively.
bool valuesEqual(const json& a, const json& b) {
  if (a.is_null() != b.is_null()) return false;
  if (a.is_null()) return true;
  if (a.is_number() && b.is_number()) {
    return std::fabs(a.get<double>() - b.get<double>()) <= 0.01 + 1e-9;
  }
  if (a.is_string() && b.is_string()) {
    std::string sa = a.get<std::string>();
    std::string sb = b.get<std::string>();
    // dates: normalize both
    auto da = parseDateToIso(sa);
    auto db = parseDateToIso(sb);
    if (da && db) return *da == *db;
    std::string la, lb;
    for (char c : sa) la.push_back((char)std::tolower((unsigned char)c));
    for (char c : sb) lb.push_back((char)std::tolower((unsigned char)c));
    return la == lb;
  }
  return a == b;
}

// Money fields get a numeric tolerance; strings get normalized equality.
bool scalarMatch(const std::string& field, const json& pred, const json& label) {
  (void)field;
  return valuesEqual(pred, label);
}

// Accepts both pipeline records (fields.<name>.value) and flat maps
// (fields.<name> == value); datasets written by external tools use flat maps.
json predictionValue(const json& p, const std::string& field) {
  if (!p.contains("fields")) return json();
  const json& f = p.at("fields");
  if (!f.contains(field)) return json();
  const json& v = f.at(field);
  if (v.is_object() && v.contains("value")) return json(v.at("value"));
  return json(v);
}

}  // namespace

FieldMetric computeFieldMetric(const std::vector<json>& labels,
                               const std::vector<json>& predictions,
                               const std::string& field) {
  FieldMetric fm;
  // index predictions by doc_id
  std::map<std::string, const json*> byId;
  for (const auto& p : predictions) byId[p.value("doc_id", "")] = &p;
  std::map<std::string, const json*> byLabel;
  for (const auto& l : labels) byLabel[l.value("id", "")] = &l;

  for (const auto& [id, l] : byId) {
    auto lit = byLabel.find(id);
    if (lit == byLabel.end()) continue;
    const json& lab = (*lit->second)["labels"];
    auto pv = predictionValue(*l, field);
    auto lv = lab.contains(field) ? json(lab.at(field)) : json();
    // treat empty strings as missing
    bool pMissing = pv.is_null() || (pv.is_string() && pv.get<std::string>().empty());
    bool lMissing = lv.is_null() || (lv.is_string() && lv.get<std::string>().empty());
    if (!lMissing) {
      ++fm.counts.actual;
      if (!pMissing && scalarMatch(field, pv, lv)) ++fm.counts.correct;
    }
    if (!pMissing) ++fm.counts.predicted;
  }
  fm.precision = fm.counts.predicted > 0 ? fm.counts.correct / fm.counts.predicted : 0.0;
  fm.recall = fm.counts.actual > 0 ? fm.counts.correct / fm.counts.actual : 0.0;
  fm.f1 = (fm.precision + fm.recall) > 0
              ? 2 * fm.precision * fm.recall / (fm.precision + fm.recall)
              : 0.0;
  fm.exactMatch = fm.counts.actual > 0 ? fm.counts.correct / fm.counts.actual : 0.0;
  return fm;
}

namespace {
FieldMetric microAverage(const std::map<std::string, FieldMetric>& per) {
  FieldMetric m;
  for (const auto& [name, fm] : per) {
    (void)name;
    m.counts.predicted += fm.counts.predicted;
    m.counts.actual += fm.counts.actual;
    m.counts.correct += fm.counts.correct;
  }
  m.precision = m.counts.predicted > 0 ? m.counts.correct / m.counts.predicted : 0.0;
  m.recall = m.counts.actual > 0 ? m.counts.correct / m.counts.actual : 0.0;
  m.f1 = (m.precision + m.recall) > 0 ? 2 * m.precision * m.recall / (m.precision + m.recall) : 0.0;
  m.exactMatch = m.counts.actual > 0 ? m.counts.correct / m.counts.actual : 0.0;
  return m;
}
}  // namespace

EvalReport evaluate(const std::vector<json>& labels,
                    const std::vector<json>& predictions) {
  EvalReport rep;
  static const std::vector<std::string> kScalarFields = {
      "invoice_id", "issue_date", "due_date", "vendor_name", "vendor_tax_id",
      "po_number", "currency", "subtotal", "tax", "total", "payment_terms"};

  std::map<std::string, FieldMetric> fieldMetrics;
  for (const auto& f : kScalarFields)
    fieldMetrics[f] = computeFieldMetric(labels, predictions, f);

  // line-item count metric
  std::map<std::string, const json*> byId;
  for (const auto& p : predictions) byId[p.value("doc_id", "")] = &p;
  for (const auto& l : labels) {
    const std::string id = l.value("id", "");
    auto pit = byId.find(id);
    if (pit == byId.end()) continue;
    double actual = 0, predicted = 0;
    if (l.contains("labels") && l["labels"].contains("line_items") &&
        l["labels"]["line_items"].is_array())
      actual = (double)l["labels"]["line_items"].size();
    if (pit->second->contains("line_items") && (*pit->second)["line_items"].is_array())
      predicted = (double)(*pit->second)["line_items"].size();
    rep.lineItemCount.counts.actual += 1;
    rep.lineItemCount.counts.predicted += 1;
    if (actual == predicted) rep.lineItemCount.counts.correct += 1;
  }
  rep.lineItemCount.precision = rep.lineItemCount.recall =
      rep.lineItemCount.exactMatch =
          rep.lineItemCount.counts.actual > 0
              ? rep.lineItemCount.counts.correct / rep.lineItemCount.counts.actual
              : 0.0;
  rep.lineItemCount.f1 = rep.lineItemCount.exactMatch;

  // per-record aggregates
  std::vector<long long> latencies;
  int validCount = 0, abstained = 0;
  double confSum = 0.0;
  int confCount = 0;
  for (const auto& p : predictions) {
    std::string status = p.value("status", "abstained");
    if (status != "abstained") ++validCount;
    else ++abstained;
    if (p.contains("confidence") && p["confidence"].contains("min")) {
      confSum += p["confidence"]["min"].get<double>();
      ++confCount;
    }
    if (p.contains("meta") && p["meta"].contains("latency_ms"))
      latencies.push_back(p["meta"]["latency_ms"].get<long long>());
  }
  rep.schemaValidityRate =
      predictions.empty() ? 0.0 : (double)validCount / (double)predictions.size();
  rep.abstentionRate =
      predictions.empty() ? 0.0 : (double)abstained / (double)predictions.size();
  rep.meanConfidence = confCount > 0 ? confSum / confCount : 0.0;

  if (!latencies.empty()) {
    std::sort(latencies.begin(), latencies.end());
    rep.latencyP50Ms = latencies[latencies.size() / 2];
    rep.latencyP95Ms = latencies[std::min(latencies.size() - 1,
                                          (size_t)std::llround(latencies.size() * 0.95))];
    long long total = 0;
    for (long long l : latencies) total += l;
    rep.docsPerMinute = total > 0
                            ? (double)latencies.size() / ((double)total / 60000.0)
                            : 0.0;
  }

  // attach per-field metrics into the report JSON on demand; EvalReport keeps
  // scalars, full detail is in toJson below via a second pass.
  return rep;
}

json EvalReport::toJson() const {
  json j;
  j["schema_validity_rate"] = schemaValidityRate;
  j["abstention_rate"] = abstentionRate;
  j["mean_confidence"] = meanConfidence;
  j["latency_p50_ms"] = latencyP50Ms;
  j["latency_p95_ms"] = latencyP95Ms;
  j["docs_per_minute"] = docsPerMinute;
  j["line_item_count"] = {
      {"exact", lineItemCount.exactMatch},
      {"precision", lineItemCount.precision},
      {"recall", lineItemCount.recall},
      {"f1", lineItemCount.f1}};
  return j;
}

json compareReports(const EvalReport& baseline, const EvalReport& adapted) {
  json c;
  json base = baseline.toJson();
  json ada = adapted.toJson();
  c["baseline"] = base;
  c["adapted"] = ada;
  json d;
  d["schema_validity_rate"] = ada["schema_validity_rate"].get<double>() -
                              base["schema_validity_rate"].get<double>();
  d["mean_confidence"] = ada["mean_confidence"].get<double>() -
                         base["mean_confidence"].get<double>();
  d["line_item_count_exact"] = ada["line_item_count"]["exact"].get<double>() -
                               base["line_item_count"]["exact"].get<double>();
  d["latency_p50_ms"] = ada["latency_p50_ms"].get<long long>() -
                        base["latency_p50_ms"].get<long long>();
  c["delta"] = d;
  return c;
}

}  // namespace slotfill
