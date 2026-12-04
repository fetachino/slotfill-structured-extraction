#include "doctest/doctest.h"

#include "slotfill/parser.hpp"

using namespace slotfill;

TEST_CASE("clean JSON parses fully") {
  Schema s = invoiceSchema();
  std::string raw = R"({
    "invoice_id": "INV-2041",
    "issue_date": "2024-05-01",
    "vendor_name": "Acme Supplies",
    "currency": "usd",
    "subtotal": 1200.0,
    "tax": 96.0,
    "total": 1296.0,
    "line_items": [
      {"description": "Widget", "quantity": 10, "unit_price": 120.0, "amount": 1200.0}
    ]
  })";
  ParseOutcome po = parseModelOutput(raw, s);
  CHECK(po.fields.parsed);
  CHECK_FALSE(po.fields.repaired);
  CHECK(po.ok());
  CHECK(po.fields.invoice_id == "INV-2041");
  CHECK(po.fields.currency == "USD");  // uppercased
  CHECK(po.fields.has_subtotal);
  CHECK(po.fields.subtotal.major() == doctest::Approx(1200.0));
  CHECK(po.fields.line_items.size() == 1);
  CHECK(po.fields.line_items[0].quantity == doctest::Approx(10.0));
}

TEST_CASE("markdown fences and prose are stripped") {
  Schema s = invoiceSchema();
  std::string raw = "Here is the extraction:\n```json\n{\"invoice_id\": \"X1\", "
                    "\"vendor_name\": \"V\", \"total\": 10.5}\n```\nDone.";
  ParseOutcome po = parseModelOutput(raw, s);
  CHECK(po.fields.parsed);
  CHECK(po.fields.invoice_id == "X1");
  CHECK(po.fields.total.major() == doctest::Approx(10.5));
}

TEST_CASE("malformed JSON with trailing comma is repaired and flagged") {
  Schema s = invoiceSchema();
  std::string raw = "{\"invoice_id\": \"X2\", \"vendor_name\": \"V\", \"total\": 5.0,}";
  ParseOutcome po = parseModelOutput(raw, s);
  CHECK(po.fields.parsed);
  CHECK(po.fields.repaired);
  CHECK(po.fields.invoice_id == "X2");
}

TEST_CASE("truncated JSON is closed best-effort") {
  Schema s = invoiceSchema();
  std::string raw = "{\"invoice_id\": \"X3\", \"vendor_name\": \"Vendor Nine";
  ParseOutcome po = parseModelOutput(raw, s);
  CHECK(po.fields.parsed);
  CHECK(po.fields.invoice_id == "X3");
}

TEST_CASE("no JSON at all is a parse failure") {
  Schema s = invoiceSchema();
  ParseOutcome po = parseModelOutput("I could not find any invoice data.", s);
  CHECK_FALSE(po.fields.parsed);
  CHECK_FALSE(po.ok());
  bool hasParseFail = false;
  for (const auto& i : po.issues)
    if (i.code == "PARSE_FAILED") hasParseFail = true;
  CHECK(hasParseFail);
}

TEST_CASE("unparseable garbage does not crash") {
  Schema s = invoiceSchema();
  ParseOutcome po = parseModelOutput("}{ ][ \" {", s);
  CHECK_FALSE(po.fields.parsed);
}

TEST_CASE("money formats parse") {
  Schema s = invoiceSchema();
  auto po = parseModelOutput(
      R"({"invoice_id":"A","vendor_name":"V","total":"$1,234.56"})", s);
  CHECK(po.fields.total.major() == doctest::Approx(1234.56));
  auto po2 = parseModelOutput(
      R"({"invoice_id":"A","vendor_name":"V","total":"EUR 1.234,56"})", s);
  CHECK(po2.fields.total.major() == doctest::Approx(1234.56));
  auto po3 = parseModelOutput(
      R"({"invoice_id":"A","vendor_name":"V","total":"1 234,56"})", s);
  CHECK(po3.fields.total.major() == doctest::Approx(1234.56));
}

TEST_CASE("wrong types produce INVALID_TYPE errors") {
  Schema s = invoiceSchema();
  auto po = parseModelOutput(
      R"({"invoice_id": 42, "vendor_name": ["Acme"], "total": "abc"})", s);
  CHECK(po.fields.parsed);
  CHECK_FALSE(po.ok());
  int invalidTypes = 0;
  for (const auto& i : po.issues)
    if (i.code == "INVALID_TYPE") ++invalidTypes;
  CHECK(invalidTypes >= 2);
}

TEST_CASE("abstain json parses as empty fields") {
  Schema s = invoiceSchema();
  auto po = parseModelOutput(R"({"abstain": true, "reason": "no invoice"})", s);
  CHECK(po.fields.parsed);
  CHECK(po.fields.invoice_id.empty());
}
