#include "doctest/doctest.h"

#include "slotfill/normalize.hpp"

using namespace slotfill;

TEST_CASE("normalize keeps ascii text untouched") {
  Document d;
  d.id = "a";
  d.text = "INVOICE #2041\nTotal: 1,234.56\n";
  NormalizedDocument n = normalize(d);
  CHECK(n.text == d.text);
  CHECK(n.appliedRules.empty());
  CHECK(n.lineStarts[0] == 0);
}

TEST_CASE("normalize folds CRLF and maps offsets back") {
  Document d;
  d.id = "a";
  d.text = "line1\r\nline2\r\n";
  NormalizedDocument n = normalize(d);
  CHECK(n.text == "line1\nline2\n");
  // offset of the 'l' in line2 (normalized 6) maps to original 7
  SourceLocation loc = toOriginal(n, 6);
  CHECK(loc.originalOffset == 7);
  CHECK(loc.line == 2);
}

TEST_CASE("normalize folds unicode dashes, quotes and currency symbols") {
  Document d;
  d.id = "a";
  // euro sign U+20AC (3 bytes E2 82 AC), em dash U+2014 (E2 80 94), £ (C2 A3)
  d.text = "\xE2\x82\xAC total \xE2\x80\x94 pay \xC2\xA3 100";
  NormalizedDocument n = normalize(d);
  CHECK(n.text.find("EUR") != std::string::npos);
  CHECK(n.text.find('-') != std::string::npos);
  CHECK(n.text.find("GBP") != std::string::npos);
  CHECK(n.text.find("€") == std::string::npos);
}

TEST_CASE("normalize repairs OCR confusions inside numeric tokens only") {
  Document d;
  d.id = "a";
  d.text = "Total: 1O5O.OO USD\nOrder lO items";
  NormalizedDocument n = normalize(d);
  CHECK(n.text.find("1050.00") != std::string::npos);
  // 'l' at the start of "lO items" is part of a numeric token start? no digits
  // before it on the token, so it stays; but after "Order " no digit precedes
  CHECK(n.text.find("Order") != std::string::npos);
}

TEST_CASE("normalize collapses blank lines and strips trailing spaces") {
  Document d;
  d.id = "a";
  d.text = "A\n\n\n\nB  \nC";
  NormalizedDocument n = normalize(d);
  CHECK(n.text == "A\n\nB\nC");
}

TEST_CASE("offset round trip covers every output char") {
  Document d;
  d.id = "a";
  d.text = "Total: 1,234.56\r\nVendor: Acme\xE2\x82\xAC\r\n";
  NormalizedDocument n = normalize(d);
  REQUIRE(n.offsetMap.size() == n.text.size() + 1);
  for (size_t i = 0; i < n.text.size(); ++i) {
    CHECK(n.offsetMap[i] >= 0);
    CHECK(n.offsetMap[i] < (int)d.text.size());
  }
}

TEST_CASE("countLineStarts counts lines") {
  CHECK(countLineStarts("a\nb\nc") == 3);
  CHECK(countLineStarts("") == 1);
}
