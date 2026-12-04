#include "slotfill/http_model.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

namespace slotfill {

namespace {
using nlohmann::json;
}

OpenAICompatModel::OpenAICompatModel(std::string baseUrl, std::string modelId,
                                     std::string backendName)
    : baseUrl_(std::move(baseUrl)), modelId_(std::move(modelId)), backend_(std::move(backendName)) {
  while (!baseUrl_.empty() && baseUrl_.back() == '/') baseUrl_.pop_back();
}

ModelInfo OpenAICompatModel::info() const {
  ModelInfo m;
  m.backend = backend_;
  m.modelId = modelId_;
  m.endpoint = baseUrl_;
  return m;
}

GenResult OpenAICompatModel::chat(const std::vector<ChatMessage>& messages,
                                  const GenOptions& options) {
  GenResult result;
  auto start = std::chrono::steady_clock::now();

  std::string host = baseUrl_;
  std::string path = "/v1/chat/completions";
  std::string schemeHost = host;
  bool https = false;
  const std::string schemeSep = "://";
  auto schemePos = host.find(schemeSep);
  if (schemePos != std::string::npos) {
    schemeHost = host.substr(schemePos + schemeSep.size());
    https = host.compare(0, schemePos, "https") == 0;
  } else {
    schemeHost = host;
  }
  auto slash = schemeHost.find('/');
  std::string hostPart = (slash == std::string::npos) ? schemeHost : schemeHost.substr(0, slash);
  if (slash != std::string::npos) path = schemeHost.substr(slash) + path;

  httplib::Client cli(https ? "https://" + hostPart : "http://" + hostPart);
  cli.set_connection_timeout(0, options.timeoutMs * 1000);
  cli.set_read_timeout(0, options.timeoutMs * 1000);

  json body;
  body["model"] = modelId_;
  body["messages"] = json::array();
  for (const auto& m : messages) {
    json jm;
    jm["role"] = m.role;
    jm["content"] = m.content;
    body["messages"].push_back(jm);
  }
  body["temperature"] = options.temperature;
  body["max_tokens"] = options.maxTokens;
  if (options.seed > 0) body["seed"] = options.seed;
  // llama-server: deterministic greedy decoding for extraction.
  body["stream"] = false;

  httplib::Result res = cli.Post(path, body.dump(), "application/json");
  auto end = std::chrono::steady_clock::now();
  result.latencyMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();

  if (!res) {
    result.ok = false;
    result.error = "connection failed: " + httplib::to_string(res.error());
    return result;
  }
  if (res->status >= 400) {
    result.ok = false;
    result.error = "HTTP " + std::to_string(res->status) + ": " +
                   res->body.substr(0, std::min<size_t>(res->body.size(), 300));
    return result;
  }
  json j = json::parse(res->body, nullptr, false);
  if (j.is_discarded() || !j.contains("choices") || !j["choices"].is_array() ||
      j["choices"].empty()) {
    result.ok = false;
    result.error = "malformed completion response";
    return result;
  }
  const auto& choice = j["choices"][0];
  if (choice.contains("message") && choice["message"].contains("content")) {
    result.text = choice["message"]["content"].get<std::string>();
  } else if (choice.contains("text")) {
    result.text = choice["text"].get<std::string>();
  }
  result.ok = true;
  if (j.contains("usage")) {
    result.promptTokens = j["usage"].value("prompt_tokens", 0);
    result.completionTokens = j["usage"].value("completion_tokens", 0);
  }
  if (j.contains("model")) result.model = j["model"].get<std::string>();
  return result;
}

}  // namespace slotfill
