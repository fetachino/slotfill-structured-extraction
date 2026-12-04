#include "slotfill/normalize.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace slotfill {

namespace {

// One unified pass over the raw text that applies the full normalization
// pipeline while recording, for every output character, its source offset.
// Transformations (applied in order):
//   1. Unicode folding: dashes, smart quotes, NBSP, currency symbols ($ stays,
//      £->GBP, ¥->JPY, euro->EUR) — this also serves currency normalization.
//   2. CRLF/CR -> LF.
//   3. Zero-width / soft-hyphen stripping.
//   4. Trailing-space stripping before line breaks and blank-line collapsing.
//   5. OCR numeric-token confusion repair (O->0, l/I/|->1 inside numbers).
struct UnifiedPass {
  std::string text;
  std::vector<int> offsets;  // output offset -> input offset
  std::vector<std::string> rules;
};

bool isDigitChar(char c) { return c >= '0' && c <= '9'; }

void runUnifiedPass(const std::string& src, UnifiedPass& p) {
  p.text.clear();
  p.offsets.clear();
  p.rules.clear();
  p.text.reserve(src.size());
  p.offsets.reserve(src.size());

  bool inNumericToken = false;
  int blankRun = 0;
  size_t i = 0;
  while (i < src.size()) {
    unsigned char c = (unsigned char)src[i];
    // numeric token context is reset by any whitespace already in the output,
    // whatever branch produced it
    char prev = p.text.empty() ? 0 : p.text.back();
    if (prev == ' ' || prev == '\n' || prev == '\r') inNumericToken = false;

    // --- unicode folds (multi-byte) ---
    if (c == 0xE2 && i + 2 < src.size() && (unsigned char)src[i + 1] == 0x82 &&
        (unsigned char)src[i + 2] == 0xAC) {
      // U+20AC euro sign
      p.text.append("EUR");
      for (int k = 0; k < 3; ++k) p.offsets.push_back((int)i);
      p.rules.push_back("currency_symbol_fold");
      i += 3;
      continue;
    }
    if (c == 0xE2 && i + 2 < src.size() && (unsigned char)src[i + 1] == 0x80) {
      unsigned char d = (unsigned char)src[i + 2];
      if (d == 0x94) {  // U+2012..U+2015 dashes
        p.text.push_back('-');
        p.offsets.push_back((int)i);
        p.rules.push_back("dash_fold");
        i += 3;
        continue;
      }
      if (d == 0x9C) {  // U+201C/U+201D smart double quotes
        p.text.push_back('"');
        p.offsets.push_back((int)i);
        p.rules.push_back("quote_fold");
        i += 3;
        continue;
      }
      if (d == 0x99) {  // U+2018/U+2019 smart single quotes
        p.text.push_back('\'');
        p.offsets.push_back((int)i);
        p.rules.push_back("quote_fold");
        i += 3;
        continue;
      }
      if (d == 0x82) {  // U+20AC euro sign
        p.text.append("EUR");
        for (int k = 0; k < 3; ++k) p.offsets.push_back((int)i);
        p.rules.push_back("currency_symbol_fold");
        i += 3;
        continue;
      }
    }
    if (c == 0xC2 && i + 1 < src.size()) {
      unsigned char d = (unsigned char)src[i + 1];
      if (d == 0xA3) {
        p.text.append("GBP");
        for (int k = 0; k < 3; ++k) p.offsets.push_back((int)i);
        p.rules.push_back("currency_symbol_fold");
        i += 2;
        continue;
      }
      if (d == 0xA5) {
        p.text.append("JPY");
        for (int k = 0; k < 3; ++k) p.offsets.push_back((int)i);
        p.rules.push_back("currency_symbol_fold");
        i += 2;
        continue;
      }
      if (d == 0xA0) {  // NBSP -> space
        p.text.push_back(' ');
        p.offsets.push_back((int)i);
        p.rules.push_back("nbsp_fold");
        i += 2;
        continue;
      }
      if (d == 0xA2) {  // cent sign -> c
        p.text.push_back('c');
        p.offsets.push_back((int)i);
        p.rules.push_back("currency_symbol_fold");
        i += 2;
        continue;
      }
    }

    // --- CRLF / CR ---
    if (c == '\r') {
      p.text.push_back('\n');
      p.offsets.push_back((int)i);
      p.rules.push_back("crlf_fold");
      i += (i + 1 < src.size() && src[i + 1] == '\n') ? 2 : 1;
      continue;
    }

    // --- zero-width / soft hyphen ---
    if (c == 0xEF || c == 0xBB || c == 0xBF || c == 0xAD) {
      p.rules.push_back("zero_width_strip");
      i += 1;
      continue;
    }

    // --- trailing-space strip: drop spaces that precede (only spaces then) \n ---
    if (c == ' ') {
      size_t k = i;
      while (k < src.size() && src[k] == ' ') ++k;
      if (k < src.size() && src[k] == '\n') {
        p.rules.push_back("trailing_space_strip");
        i = k;  // skip the spaces; the newline is emitted next loop
        continue;
      }
    }

    // --- blank-line collapse ---
    if (c == '\n') {
      bool blank = p.text.empty() || p.text.back() == '\n';
      if (blank) {
        ++blankRun;
        if (blankRun > 1) {
          p.rules.push_back("blank_line_collapse");
          i += 1;
          continue;
        }
      } else {
        blankRun = 0;
      }
    }

    // --- OCR numeric confusion repair ---
    if (isDigitChar((char)c)) inNumericToken = true;
    char out = (char)c;
    if (inNumericToken) {
      if (c == 'O') out = '0';
      else if (c == 'l' || c == 'I' || c == '|') out = '1';
      else if ((c == 'S' || c == 's') && i + 1 < src.size() && src[i + 1] == '.') out = '5';
    }

    p.text.push_back(out);
    p.offsets.push_back((int)i);
    prev = out;
    i += 1;
  }
}

}  // namespace

