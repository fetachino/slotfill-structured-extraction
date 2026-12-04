#include "doctest/doctest.h"

#include "slotfill/evidence.hpp"

using namespace slotfill;

namespace {

NormalizedDocument doc() {
  Document d;
  d.id = "t";
  d.text =
      "Acme Supplies Ltd\n"
      "INVOICE INV-2041\n"
      "Date: 05/01/2024\n"
      "Total: $1,296.00\n"
      "Vendor Tax ID: 98-7654321\n";
  return normalize(d);
}

}  // namespace

TEST_CASE("string evidence found with line and original offsets") {
  NormalizedDocument n = doc();
  FieldEvidence ev = locateString(n, "vendor_name", "Acme Supplies Ltd");
  CHECK(ev.found);
  CHECK(ev.span.line == 1);
  CHECK(ev.span.originalStart == 0);
  CHECK(ev.span.quote.find("Acme") != std::string::npos);
}

TEST_CASE("money evidence matches formatted form") {
  NormalizedDocument n = doc();
  Money m{129600, 2, "USD"};
  FieldEvidence ev = locateMoney(n, "total", m);
  CHECK(ev.found);
  CHECK(ev.matchedForm.find("1,296.00") != std::string::npos);
}

TEST_CASE("date evidence matches printed form") {
  NormalizedDocument n = doc();
  FieldEvidence ev = locateDate(n, "issue_date", "2024-05-01");
  CHECK(ev.found);
  CHECK(ev.matchedForm == "05/01/2024");
}

TEST_CASE("missing values are not found and never fabricated") {
  NormalizedDocument n = doc();
  FieldEvidence ev = locateString(n, "po_number", "PO-9999");
  CHECK_FALSE(ev.found);
  FieldEvidence ev2 = locateMoney(n, "total", Money{99999, 2, "USD"});
  CHECK_FALSE(ev2.found);
}

TEST_CASE("evidence survives normalization offsets") {
  Document d;
  d.id = "t";
  d.text = "Vendor:\xE2\x82\xAC Acme Corp\r\nTotal 5";
  NormalizedDocument n = normalize(d);
  FieldEvidence ev = locateString(n, "vendor_name", "Acme Corp");
  CHECK(ev.found);
  // The € was folded into EUR, so original offset is not linear; make sure it
  // still points inside the original text.
  CHECK(ev.span.originalStart < (int)d.text.size());
  CHECK(ev.span.originalStart >= 0);
  CHECK(ev.span.line >= 1);
}

TEST_CASE("non-numeric 10-char date strings never throw in evidence") {
  NormalizedDocument n = doc();
  // Regression: dateForms used to std::stoi non-numeric 10-char values.
  FieldEvidence ev = locateDate(n, "issue_date", "N/A/2024/5");
  CHECK_FALSE(ev.found);
  FieldEvidence ev2 = locateDate(n, "issue_date", "not-a-date");
  CHECK_FALSE(ev2.found);
}
