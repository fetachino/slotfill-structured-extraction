#include "slotfill/parser.hpp"

#include <cctype>

#include "slotfill/money_date.hpp"
#include <nlohmann/json.hpp>

namespace slotfill {

namespace {

using nlohmann::json;

// Strip ```json fences and obvious prose wrappers, then take the first
// balanced top-level JSON object. Respects strings and escapes.
std::string findBalancedObject(const std::string& s, size_t from) {
  size_t start = s.find('{', from);
  if (start == std::string::npos) return "";
  int depth = 0;
  bool inStr = false, esc = false;
  for (size_t i = start; i < s.size(); ++i) {
    char c = s[i];
    if (inStr) {
      if (esc) esc = false;
      else if (c == '\\') esc = true;
      else if (c == '"') inStr = false;
      continue;
    }
    if (c == '"') inStr = true;
    else if (c == '{') ++depth;
    else if (c == '}') {
      --depth;
      if (depth == 0) return s.substr(start, i - start + 1);
    }
  }
  return "";  // unbalanced
}

std::string stripFences(const std::string& raw) {
  // Remove ```...``` wrappers keeping inner content.
  std::string out = raw;
  size_t pos = 0;
  while ((pos = out.find("```", pos)) != std::string::npos) {
    size_t end = out.find("```", pos + 3);
    size_t lineEnd = out.find('\n', pos);
    size_t contentStart = (lineEnd != std::string::npos && lineEnd < (end == std::string::npos ? out.size() : end))
                              ? lineEnd + 1
                              : pos + 3;
    std::string inner = (end == std::string::npos)
                            ? out.substr(contentStart)
                            : out.substr(contentStart, end - contentStart);
    std::string replacement = inner;
    if (end == std::string::npos) {
      out = out.substr(0, pos) + replacement;
      break;
    }
    out = out.substr(0, pos) + replacement + out.substr(end + 3);
    pos += replacement.size();
  }
  return out;
}

json parseJsonOrRepair(const std::string& candidate, bool& repaired) {
  repaired = false;
  {
    json j = json::parse(candidate, nullptr, false);
    if (!j.is_discarded()) return j;
  }
  bool changed = false;
  std::string fixed = repairJson(candidate, &changed);
  json j = json::parse(fixed, nullptr, false);
  if (!j.is_discarded()) {
    repaired = changed;
    return j;
  }
  return json();  // discarded
}

std::optional<Money> getMoney(const json& v) {
  if (v.is_number()) {
    Money m;
    m.currency = "";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.10g", v.get<double>());
    auto parsed = parseMoney(buf);
    return parsed;
  }
  if (v.is_string()) return parseMoney(v.get<std::string>());
  return std::nullopt;
}

void putScalar(std::vector<Issue>& issues, const json& j, const char* key,
               std::string& out) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return;
  if (it->is_string()) {
    std::string s = it->get<std::string>();
    // trim
    size_t b = s.find_first_not_of(" \t\n");
    size_t e = s.find_last_not_of(" \t\n");
    out = (b == std::string::npos) ? "" : s.substr(b, e - b + 1);
  } else if (it->is_number()) {
    out = it->dump();
  } else {
    Issue i;
    i.field = key;
    i.code = "INVALID_TYPE";
    i.severity = Severity::Error;
    i.message = "expected string for " + std::string(key);
    issues.push_back(i);
  }
}

void putMoney(std::vector<Issue>& issues, const json& j, const char* key, bool& has,
              Money& out) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return;
  auto m = getMoney(*it);
  if (m) {
    has = true;
    out = *m;
  } else {
    Issue i;
    i.field = key;
    i.code = "INVALID_TYPE";
    i.severity = Severity::Error;
    i.message = "cannot interpret " + std::string(key) + " as an amount";
    issues.push_back(i);
  }
}

}  // namespace

std::string extractJsonCandidate(const std::string& raw) {
  std::string unfenced = stripFences(raw);
  // Prefer a fenced ```json block if present.
  std::string obj = findBalancedObject(unfenced, 0);
  if (obj.empty()) {
    // Truncated output: try to find an object and close it best-effort.
    size_t start = unfenced.find('{');
    if (start != std::string::npos) {
      std::string partial = unfenced.substr(start);
      bool inStr = false, esc = false;
      int depth = 0;
      for (char c : partial) {
        if (inStr) {
          if (esc) esc = false;
          else if (c == '\\') esc = true;
          else if (c == '"') inStr = false;
          continue;
        }
        if (c == '"') inStr = true;
        else if (c == '{') ++depth;
        else if (c == '}') --depth;
      }
      // Close an unterminated string, then any open objects.
      if (inStr) partial.push_back('"');
      if (depth > 0) partial.append(depth, '}');
      obj = partial;
    }
  }
  return obj;
}