NormalizedDocument normalize(const Document& doc) {
  UnifiedPass p;
  runUnifiedPass(doc.text, p);
  NormalizedDocument nd;
  nd.id = doc.id;
  nd.text = p.text;
  nd.offsetMap = p.offsets;
  nd.offsetMap.push_back((int)doc.text.size());  // end-of-text sentinel
  nd.appliedRules = p.rules;
  std::sort(nd.appliedRules.begin(), nd.appliedRules.end());
  nd.appliedRules.erase(std::unique(nd.appliedRules.begin(), nd.appliedRules.end()),
                        nd.appliedRules.end());
  nd.lineStarts.push_back(0);
  for (size_t i = 0; i < nd.text.size(); ++i)
    if (nd.text[i] == '\n') nd.lineStarts.push_back((int)(i + 1));
  return nd;
}

int countLineStarts(const std::string& normalizedText) {
  int lines = 1;
  for (char c : normalizedText)
    if (c == '\n') ++lines;
  return lines;
}

SourceLocation toOriginal(const NormalizedDocument& doc, int normalizedOffset) {
  SourceLocation loc;
  if (normalizedOffset < 0 ||
      normalizedOffset >= static_cast<int>(doc.offsetMap.size())) {
    loc.originalOffset = -1;
    loc.line = -1;
    return loc;
  }
  loc.originalOffset = doc.offsetMap[normalizedOffset];
  // 1-based line index: number of line starts at or before this offset
  loc.line = 1;
  for (size_t k = 0; k < doc.lineStarts.size(); ++k) {
    if (doc.lineStarts[k] <= normalizedOffset) loc.line = (int)k + 1;
    else break;
  }
  return loc;
}

Document loadDocumentFile(const std::string& path) {
  Document doc;
  doc.source = path;
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open document: " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  std::string content = ss.str();
  if (path.size() >= 5 && path.substr(path.size() - 5) == ".json") {
    nlohmann::json j = nlohmann::json::parse(content, nullptr, false);
    if (j.is_object() && j.contains("text")) {
      doc.id = j.value("id", path);
      doc.text = j.value("text", "");
      return doc;
    }
  }
  doc.text = content;
  size_t slash = path.find_last_of("/\\");
  doc.id = (slash == std::string::npos) ? path : path.substr(slash + 1);
  for (size_t i = doc.id.size(); i-- > 0;) {
    if (doc.id[i] == '.') { doc.id.resize(i); break; }
  }
  return doc;
}

}  // namespace slotfill
