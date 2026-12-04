// HTTP-based model adapter for llama.cpp `llama-server` and other
// OpenAI-compatible local runtimes (e.g. Ollama).
#pragma once
#include "model.hpp"

namespace slotfill {

class OpenAICompatModel : public IModel {
 public:
  OpenAICompatModel(std::string baseUrl, std::string modelId,
                    std::string backendName = "llama.cpp");

  GenResult chat(const std::vector<ChatMessage>& messages,
                 const GenOptions& options) override;
  ModelInfo info() const override;

 private:
  std::string baseUrl_;
  std::string modelId_;
  std::string backend_;
};

}  // namespace slotfill
