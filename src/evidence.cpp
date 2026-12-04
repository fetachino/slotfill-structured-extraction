#include "slotfill/evidence.hpp"
#include <map>

#include "slotfill/money_date.hpp"

namespace slotfill {

namespace {

constexpr size_t kMaxQuote = 160;

EvidenceSpan makeSpan(const NormalizedDocument& doc, size_t start, size_t end) {
  EvidenceSpan span;
  span.normalizedStart = (int)start;
  span.normalizedEnd = (int)end;
  auto loc = toOriginal(doc, (int)start);
  span.originalStart = loc.originalOffset;
  span.line = loc.line;
  auto locEnd = toOriginal(doc, (int)std::min(end, doc.text.size()));
  span.originalEnd = locEnd.originalOffset;
  // Trim quote to a readable snippet.
  size_t qs = start;
  size_t qe = std::min(end, doc.text.size());
  if (qe - qs > kMaxQuote) qe = qs + kMaxQuote;
  span.quote = doc.text.substr(qs, qe - qs);
  return span;
}

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\n");
  if (b == std::string::npos) return "";
  size_t e = s.find_last_not_of(" \t\n");
  return s.substr(b, e - b + 1);
}

FieldEvidence makeFound(const std::string& field, const NormalizedDocument& doc,
                        size_t start, size_t end, const std::string& form) {
  FieldEvidence ev;
  ev.field = field;
  ev.found = true;
  ev.span = makeSpan(doc, start, end);
  ev.matchedForm = form;
  return ev;
}

}  // namespace

FieldEvidence locateString(const NormalizedDocument& doc, const std::string& field,
                           const std::string& value) {
  FieldEvidence ev;
  ev.field = field;
  if (value.empty()) return ev;
  std::string needle = trim(value);
  auto pos = findFuzzy(doc.text, needle, 0);
  if (!pos) return ev;
  return makeFound(field, doc, *pos, *pos + needle.size(), needle);
}

FieldEvidence locateMoney(const NormalizedDocument& doc, const std::string& field,
                          const Money& money) {
  FieldEvidence ev;
  ev.field = field;
  if (money.minorUnits == 0 && money.scale == 2 && money.major() == 0.0) {
    // Zero is a legitimate value; still attempt match.
  }
  for (const std::string& form : moneyForms(money)) {
    auto pos = findFuzzy(doc.text, form, 0);
    if (pos) return makeFound(field, doc, *pos, *pos + form.size(), form);
  }
  // Fallback: match the integer part.
  long long whole = money.major() < 0 ? -(long long)money.major() : (long long)money.major();
  std::string wholeStr = std::to_string(whole);
  auto pos = findFuzzy(doc.text, wholeStr, 0);
  if (pos) return makeFound(field, doc, *pos, *pos + wholeStr.size(), wholeStr);
  return ev;
}

FieldEvidence locateDate(const NormalizedDocument& doc, const std::string& field,
                         const std::string& isoDate) {
  FieldEvidence ev;
  ev.field = field;
  for (const std::string& form : dateForms(isoDate)) {
    auto pos = findFuzzy(doc.text, form, 0);
    if (pos) return makeFound(field, doc, *pos, *pos + form.size(), form);
  }
  return ev;
}

std::vector<FieldEvidence> buildEvidence(const NormalizedDocument& doc,
                                         const ParsedFields& fields) {
  std::vector<FieldEvidence> out;
  auto push = [&](FieldEvidence e) {
    if (!e.field.empty()) out.push_back(e);
  };
  if (!fields.invoice_id.empty()) push(locateString(doc, "invoice_id", fields.invoice_id));
  if (!fields.vendor_name.empty()) push(locateString(doc, "vendor_name", fields.vendor_name));
  if (!fields.vendor_tax_id.empty()) push(locateString(doc, "vendor_tax_id", fields.vendor_tax_id));
  if (!fields.po_number.empty()) push(locateString(doc, "po_number", fields.po_number));
  if (!fields.payment_terms.empty()) push(locateString(doc, "payment_terms", fields.payment_terms));
  if (!fields.currency.empty()) {
    FieldEvidence cev = locateString(doc, "currency", fields.currency);
    if (!cev.found) {
      // Try the printed symbol: "$1296.00" implies USD even when the code is
      // not spelled out. Normalization already folded €/£ symbols to codes.
      static const std::map<std::string, std::vector<std::string>> kSymbols = {
          {"USD", {"$", "US$"}}, {"CAD", {"$"}}, {"AUD", {"$"}}, {"MXN", {"$"}},
          {"EUR", {"EUR", "EURO"}}, {"GBP", {"GBP", "POUND"}},
          {"JPY", {"JPY", "YEN"}}};
      auto it = kSymbols.find(fields.currency);
      if (it != kSymbols.end()) {
        for (const std::string& sym : it->second) {
          cev = locateString(doc, "currency", sym);
          if (cev.found) break;
        }
      }
    }
    push(cev);
  }
  if (!fields.issue_date.empty()) {
    auto iso = parseDateToIso(fields.issue_date);
    push(locateDate(doc, "issue_date", iso ? *iso : fields.issue_date));
  }
  if (!fields.due_date.empty()) {
    auto iso = parseDateToIso(fields.due_date);
    push(locateDate(doc, "due_date", iso ? *iso : fields.due_date));
  }
  if (fields.has_subtotal) push(locateMoney(doc, "subtotal", fields.subtotal));
  if (fields.has_tax) push(locateMoney(doc, "tax", fields.tax));
  if (fields.has_total) push(locateMoney(doc, "total", fields.total));
  for (size_t i = 0; i < fields.line_items.size(); ++i) {
    const LineItem& li = fields.line_items[i];
    std::string pfx = "line_items[" + std::to_string(i) + "]";
    if (!li.description.empty()) push(locateString(doc, pfx + ".description", li.description));
    if (li.has_amount) push(locateMoney(doc, pfx + ".amount", li.amount));
  }
  return out;
}

}  // namespace slotfill
