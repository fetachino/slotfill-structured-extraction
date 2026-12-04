// Typed extraction schema: the contract between the model output and Slotfill.
#pragma once
#include <string>
#include <vector>

#include "types.hpp"

namespace slotfill {

enum class FieldType { String, Date, Money, Number, Integer };

enum class FieldRole { Scalar, LineItemMember };

struct FieldSpec {
  std::string name;
  FieldType type{FieldType::String};
  bool required{false};
  std::string description;    // shown to the model in the extraction prompt
  FieldRole role{FieldRole::Scalar};
};

struct Schema {
  std::string name;
  std::vector<FieldSpec> scalar_fields;
  std::vector<FieldSpec> line_item_fields;  // members of each line item

  const FieldSpec* findScalar(const std::string& name) const;
  const FieldSpec* findLineItemField(const std::string& name) const;
};

// The invoice extraction contract. Field names are the JSON keys the model
// must emit (or omit when the value is not present in the document).
Schema invoiceSchema();

}  // namespace slotfill
