#include "doctest/doctest.h"

#include "slotfill/validate.hpp"

using namespace slotfill;

namespace {

ParsedFields validFields() {
  ParsedFields f;
  f.parsed = true;
  f.invoice_id = "INV-1";
  f.issue_date = "2024-05-01";
  f.vendor_name = "Acme";
  f.currency = "USD";
  f.has_total = true;
  f.total = Money{129600, 2, "USD"};   // 1296.00
  f.has_subtotal = true;
  f.subtotal = Money{120000, 2, "USD"};  // 1200.00
  f.has_tax = true;
  f.tax = Money{9600, 2, "USD"};         // 96.00
  LineItem li;
  li.description = "Widget";
  li.has_quantity = true;
  li.quantity = 10;
  li.has_unit_price = true;
  li.unit_price = Money{12000, 2, "USD"};
  li.has_amount = true;
  li.amount = Money{120000, 2, "USD"};
  f.line_items.push_back(li);
  return f;
}

}  // namespace

TEST_CASE("consistent invoice passes") {
  Schema s = invoiceSchema();
  ValidationOutcome v = validate(validFields(), s);
  CHECK(v.ok());
  CHECK(v.issues.empty());
}

TEST_CASE("missing required fields flagged") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.invoice_id.clear();
  f.total = Money{};
  f.has_total = false;
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
  int missing = 0;
  for (const auto& i : v.issues)
    if (i.code == "MISSING_REQUIRED") ++missing;
  CHECK(missing == 2);
}

TEST_CASE("total mismatch becomes error when large, warning when small") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.total = Money{119600, 2, "USD"};  // 1196 vs 1296 -> 7.7% off -> error
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
  bool foundTotal = false;
  for (const auto& i : v.issues)
    if (i.code == "TOTAL_MISMATCH" && i.severity == Severity::Error) foundTotal = true;
  CHECK(foundTotal);

  ParsedFields g = validFields();
  g.total = Money{129699, 2, "USD"};  // off by 99 cents (tolerance 1 cent) -> warning
  ValidationOutcome v2 = validate(g, s);
  CHECK(v2.ok());  // warning only
  bool warned = false;
  for (const auto& i : v2.issues)
    if (i.code == "TOTAL_MISMATCH" && i.severity == Severity::Warning) warned = true;
  CHECK(warned);
}

TEST_CASE("line item math is checked") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.line_items[0].amount = Money{100000, 2, "USD"};  // 1000 vs 1200 -> 16% -> error
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
  bool found = false;
  for (const auto& i : v.issues)
    if (i.code == "LINE_ITEM_MATH" && i.severity == Severity::Error) found = true;
  CHECK(found);
}

TEST_CASE("invalid date and currency are errors") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.issue_date = "2024-13-45";
  f.currency = "DOLLAR";
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
  bool badDate = false, badCur = false;
  for (const auto& i : v.issues) {
    if (i.code == "INVALID_DATE") badDate = true;
    if (i.code == "INVALID_CURRENCY") badCur = true;
  }
  CHECK(badDate);
  CHECK(badCur);
}

TEST_CASE("line items not summing to subtotal are flagged") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.line_items[0].amount = Money{110000, 2, "USD"};  // 1100 vs subtotal 1200
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
  bool found = false;
  for (const auto& i : v.issues)
    if (i.code == "SUBTOTAL_MISMATCH") found = true;
  CHECK(found);
}

TEST_CASE("negative amounts are errors") {
  Schema s = invoiceSchema();
  ParsedFields f = validFields();
  f.line_items[0].amount = Money{-120000, 2, "USD"};
  ValidationOutcome v = validate(f, s);
  CHECK_FALSE(v.ok());
}
