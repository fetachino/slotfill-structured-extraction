#include "slotfill/schema.hpp"

namespace slotfill {

const FieldSpec* Schema::findScalar(const std::string& name) const {
  for (const auto& f : scalar_fields)
    if (f.name == name) return &f;
  return nullptr;
}

const FieldSpec* Schema::findLineItemField(const std::string& name) const {
  for (const auto& f : line_item_fields)
    if (f.name == name) return &f;
  return nullptr;
}

Schema invoiceSchema() {
  Schema s;
  s.name = "invoice/v1";
  s.scalar_fields = {
      {"invoice_id", FieldType::String, true,
       "Unique invoice identifier as printed on the document", FieldRole::Scalar},
      {"issue_date", FieldType::Date, true, "Date the invoice was issued (YYYY-MM-DD)",
       FieldRole::Scalar},
      {"due_date", FieldType::Date, false, "Payment due date (YYYY-MM-DD), omit if absent",
       FieldRole::Scalar},
      {"vendor_name", FieldType::String, true, "Legal name of the vendor who issued the invoice",
       FieldRole::Scalar},
      {"vendor_tax_id", FieldType::String, false,
       "Vendor tax / VAT / EIN identifier, omit if absent", FieldRole::Scalar},
      {"po_number", FieldType::String, false, "Purchase order reference, omit if absent",
       FieldRole::Scalar},
      {"currency", FieldType::String, true,
       "ISO 4217 currency code of the amounts, e.g. USD, EUR, GBP", FieldRole::Scalar},
      {"subtotal", FieldType::Money, false, "Sum before tax in major units, omit if absent",
       FieldRole::Scalar},
      {"tax", FieldType::Money, false, "Tax or VAT amount in major units, omit if absent",
       FieldRole::Scalar},
      {"total", FieldType::Money, true, "Final amount due in major units", FieldRole::Scalar},
      {"payment_terms", FieldType::String, false,
       "Payment terms text, e.g. Net 30, omit if absent", FieldRole::Scalar},
  };
  s.line_item_fields = {
      {"description", FieldType::String, true, "Line item description"},
      {"quantity", FieldType::Number, false, "Quantity ordered or delivered"},
      {"unit_price", FieldType::Money, false, "Price per unit in major units"},
      {"amount", FieldType::Money, false, "Line total (quantity x unit price)"},
  };
  return s;
}

}  // namespace slotfill
