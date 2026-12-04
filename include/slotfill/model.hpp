// Model inference interface.
//
// Slotfill is model-agnostic: anything that can complete a prompt given a chat
// history can act as the extraction backend. The primary runtime is a local
// llama.cpp `llama-server` (OpenAI-compatible HTTP API); any other
// OpenAI-compatible endpoint (including Ollama) works through the same class.
// A deterministic FixtureModel exists for tests and CI; it is clearly labeled
// and never used to claim real model results.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace slotfill {

struct ChatMessage {
  std::string role;     // "system" | "user" | "assistant"
  std::string content;
};

struct GenOptions {
  double temperature{0.0};
  int maxTokens{512};
  long long seed{0};
  int timeoutMs{120000};
};

struct GenResult {
  bool ok{false};
  std::string text;             // completion text
  std::string error;            // populated when !ok
  long long latencyMs{0};
  int promptTokens{0};
  int completionTokens{0};
  std::string model;            // runtime-reported model name
};

struct ModelInfo {
  std::string backend;      // "llama.cpp" | "openai-compat" | "fixture"
  std::string modelId;      // runtime model identifier / GGUF path
  std::string endpoint;
};

class IModel {
 public:
  virtual ~IModel() = default;
  virtual GenResult chat(const std::vector<ChatMessage>& messages,
                         const GenOptions& options) = 0;
  virtual ModelInfo info() const = 0;
};

// Deterministic scripted model for tests and offline pipeline verification.
// Returns queued responses in order; empty queue returns a JSON-shaped
// abstention. Also supports a scripted error mode (timeout/connection).
class FixtureModel : public IModel {
 public:
  explicit FixtureModel(std::vector<std::string> responses = {});
  GenResult chat(const std::vector<ChatMessage>& messages,
                 const GenOptions& options) override;
  ModelInfo info() const override;
  void pushResponse(std::string response);
  void failWith(const std::string& error);  // subsequent calls fail

 private:
  std::vector<std::string> responses_;
  size_t next_{0};
  bool failing_{false};
  std::string failure_;
};

}  // namespace slotfill
