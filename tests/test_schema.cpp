#include "doctest/doctest.h"

#include "slotfill/schema.hpp"

using namespace slotfill;

TEST_CASE("invoice schema has required fields") {
  Schema s = invoiceSchema();
  CHECK(s.name == "invoice/v1");
  const FieldSpec* id = s.findScalar("invoice_id");
  REQUIRE(id != nullptr);
  CHECK(id->required);
  CHECK(s.findScalar("total") != nullptr);
  CHECK(s.findScalar("total")->required);
  CHECK(s.findScalar("vendor_name") != nullptr);
  CHECK(s.findScalar("currency") != nullptr);
  // optional fields
  CHECK(s.findScalar("due_date") != nullptr);
  CHECK_FALSE(s.findScalar("due_date")->required);
  CHECK(s.findScalar("unknown_field") == nullptr);
}

TEST_CASE("line item fields exist") {
  Schema s = invoiceSchema();
  CHECK(s.findLineItemField("description") != nullptr);
  CHECK(s.findLineItemField("amount") != nullptr);
  CHECK(s.findLineItemField("quantity") != nullptr);
  CHECK(s.findLineItemField("unit_price") != nullptr);
  CHECK(s.findLineItemField("nope") == nullptr);
}
