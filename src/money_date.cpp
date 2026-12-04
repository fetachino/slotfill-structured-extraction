#include "slotfill/money_date.hpp"

#include <cctype>
#include <charconv>
#include <cstdio>
#include <map>

namespace slotfill {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

bool parseNumber(const std::string& digits, double& out) {
  if (digits.empty()) return false;
  auto r = std::from_chars(digits.data(), digits.data() + digits.size(), out);
  return r.ec == std::errc() && r.ptr == digits.data() + digits.size();
}

}  // namespace

std::optional<Money> parseMoney(const std::string& raw) {
  // Strip currency words/symbols, keep digits, separators, sign.
  std::string s;
  s.reserve(raw.size());
  bool negative = false;
  for (char c : raw) {
    if (c == '-') { negative = true; continue; }
    if (std::isdigit((unsigned char)c) || c == '.' || c == ',' || c == ' ') s.push_back(c);
  }
  if (s.empty()) return std::nullopt;

  // Count separators.
  size_t lastDot = s.rfind('.');
  size_t lastComma = s.rfind(',');
  char decimalSep = 0;
  if (lastDot != std::string::npos && lastComma != std::string::npos) {
    decimalSep = lastDot > lastComma ? '.' : ',';
  } else if (lastDot != std::string::npos) {
    // Dot is decimal unless it looks like thousands grouping (e.g. 1.234.567)
    decimalSep = '.';
    size_t firstDot = s.find('.');
    size_t digitsAfter = s.size() - firstDot - 1;
    if (s.find('.', firstDot + 1) != std::string::npos) decimalSep = ',';  // multi-dot: European
    else if (digitsAfter == 3 && lastDot != 0 && std::isdigit((unsigned char)s[firstDot - 1])) {
      // 1.234 alone is ambiguous; keep dot-decimal (US default).
    }
  } else if (lastComma != std::string::npos) {
    size_t firstComma = s.find(',');
    if (s.find(',', firstComma + 1) != std::string::npos) decimalSep = '.';  // 1,234,567 grouping
    else {
      size_t digitsAfter = s.size() - firstComma - 1;
      decimalSep = digitsAfter == 2 ? ',' : '.';  // 1,50 decimal vs 1,234 grouping
      if (digitsAfter != 2) decimalSep = 0;       // treat commas as grouping
    }
  }

  // Build integer and fractional digits around the chosen decimal separator.
  std::string intDigits, fracDigits;
  bool inFrac = false;
  for (char c : s) {
    if (std::isdigit((unsigned char)c)) {
      if (inFrac) fracDigits.push_back(c);
      else intDigits.push_back(c);
    } else if (decimalSep && c == decimalSep) {
      inFrac = true;
    }
    // other separators ignored
  }
  if (intDigits.empty()) return std::nullopt;
  while (fracDigits.size() < 2) fracDigits.push_back('0');
  if (fracDigits.size() > 6) fracDigits.resize(6);
  std::string all = intDigits + fracDigits;
  if (all.empty() || all.size() > 15) return std::nullopt;
  long long v = 0;
  for (char c : all) v = v * 10 + (c - '0');
  Money m;
  m.scale = 2;
  m.minorUnits = negative ? -v : v;
  m.currency = "";
  return m;
}

std::vector<std::string> moneyForms(const Money& money) {
  std::vector<std::string> forms;
  long long cents = money.minorUnits;
  bool neg = cents < 0;
  unsigned long long a = neg ? (unsigned long long)(-cents) : (unsigned long long)cents;
  unsigned long long whole = a / 100;
  unsigned long long frac = a % 100;
  std::string sign = neg ? "-" : "";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%s%llu.%02llu", sign.c_str(), whole, frac);
  forms.push_back(buf);  // 1296.00
  // 1,296.00 grouped form
  std::string w = std::to_string(whole);
  std::string grouped;
  int cnt = 0;
  for (int i = (int)w.size() - 1; i >= 0; --i) {
    grouped.insert(grouped.begin(), w[i]);
    if (++cnt % 3 == 0 && i > 0) grouped.insert(grouped.begin(), ',');
  }
  char buf2[40];
  std::snprintf(buf2, sizeof(buf2), "%s%s.%02llu", sign.c_str(), grouped.c_str(), frac);
  if (std::string(buf2) != buf) forms.push_back(buf2);
  // currency-annotated forms
  if (!money.currency.empty()) {
    forms.push_back(money.currency + " " + buf);
    forms.push_back(money.currency + buf);
  }
  if (money.currency == "USD") forms.push_back(std::string("$") + buf);
  // no-decimals form
  if (frac == 0) forms.push_back(std::to_string(whole));
  return forms;
}

