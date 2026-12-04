#include "slotfill/model.hpp"

namespace slotfill {

FixtureModel::FixtureModel(std::vector<std::string> responses) : responses_(std::move(responses)) {}

void FixtureModel::pushResponse(std::string response) { responses_.push_back(std::move(response)); }

void FixtureModel::failWith(const std::string& error) {
  failing_ = true;
  failure_ = error;
}

GenResult FixtureModel::chat(const std::vector<ChatMessage>& messages, const GenOptions& options) {
  (void)messages;
  (void)options;
  GenResult r;
  if (failing_) {
    r.ok = false;
    r.error = failure_;
    return r;
  }
  if (next_ < responses_.size()) {
    r.text = responses_[next_++];
    r.ok = true;
  } else {
    r.text = "{\"invoice_id\": null, \"vendor_name\": null, \"total\": null}";
    r.ok = true;
  }
  r.model = "fixture";
  r.latencyMs = 1;
  r.completionTokens = (int)r.text.size() / 4;
  return r;
}

ModelInfo FixtureModel::info() const {
  ModelInfo m;
  m.backend = "fixture";
  m.modelId = "fixture-model";
  m.endpoint = "in-memory";
  return m;
}

}  // namespace slotfill
