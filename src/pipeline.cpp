#include "slotfill/pipeline.hpp"

#include "slotfill/money_date.hpp"
#include <cstdio>

namespace slotfill {

using nlohmann::json;

namespace {

std::string fieldTypePrompt(FieldType t) {
  switch (t) {
    case FieldType::String: return "string";
    case FieldType::Date: return "date in YYYY-MM-DD format";
    case FieldType::Money: return "number in major currency units";
    case FieldType::Number: return "number";
    case FieldType::Integer: return "integer";
  }
  return "string";
}

std::string moneyFieldTypePrompt() { return "number in major currency units"; }

}  // namespace

std::vector<ChatMessage> ExtractionPipeline::buildMessages(const Schema& schema,
                                                           const std::string& documentText,
                                                           int fewShotExamples) {
  std::string fieldLines;
  for (const auto& f : schema.scalar_fields) {
    fieldLines += "- \"" + f.name + "\": " + fieldTypePrompt(f.type);
    fieldLines += f.required ? " (required)" : " (optional, omit if not present)";
    fieldLines += " — " + f.description + "\n";
  }
  std::string itemLines;
  for (const auto& f : schema.line_item_fields) {
    itemLines += "    - \"" + f.name + "\": " + fieldTypePrompt(f.type) + " — " + f.description + "\n";
  }

  std::string sys =
      "You are an invoice data extraction engine. You read invoice text and "
      "return one JSON object and nothing else.\n"
      "Rules:\n"
      "1. Output a single JSON object with the fields listed below.\n"
      "2. Omit a field entirely when it is not present in the document. Never "
      "guess or invent values.\n"
      "3. Use null only when the field must appear for schema reasons.\n"
      "4. Copy numbers exactly as printed. Do not convert currencies.\n"
      "5. Dates must be YYYY-MM-DD.\n\n"
      "Fields:\n" +
      fieldLines +
      "\n\"line_items\" is an array of objects, one per invoice line, with:\n" +
      itemLines +
      "\nIf the document is not an invoice, or no invoice identifier and total "
      "can be found, return {\"abstain\": true, \"reason\": \"...\"}.";

  std::vector<ChatMessage> messages;
  messages.push_back({"system", sys});
  messages.push_back({"user", "Invoice document:\n---\n" + documentText + "\n---\nReturn the JSON object now."});
  (void)fewShotExamples;
  return messages;
}

ExtractionPipeline::ExtractionPipeline(Schema schema, IModel* model, PipelineConfig config)
    : schema_(std::move(schema)), model_(model), config_(config) {}

nlohmann::json ExtractionPipeline::extract(const NormalizedDocument& doc) const {
  auto messages = buildMessages(schema_, doc.text, config_.fewShotExamples);
  GenResult gen = model_->chat(messages, config_.gen);
  ModelInfo info = model_->info();

  ParseOutcome po;
  if (!gen.ok) {
    Issue i;
    i.code = "MODEL_ERROR";
    i.severity = Severity::Error;
    i.message = "model call failed: " + gen.error;
    po.issues.push_back(i);
  } else {
    po = parseModelOutput(gen.text, schema_);
  }

  // Abstain when the model itself said it cannot extract.
  if (gen.ok) {
    std::string t = gen.text;
    if (t.find("\"abstain\"") != std::string::npos && t.find("true") != std::string::npos) {
      // let parser+validator run; abstain JSON will fail required fields anyway
    }
  }

  ValidationOutcome vo = validate(po.fields, schema_, config_.validation);
  std::vector<FieldEvidence> evidence = buildEvidence(doc, po.fields);
  RecordConfidence rc = recordConfidence(po, vo, evidence, config_.confidence);

  // Record-level abstention on abstain JSON.
  if (gen.ok && gen.text.find("\"abstain\"") != std::string::npos &&
      gen.text.find("true") != std::string::npos &&
      gen.text.find("vendor_name") == std::string::npos &&
      gen.text.find("invoice_id") == std::string::npos) {
    Issue i;
    i.code = "MODEL_ABSTAINED";
    i.severity = Severity::Info;
    i.message = "model reported the document is not extractable as an invoice";
    vo.issues.push_back(i);
    rc.status = RecordStatus::Abstained;
  }

  return recordToJson(doc.id, po.fields, po, vo, rc, evidence, gen, info, config_);
}

nlohmann::json recordToJson(const std::string& docId, const ParsedFields& parsed,
                            const ParseOutcome& parseOutcome,
                            const ValidationOutcome& validation,
                            const RecordConfidence& confidence,
                            const std::vector<FieldEvidence>& evidence,
                            const GenResult& gen, const ModelInfo& modelInfo,
                            const PipelineConfig& config) {
  json rec;
  rec["doc_id"] = docId;
  rec["status"] = recordStatusName(confidence.status);

  auto evidenceFor = [&](const std::string& field) -> json {
    for (const auto& e : evidence) {
      if (e.field != field) continue;
      json ev;
      ev["found"] = e.found;
      if (e.found) {
        ev["line"] = e.span.line;
        ev["start"] = e.span.originalStart;
        ev["end"] = e.span.originalEnd;
        ev["quote"] = e.span.quote;
        ev["matched_form"] = e.matchedForm;
      }
      return ev;
    }
    json ev;
    ev["found"] = false;
    return ev;
  };

  auto fieldOf = [&](const std::string& name, const json& value, double conf) {
    json f;
    if (value.is_null()) f["value"] = nullptr;
    else f["value"] = value;
    f["confidence"] = conf;
    f["evidence"] = evidenceFor(name);
    return f;
  };

  json fields;
  auto conf = [&](const std::string& name, bool present) {
    bool found = false;
    for (const auto& e : evidence)
      if (e.field == name && e.found) found = true;
    return fieldConfidence(name, validation.issues, present, found, config.confidence);
  };
  json nullv = nullptr;
  fields["invoice_id"] = fieldOf("invoice_id", parsed.invoice_id.empty() ? json(nullptr) : json(parsed.invoice_id),
                                 conf("invoice_id", !parsed.invoice_id.empty()));
  fields["vendor_name"] = fieldOf("vendor_name", parsed.vendor_name.empty() ? json(nullptr) : json(parsed.vendor_name),
                                  conf("vendor_name", !parsed.vendor_name.empty()));
  fields["issue_date"] = fieldOf("issue_date", parsed.issue_date.empty() ? json(nullptr) : json(parsed.issue_date),
                                 conf("issue_date", !parsed.issue_date.empty()));
  fields["due_date"] = fieldOf("due_date", parsed.due_date.empty() ? json(nullptr) : json(parsed.due_date),
                               conf("due_date", !parsed.due_date.empty()));
  fields["vendor_tax_id"] = fieldOf("vendor_tax_id", parsed.vendor_tax_id.empty() ? json(nullptr) : json(parsed.vendor_tax_id),
                                    conf("vendor_tax_id", !parsed.vendor_tax_id.empty()));
  fields["po_number"] = fieldOf("po_number", parsed.po_number.empty() ? json(nullptr) : json(parsed.po_number),
                                conf("po_number", !parsed.po_number.empty()));
  fields["currency"] = fieldOf("currency", parsed.currency.empty() ? json(nullptr) : json(parsed.currency),
                               conf("currency", !parsed.currency.empty()));
  fields["payment_terms"] = fieldOf("payment_terms", parsed.payment_terms.empty() ? json(nullptr) : json(parsed.payment_terms),
                                    conf("payment_terms", !parsed.payment_terms.empty()));
  auto moneyOf = [&](const std::string& name, bool has, const Money& m) {
    if (!has) return fieldOf(name, nullv, conf(name, false));
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", m.major());
    json v = std::stod(buf);
    return fieldOf(name, v, conf(name, true));
  };
  fields["subtotal"] = moneyOf("subtotal", parsed.has_subtotal, parsed.subtotal);
  fields["tax"] = moneyOf("tax", parsed.has_tax, parsed.tax);
  fields["total"] = moneyOf("total", parsed.has_total, parsed.total);

  json items = json::array();
  for (size_t i = 0; i < parsed.line_items.size(); ++i) {
    const LineItem& li = parsed.line_items[i];
    std::string pfx = "line_items[" + std::to_string(i) + "]";
    json it;
    it["description"] = fieldOf(pfx + ".description",
                                li.description.empty() ? json(nullptr) : json(li.description),
                                conf(pfx + ".description", !li.description.empty()));
    if (li.has_quantity) {
      it["quantity"] = fieldOf(pfx + ".quantity", li.quantity, conf(pfx + ".quantity", true));
    } else {
      it["quantity"] = fieldOf(pfx + ".quantity", nullv, conf(pfx + ".quantity", false));
    }
    auto moneyItem = [&](const std::string& fname, bool has, const Money& m) {
      if (!has) return fieldOf(fname, nullv, conf(fname, false));
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.2f", m.major());
      json v = std::stod(buf);
      return fieldOf(fname, v, conf(fname, true));
    };
    it["unit_price"] = moneyItem(pfx + ".unit_price", li.has_unit_price, li.unit_price);
    it["amount"] = moneyItem(pfx + ".amount", li.has_amount, li.amount);
    items.push_back(it);
  }
  rec["line_items"] = items;
  rec["fields"] = fields;

  json issuesArr = json::array();
  auto pushIssues = [&](const std::vector<Issue>& issues) {
    for (const auto& i : issues) {
      json ij;
      ij["field"] = i.field;
      ij["code"] = i.code;
      ij["severity"] = severityName(i.severity);
      ij["message"] = i.message;
      issuesArr.push_back(ij);
    }
  };
  pushIssues(parseOutcome.issues);
  pushIssues(validation.issues);
  rec["issues"] = issuesArr;

  // Missing required fields (null values for required schema fields).
  json missing = json::array();
  for (const auto& s : invoiceSchema().scalar_fields) {
    if (!s.required) continue;
    bool present = false;
    if (s.name == "invoice_id") present = !parsed.invoice_id.empty();
    else if (s.name == "issue_date") present = !parsed.issue_date.empty();
    else if (s.name == "vendor_name") present = !parsed.vendor_name.empty();
    else if (s.name == "currency") present = !parsed.currency.empty();
    else if (s.name == "total") present = parsed.has_total;
    if (!present) missing.push_back(s.name);
  }
  rec["missing"] = missing;
  rec["confidence"] = {{"min", confidence.minConfidence}, {"mean", confidence.meanConfidence}};

  json meta;
  meta["backend"] = modelInfo.backend;
  meta["model"] = modelInfo.modelId.empty() ? gen.model : modelInfo.modelId;
  meta["endpoint"] = modelInfo.endpoint;
  meta["run_id"] = config.runId;
  meta["schema"] = "invoice/v1";
  meta["latency_ms"] = gen.latencyMs;
  meta["prompt_tokens"] = gen.promptTokens;
  meta["completion_tokens"] = gen.completionTokens;
  meta["temperature"] = config.gen.temperature;
  meta["max_tokens"] = config.gen.maxTokens;
  meta["seed"] = config.gen.seed;
  rec["meta"] = meta;
  return rec;
}

}  // namespace slotfill
