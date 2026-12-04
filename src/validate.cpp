#include "slotfill/validate.hpp"

#include <cmath>

#include "slotfill/money_date.hpp"

namespace slotfill {

namespace {

bool closeEnough(const Money& a, const Money& b, double tolMajor) {
  double diff = std::fabs(a.major() - b.major());
  return diff <= tolMajor + 1e-9;
}

bool nearZero(const Money& m) { return m.minorUnits == 0; }

}  // namespace

ValidationOutcome validate(const ParsedFields& f, const Schema& schema,
                           const ValidationOptions& opt) {
  ValidationOutcome v;
  std::vector<Issue>& issues = v.issues;

  // --- required fields ---
  for (const auto& spec : schema.scalar_fields) {
    if (!spec.required) continue;
    bool present = false;
    if (spec.name == "invoice_id") present = !f.invoice_id.empty();
    else if (spec.name == "issue_date") present = !f.issue_date.empty();
    else if (spec.name == "vendor_name") present = !f.vendor_name.empty();
    else if (spec.name == "currency") present = !f.currency.empty();
    else if (spec.name == "total") present = f.has_total;
    if (!present) {
      Issue i;
      i.field = spec.name;
      i.code = "MISSING_REQUIRED";
      i.severity = Severity::Error;
      i.message = "required field not present in document";
      issues.push_back(i);
    }
  }

  // --- date validity ---
  auto checkDate = [&](const std::string& name, const std::string& value) {
    if (value.empty()) return;
    auto iso = parseDateToIso(value);
    if (!iso) {
      Issue i;
      i.field = name;
      i.code = "INVALID_DATE";
      i.severity = Severity::Error;
      i.message = "cannot parse date: " + value;
      issues.push_back(i);
    }
  };
  checkDate("issue_date", f.issue_date);
  checkDate("due_date", f.due_date);

  // --- currency validity ---
  if (!f.currency.empty() && f.currency.size() != 3) {
    Issue i;
    i.field = "currency";
    i.code = "INVALID_CURRENCY";
    i.severity = Severity::Error;
    i.message = "currency must be a 3-letter ISO 4217 code: " + f.currency;
    issues.push_back(i);
  }

  // --- money consistency ---
  if (f.has_total && f.has_subtotal && f.has_tax) {
    Money expected;
    expected.scale = 2;
    expected.minorUnits = f.subtotal.minorUnits + f.tax.minorUnits;
    double diff = std::fabs(f.total.major() - expected.major());
    if (diff > opt.moneyTolerance + 1e-9) {
      // Escalate to error when the discrepancy is a meaningful fraction.
      bool escalate = f.subtotal.major() > 0 &&
                      diff / std::max(1.0, std::fabs(f.subtotal.major())) > opt.errorFraction;
      Issue i;
      i.field = "total";
      i.code = "TOTAL_MISMATCH";
      i.severity = escalate ? Severity::Error : Severity::Warning;
      i.message = "total does not equal subtotal + tax";
      issues.push_back(i);
    }
  }

  if (f.has_total && f.has_subtotal && !f.has_tax) {
    if (f.total.minorUnits < f.subtotal.minorUnits) {
      Issue i;
      i.field = "total";
      i.code = "TOTAL_BELOW_SUBTOTAL";
      i.severity = Severity::Warning;
      i.message = "total is less than subtotal with no tax reported";
      issues.push_back(i);
    }
  }

  // --- line items ---
  if (!f.line_items.empty()) {
    Money sum;
    sum.scale = 2;
    bool allAmounts = true;
    for (size_t idx = 0; idx < f.line_items.size(); ++idx) {
      const LineItem& li = f.line_items[idx];
      std::string prefix = "line_items[" + std::to_string(idx) + "]";
      if (li.description.empty()) {
        Issue i;
        i.field = prefix + ".description";
        i.code = "MISSING_REQUIRED";
        i.severity = Severity::Error;
        i.message = "line item description is empty";
        issues.push_back(i);
      }
      if (li.has_quantity && li.quantity < 0) {
        Issue i;
        i.field = prefix + ".quantity";
        i.code = "NEGATIVE_VALUE";
        i.severity = Severity::Error;
        i.message = "line item quantity is negative";
        issues.push_back(i);
      }
      if (li.has_quantity && li.has_unit_price && li.has_amount) {
        double expectedAmt = li.quantity * li.unit_price.major();
        if (std::fabs(li.amount.major() - expectedAmt) > opt.moneyTolerance + 1e-6) {
          bool escalate = std::fabs(li.amount.major()) > 0 &&
                          std::fabs(li.amount.major() - expectedAmt) /
                                  std::max(1.0, std::fabs(expectedAmt)) >
                              opt.errorFraction;
          Issue i;
          i.field = prefix + ".amount";
          i.code = "LINE_ITEM_MATH";
          i.severity = escalate ? Severity::Error : Severity::Warning;
          i.message = "amount != quantity * unit_price";
          issues.push_back(i);
        }
      }
      if (li.has_amount) sum.minorUnits += li.amount.minorUnits;
      else allAmounts = false;
      if (li.has_amount && li.amount.minorUnits < 0) {
        Issue i;
        i.field = prefix + ".amount";
        i.code = "NEGATIVE_VALUE";
        i.severity = Severity::Error;
        i.message = "line item amount is negative";
        issues.push_back(i);
      }
    }
    // line item sum vs subtotal
    if (allAmounts && f.has_subtotal) {
      double diff = std::fabs(sum.major() - f.subtotal.major());
      if (diff > opt.moneyTolerance + 1e-9) {
        bool escalate = f.subtotal.major() > 0 &&
                        diff / std::max(1.0, std::fabs(f.subtotal.major())) >
                            opt.errorFraction;
        Issue i;
        i.field = "subtotal";
        i.code = "SUBTOTAL_MISMATCH";
        i.severity = escalate ? Severity::Error : Severity::Warning;
        i.message = "line items do not sum to subtotal";
        issues.push_back(i);
      }
    }
  }

  // --- currency consistency across amounts ---
  // Currency is extracted once per invoice; per-amount currencies do not exist
  // in the schema, but the model may prefix currencies into values that
  // disagree with the header currency. Check prefixes in raw values via money
  // forms is not possible post-parse; instead the parser keeps currency in
  // Money.currency only when present. Compare any populated ones.
  for (const Money* m : {&f.subtotal, &f.tax, &f.total}) {
    bool present = (m == &f.subtotal && f.has_subtotal) ||
                   (m == &f.tax && f.has_tax) || (m == &f.total && f.has_total);
    if (!present) continue;
    if (!m->currency.empty() && !f.currency.empty() &&
        m->currency != f.currency) {
      Issue i;
      i.field = "currency";
      i.code = "CURRENCY_MISMATCH";
      i.severity = Severity::Warning;
      i.message = "amount annotated with " + m->currency + " but currency is " + f.currency;
      issues.push_back(i);
    }
  }
  return v;
}

}  // namespace slotfill
