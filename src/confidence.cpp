#include "slotfill/confidence.hpp"

#include <algorithm>
#include <cmath>

namespace slotfill {

double fieldConfidence(const std::string& field, const std::vector<Issue>& issues,
                       bool valuePresent, bool evidenceFound,
                       const ConfidenceOptions& opt) {
  if (!valuePresent) return 0.0;
  double c = opt.baseline;
  for (const auto& i : issues) {
    if (!i.field.empty() && i.field != field) continue;
    // also match line-item prefixes, e.g. field "line_items[1].amount" vs
    // issue field "line_items[1].amount"
    if (i.severity == Severity::Error) c -= opt.issueErrorPenalty;
    else if (i.severity == Severity::Warning) c -= opt.issueWarningPenalty;
    else c -= opt.issueWarningPenalty * 0.5;
  }
  if (!evidenceFound) c -= opt.noEvidencePenalty;
  return std::max(0.0, std::min(1.0, c));
}

RecordConfidence recordConfidence(const ParseOutcome& parse,
                                  const ValidationOutcome& validation,
                                  const std::vector<FieldEvidence>& evidence,
                                  const ConfidenceOptions& opt) {
  RecordConfidence rc;
  // Hard abstention triggers: parse failure or any error-level validation issue.
  if (!parse.fields.parsed) {
    rc.status = RecordStatus::Abstained;
    rc.minConfidence = 0.0;
    rc.meanConfidence = 0.0;
    return rc;
  }
  if (!validation.ok()) {
    rc.status = RecordStatus::Abstained;
    return rc;
  }

  auto found = [&](const std::string& field) {
    for (const auto& e : evidence)
      if (e.field == field) return e.found;
    return false;
  };

  std::vector<double> requiredScores;
  std::vector<double> allScores;
  const ParsedFields& f = parse.fields;

  auto score = [&](const std::string& name, bool present) {
    double c = fieldConfidence(name, validation.issues, present, found(name), opt);
    allScores.push_back(c);
    return c;
  };

  // Required scalars.
  requiredScores.push_back(score("invoice_id", !f.invoice_id.empty()));
  requiredScores.push_back(score("issue_date", !f.issue_date.empty()));
  requiredScores.push_back(score("vendor_name", !f.vendor_name.empty()));
  requiredScores.push_back(score("currency", !f.currency.empty()));
  requiredScores.push_back(score("total", f.has_total));
  // Optional scalars.
  if (!f.due_date.empty()) allScores.push_back(score("due_date", true));
  if (!f.vendor_tax_id.empty()) allScores.push_back(score("vendor_tax_id", true));
  if (!f.po_number.empty()) allScores.push_back(score("po_number", true));
  if (f.has_subtotal) allScores.push_back(score("subtotal", true));
  if (f.has_tax) allScores.push_back(score("tax", true));
  if (!f.payment_terms.empty()) allScores.push_back(score("payment_terms", true));
  for (size_t i = 0; i < f.line_items.size(); ++i) {
    std::string pfx = "line_items[" + std::to_string(i) + "]";
    allScores.push_back(score(pfx + ".description", !f.line_items[i].description.empty()));
    if (f.line_items[i].has_quantity) allScores.push_back(score(pfx + ".quantity", true));
    if (f.line_items[i].has_unit_price) allScores.push_back(score(pfx + ".unit_price", true));
    if (f.line_items[i].has_amount) allScores.push_back(score(pfx + ".amount", true));
  }

  double mn = 1.0, total = 0.0;
  int count = 0;
  for (double c : requiredScores) { mn = std::min(mn, c); total += c; ++count; }
  for (double c : allScores) { total += c; ++count; }
  rc.minConfidence = mn;
  rc.meanConfidence = count > 0 ? total / count : 0.0;

  // Missing required fields force abstention.
  bool missingRequired = false;
  for (double c : requiredScores)
    if (c <= 0.0) missingRequired = true;
  if (missingRequired) {
    rc.status = RecordStatus::Abstained;
    return rc;
  }

  if (parse.fields.repaired) {
    // Repaired JSON means the model's output was malformed; the record must
    // not be presented as fully confident. Cap below the Ok threshold so a
    // human reviews it.
    for (double& c : requiredScores) c = std::max(0.0, c - opt.repairedPenalty);
    rc.minConfidence = std::min(*std::min_element(requiredScores.begin(), requiredScores.end()),
                                opt.okThreshold - 0.01);
  }

  if (rc.minConfidence >= opt.okThreshold && validation.issues.empty())
    rc.status = RecordStatus::Ok;
  else if (rc.minConfidence >= opt.needsReviewThreshold)
    rc.status = RecordStatus::NeedsReview;
  else
    rc.status = RecordStatus::Abstained;
  return rc;
}

}  // namespace slotfill
