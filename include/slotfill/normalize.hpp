// Document input adapter and normalization pipeline.
//
// Normalize turns raw invoice text (plain text, or text produced by OCR) into
// a canonical form used for extraction and evidence matching, while keeping an
// offset map back to the original text so evidence spans point at the source.
#pragma once
#include <string>
#include <vector>

#include "types.hpp"

namespace slotfill {

struct Document {
  std::string id;
  std::string text;   // raw text
  std::string source; // optional file path or provenance tag
};

struct NormalizedDocument {
  std::string id;
  std::string text;              // normalized text
  std::vector<int> offsetMap;    // normalized offset -> original offset
  std::vector<int> lineStarts;   // normalized offset of each line start
  std::vector<std::string> appliedRules;  // names of transformations applied
};

// Applies the fixed normalization pipeline:
//   unicode NFKC-lite cleanup, dash/quote folding, whitespace collapse,
//   currency symbol folding, common OCR confusions inside numeric tokens.
NormalizedDocument normalize(const Document& doc);

// Load a Document from disk (.txt, .md or .json with {"id":...,"text":...}).
Document loadDocumentFile(const std::string& path);

// Convert a normalized offset back to the original offset (and 1-based line).
struct SourceLocation {
  int originalOffset{0};
  int line{0};
};
SourceLocation toOriginal(const NormalizedDocument& doc, int normalizedOffset);
int countLineStarts(const std::string& normalizedText);

}  // namespace slotfill