std::optional<std::string> parseDateToIso(const std::string& raw) {
  std::string s;
  s.reserve(raw.size());
  for (char c : raw)
    if (std::isdigit((unsigned char)c) || c == '-' || c == '/' || c == '.' || c == ' ')
      s.push_back(c);
  // tokens
  std::vector<int> nums;
  std::vector<std::string> words;
  std::string cur;
  for (char c : raw) {
    if (std::isalnum((unsigned char)c)) cur.push_back(c);
    else if (!cur.empty()) { words.push_back(lower(cur)); cur.clear(); }
  }
  if (!cur.empty()) words.push_back(lower(cur));
  for (const auto& w : words) {
    bool digits = true;
    for (char c : w)
      if (!std::isdigit((unsigned char)c)) { digits = false; break; }
    if (digits && !w.empty() && w.size() <= 4) nums.push_back(std::stoi(w));
  }
  static const std::map<std::string, int> months = {
      {"jan", 1}, {"feb", 2}, {"mar", 3}, {"apr", 4}, {"may", 5}, {"jun", 6},
      {"jul", 7}, {"aug", 8}, {"sep", 9}, {"oct", 10}, {"nov", 11}, {"dec", 12}};
  int month = 0, day = 0, year = 0;
  for (const auto& w : words) {
    for (const auto& [k, v] : months) {
      if (w.rfind(k, 0) == 0 && k.size() >= 3) { month = v; break; }
    }
    if (month) break;
  }
  // numeric-only
  if (!month) {
    if (nums.size() == 3) {
      if (nums[0] > 99) { year = nums[0]; month = nums[1]; day = nums[2]; }
      else if (nums[0] > 12) { day = nums[0]; month = nums[1]; year = nums[2]; }  // dd/mm/yyyy
      else { month = nums[0]; day = nums[1]; year = nums[2]; }                    // mm/dd/yyyy
    }
  } else {
    // month name present
    std::vector<int> rest;
    for (int n : nums) rest.push_back(n);
    if (rest.size() >= 2) {
      if (rest[0] > 31) { year = rest[0]; }
      else { day = rest[0]; }
      for (size_t i = 1; i < rest.size(); ++i) {
        if (rest[i] > 31) year = rest[i];
        else if (rest[i] != month) day = rest[i];
      }
    }
  }
  if (year < 100) year += year > 70 ? 1900 : 2000;
  if (month < 1 || month > 12 || day < 1 || day > 31 || year < 1970 || year > 2100)
    return std::nullopt;
  static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int maxd = mdays[month - 1];
  if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) maxd = 29;
  if (day > maxd) return std::nullopt;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
  return std::string(buf);
}

std::vector<std::string> dateForms(const std::string& iso) {
  std::vector<std::string> forms;
  if (iso.size() != 10) return forms;
  // Guard against non-numeric input reaching std::stoi (the caller may pass
  // an unparseable raw value when no ISO form could be derived).
  for (size_t idx : {0, 1, 2, 3, 5, 6, 8, 9}) {
    if (!std::isdigit((unsigned char)iso[idx])) return forms;
  }
  int y = std::stoi(iso.substr(0, 4));
  int m = std::stoi(iso.substr(5, 2));
  int d = std::stoi(iso.substr(8, 2));
  static const char* mon[] = {"January", "February", "March", "April", "May", "June",
                              "July", "August", "September", "October", "November", "December"};
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%02d/%02d/%04d", m, d, y);
  forms.push_back(buf);                                   // 05/01/2024
  std::snprintf(buf, sizeof(buf), "%02d.%02d.%04d", d, m, y);
  forms.push_back(buf);                                   // 01.05.2024
  std::snprintf(buf, sizeof(buf), "%s %d, %d", mon[m - 1], d, y);
  forms.push_back(buf);                                   // May 1, 2024
  std::snprintf(buf, sizeof(buf), "%d %s %d", d, mon[m - 1], y);
  forms.push_back(buf);                                   // 1 May 2024
  std::snprintf(buf, sizeof(buf), "%s %d, %d", mon[m - 1], d, y);
  forms.push_back(buf);
  forms.push_back(iso);
  // month abbreviations
  static const char* abbr[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                               "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  std::snprintf(buf, sizeof(buf), "%s %d, %d", abbr[m - 1], d, y);
  forms.push_back(buf);
  return forms;
}

std::optional<size_t> findFuzzy(const std::string& haystack, const std::string& needle,
                                size_t from) {
  if (needle.empty()) return std::nullopt;
  std::string hLower = lower(haystack);
  std::string nLower = lower(needle);
  // normalize whitespace in needle to single spaces, and compare with
  // whitespace-run-insensitive matching
  std::string nNorm;
  for (char c : nLower) {
    if (std::isspace((unsigned char)c)) {
      if (!nNorm.empty() && nNorm.back() == ' ') continue;
      nNorm.push_back(' ');
    } else {
      nNorm.push_back(c);
    }
  }
  while (!nNorm.empty() && nNorm.back() == ' ') nNorm.pop_back();
  size_t hLen = hLower.size();
  for (size_t i = from; i + nNorm.size() <= hLen; ++i) {
    if (std::tolower((unsigned char)haystack[i]) != nNorm[0]) continue;
    size_t hi = i, ni = 0;
    bool prevWs = false;
    while (hi < hLen && ni < nNorm.size()) {
      char hc = (char)std::tolower((unsigned char)haystack[hi]);
      if (std::isspace((unsigned char)hc)) {
        if (!prevWs) {
          if (nNorm[ni] != ' ') break;
          prevWs = true;
          ++ni;
        }
        ++hi;
        continue;
      }
      prevWs = false;
      if (hc != nNorm[ni]) break;
      ++hi;
      ++ni;
    }
    if (ni == nNorm.size()) return i;
  }
  return std::nullopt;
}

}  // namespace slotfill
