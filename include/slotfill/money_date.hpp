// Money and date parsing/formatting helpers shared by parser, validator and
// evidence mapping.
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "types.hpp"

namespace slotfill {

// Parse a money string in common invoice formats:
//   1234.56  1,234.56  $1,234.56  USD 1.234,56  1.234,56  1 234,56  €1.234,56
// The currency parameter is an IETF locale hint ("de" uses dot as thousands).
std::optional<Money> parseMoney(const std::string& raw);

// Format a Money back to common display forms used for evidence search.
std::vector<std::string> moneyForms(const Money& money);

// Parse a date in common invoice formats to ISO YYYY-MM-DD:
//   2024-05-01, 05/01/2024, 01.05.2024, May 1 2024, 1 May 2024, 2024/05/01
// Ambiguous dd/mm vs mm/dd is resolved as mm/dd (US invoices) unless the
// first component is > 12, which forces dd/mm.
std::optional<std::string> parseDateToIso(const std::string& raw);

// Format an ISO date back to common display forms used for evidence search.
std::vector<std::string> dateForms(const std::string& isoDate);

// Case-insensitive, whitespace-flexible substring search used for evidence.
std::optional<size_t> findFuzzy(const std::string& haystack, const std::string& needle,
                                size_t from = 0);

}  // namespace slotfill