std::string repairJson(const std::string& candidate, bool* changed) {
  std::string out;
  out.reserve(candidate.size());
  bool inStr = false, esc = false, modified = false;
  // Pass 1: smart quotes -> ascii inside/outside strings; drop trailing commas.
  for (size_t i = 0; i < candidate.size(); ++i) {
    unsigned char c = candidate[i];
    if (inStr) {
      if (esc) esc = false;
      else if (c == '\\') esc = true;
      else if (c == '"') inStr = false;
      out.push_back((char)c);
      continue;
    }
    if (c == '"') {
      inStr = true;
      out.push_back('"');
      continue;
    }
    if (c == 0xE2 && i + 2 < candidate.size() && (unsigned char)candidate[i + 1] == 0x80 &&
        ((unsigned char)candidate[i + 2] == 0x9C || (unsigned char)candidate[i + 2] == 0x9D)) {
      out.push_back('"');
      modified = true;
      i += 2;
      continue;
    }
    if (c == ',') {
      // look ahead past whitespace for } or ]
      size_t k = i + 1;
      while (k < candidate.size() && std::isspace((unsigned char)candidate[k])) ++k;
      if (k < candidate.size() && (candidate[k] == '}' || candidate[k] == ']')) {
        modified = true;
        continue;  // drop trailing comma
      }
    }
    out.push_back((char)c);
  }
  if (changed) *changed = modified;
  return out;
}

ParseOutcome parseModelOutput(const std::string& raw, const Schema& schema) {
  ParseOutcome po;
  (void)schema;

  std::string candidate = extractJsonCandidate(raw);
  if (candidate.empty()) {
    Issue i;
    i.code = "PARSE_FAILED";
    i.severity = Severity::Error;
    i.message = "no JSON object found in model output";
    po.issues.push_back(i);
    return po;
  }

  bool repaired = false;
  json j = parseJsonOrRepair(candidate, repaired);
  if (j.is_discarded() || !j.is_object()) {
    Issue i;
    i.code = "PARSE_FAILED";
    i.severity = Severity::Error;
    i.message = "model output is not a valid JSON object";
    po.issues.push_back(i);
    return po;
  }
  po.fields.parsed = true;
  po.fields.repaired = repaired;

  std::vector<Issue>& issues = po.issues;
  ParsedFields& f = po.fields;

  putScalar(issues, j, "invoice_id", f.invoice_id);
  putScalar(issues, j, "issue_date", f.issue_date);
  putScalar(issues, j, "due_date", f.due_date);
  putScalar(issues, j, "vendor_name", f.vendor_name);
  putScalar(issues, j, "vendor_tax_id", f.vendor_tax_id);
  putScalar(issues, j, "po_number", f.po_number);
  putScalar(issues, j, "currency", f.currency);
  putScalar(issues, j, "payment_terms", f.payment_terms);
  putMoney(issues, j, "subtotal", f.has_subtotal, f.subtotal);
  putMoney(issues, j, "tax", f.has_tax, f.tax);
  putMoney(issues, j, "total", f.has_total, f.total);

  // Uppercase currency to ISO 4217 form.
  for (auto& c : f.currency) c = (char)std::toupper((unsigned char)c);

  if (j.contains("line_items")) {
    const json& li = j["line_items"];
    if (li.is_array()) {
      for (const auto& item : li) {
        LineItem it;
        if (!item.is_object()) {
          Issue i;
          i.field = "line_items";
          i.code = "INVALID_TYPE";
          i.severity = Severity::Error;
          i.message = "line item is not an object";
          issues.push_back(i);
          continue;
        }
        auto d = item.find("description");
        if (d != item.end() && d->is_string()) it.description = d->get<std::string>();
        else if (d != item.end() && !d->is_null()) {
          Issue i;
          i.field = "line_items.description";
          i.code = "INVALID_TYPE";
          i.severity = Severity::Error;
          i.message = "line item description must be a string";
          issues.push_back(i);
        }
        auto q = item.find("quantity");
        if (q != item.end() && q->is_number()) {
          it.quantity = q->get<double>();
          it.has_quantity = true;
        }
        auto up = item.find("unit_price");
        if (up != item.end()) {
          auto m = getMoney(*up);
          if (m) { it.unit_price = *m; it.has_unit_price = true; }
        }
        auto am = item.find("amount");
        if (am != item.end()) {
          auto m = getMoney(*am);
          if (m) { it.amount = *m; it.has_amount = true; }
        }
        f.line_items.push_back(it);
      }
    } else if (!li.is_null()) {
      Issue i;
      i.field = "line_items";
      i.code = "INVALID_TYPE";
      i.severity = Severity::Error;
      i.message = "line_items must be an array";
      issues.push_back(i);
    }
  }
  return po;
}

}  // namespace slotfill
