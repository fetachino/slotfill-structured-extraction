// Integration tests: full pipeline over scripted model outputs.
#include "doctest/doctest.h"

#include "slotfill/model.hpp"
#include "slotfill/pipeline.hpp"

using namespace slotfill;
using nlohmann::json;

namespace {

Document makeDoc() {
  Document d;
  d.id = "inv-1";
  d.text =
      "Acme Supplies Ltd\n"
      "INVOICE INV-2041\n"
      "Date: 05/01/2024\n"
      "Due: 06/15/2024\n"
      "Vendor Tax ID: 98-7654321\n"
      "Subtotal: $1,200.00\n"
      "Tax (8%): $96.00\n"
      "Total: $1,296.00\n";
  return d;
}

}  // namespace

TEST_CASE("end to end: clean model output produces an ok record") {
  FixtureModel model({"{\"invoice_id\": \"INV-2041\", \"issue_date\": \"2024-05-01\", "
                      "\"due_date\": \"2024-06-15\", \"vendor_name\": \"Acme Supplies Ltd\", "
                      "\"vendor_tax_id\": \"98-7654321\", \"currency\": \"USD\", "
                      "\"subtotal\": 1200.00, \"tax\": 96.00, \"total\": 1296.00, "
                      "\"line_items\": []}"});
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));

  CHECK(rec["status"].get<std::string>() == "ok");
  CHECK(rec["fields"]["invoice_id"]["value"].get<std::string>() == "INV-2041");
  CHECK(rec["fields"]["total"]["value"].get<double>() == doctest::Approx(1296.0));
  CHECK(rec["fields"]["total"]["evidence"]["found"].get<bool>() == true);
  CHECK(rec["fields"]["total"]["evidence"]["line"].get<int>() == 8);
  CHECK(rec["missing"].empty());
  CHECK(rec["issues"].empty());
  CHECK(rec["meta"]["backend"].get<std::string>() == "fixture");
}

TEST_CASE("end to end: malformed model output abstains, never silently ok") {
  FixtureModel model({"I could not extract any fields from this document."});
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));
  CHECK(rec["status"].get<std::string>() == "abstained");
  bool parseFailed = false;
  for (const auto& i : rec["issues"])
    if (i["code"].get<std::string>() == "PARSE_FAILED") parseFailed = true;
  CHECK(parseFailed);
}

TEST_CASE("end to end: model timeout becomes an abstained record with MODEL_ERROR") {
  FixtureModel model;
  model.failWith("inference timed out after 120000ms");
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));
  CHECK(rec["status"].get<std::string>() == "abstained");
  bool modelError = false;
  for (const auto& i : rec["issues"])
    if (i["code"].get<std::string>() == "MODEL_ERROR") modelError = true;
  CHECK(modelError);
}

TEST_CASE("end to end: inconsistent totals downgrade to needs_review") {
  FixtureModel model({"{\"invoice_id\": \"INV-2041\", \"issue_date\": \"2024-05-01\", "
                      "\"vendor_name\": \"Acme Supplies Ltd\", \"currency\": \"USD\", "
                      "\"subtotal\": 1200.00, \"tax\": 96.00, \"total\": 1496.00, "
                      "\"line_items\": []}"});
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));
  // 200 discrepancy out of 1200 subtotal = 16% -> error -> abstained
  CHECK(rec["status"].get<std::string>() == "abstained");
  bool mismatch = false;
  for (const auto& i : rec["issues"])
    if (i["code"].get<std::string>() == "TOTAL_MISMATCH") mismatch = true;
  CHECK(mismatch);
}

TEST_CASE("end to end: missing required fields listed and abstained") {
  FixtureModel model({"{\"vendor_name\": \"Acme Supplies Ltd\", \"currency\": \"USD\", "
                      "\"total\": 100.0}"});
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));
  CHECK(rec["status"].get<std::string>() == "abstained");
  CHECK(rec["missing"].size() >= 2);  // invoice_id and issue_date
  bool hasInvoiceId = false;
  for (const auto& m : rec["missing"])
    if (m.get<std::string>() == "invoice_id") hasInvoiceId = true;
  CHECK(hasInvoiceId);
}

TEST_CASE("end to end: fields absent from the document get no evidence") {
  FixtureModel model({"{\"invoice_id\": \"INV-7777\", \"issue_date\": \"2024-05-01\", "
                      "\"vendor_name\": \"Acme Supplies Ltd\", \"currency\": \"USD\", "
                      "\"total\": 1296.00}"});
  PipelineConfig cfg;
  cfg.runId = "test";
  ExtractionPipeline p(invoiceSchema(), &model, cfg);
  json rec = p.extract(normalize(makeDoc()));
  // invoice id INV-7777 is not printed in the document -> no evidence -> lower
  // confidence, must not be Ok
  CHECK(rec["fields"]["invoice_id"]["evidence"]["found"].get<bool>() == false);
  CHECK(rec["status"].get<std::string>() != "ok");
}

TEST_CASE("prompt builder includes schema contract and document") {
  auto msgs = ExtractionPipeline::buildMessages(invoiceSchema(), "DOC TEXT", 0);
  CHECK(msgs.size() == 2);
  CHECK(msgs[0].role == "system");
  CHECK(msgs[0].content.find("invoice_id") != std::string::npos);
  CHECK(msgs[0].content.find("line_items") != std::string::npos);
  CHECK(msgs[0].content.find("Never guess") != std::string::npos);
  CHECK(msgs[1].content.find("DOC TEXT") != std::string::npos);
}
