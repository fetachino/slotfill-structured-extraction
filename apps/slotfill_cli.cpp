// slotfill — command line interface.
//
// Usage:
//   slotfill extract --input <file|dir> --model <url> --model-id <id>
//                    [--out runs] [--run-id <id>] [--temperature 0]
//                    [--max-tokens 512] [--seed N]
//   slotfill evaluate --dataset <labels.jsonl> --pred <results.jsonl>
//                     [--report <out.json>] [--compare <other_results.jsonl>]
//   slotfill bench --input <dir> --model <url> --model-id <id> [--docs 50]
//   slotfill dataset-check --dataset <labels.jsonl>
//   slotfill validate --input <record.json>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "slotfill/batch.hpp"
#include "slotfill/http_model.hpp"
#include "slotfill/metrics.hpp"
#include "slotfill/model.hpp"
#include "slotfill/pipeline.hpp"
#include "slotfill/store.hpp"

using namespace slotfill;
using nlohmann::json;

namespace fs = std::filesystem;

namespace {

struct Args {
  std::string command;
  std::map<std::string, std::string> options;
  std::vector<std::string> positional;
};

Args parseArgs(int argc, char** argv) {
  Args a;
  if (argc > 1) a.command = argv[1];
  for (int i = 2; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg.rfind("--", 0) == 0) {
      std::string key = arg.substr(2);
      std::string value;
      auto eq = key.find('=');
      if (eq != std::string::npos) {
        value = key.substr(eq + 1);
        key = key.substr(0, eq);
      } else if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) {
        value = argv[++i];
      }
      a.options[key] = value;
    } else {
      a.positional.push_back(arg);
    }
  }
  return a;
}


namespace {
const std::string* opt(const Args& a, const std::string& key) {
  auto it = a.options.find(key);
  return it == a.options.end() ? nullptr : &it->second;
}
}

void printUsage() {
  std::cout << R"(slotfill 0.1.0 — structured invoice extraction

Commands:
  extract       Extract fields from documents into validated JSON records
                --input <file|dir>   document file or directory
                --model <url>        llama.cpp server (or OpenAI-compatible) URL
                --model-id <id>      model name for the endpoint
                --out <dir>          runs directory (default: runs)
                --run-id <id>        run identifier (default: timestamped)
                [--temperature N] [--max-tokens N] [--seed N]
  evaluate      Evaluate predictions against dataset labels
                --dataset <labels.jsonl> --pred <results.jsonl>
                [--report out.json] [--compare other.jsonl]
  bench         Latency/throughput benchmark
                --input <dir> --model <url> --model-id <id> [--docs N]
  dataset-check Validate a dataset JSONL file and print a manifest summary
  prompt        Print the chat messages sent for a document (training parity)
                --input <file>
  validate      Parse an existing record file and print its status
)";
}

long long nowStampMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// Per-field metric table shared by the evaluate command.
json perFieldTable(const std::vector<json>& labels, const std::vector<json>& preds) {
  static const std::vector<std::string> kScalarFields = {
      "invoice_id", "issue_date", "due_date", "vendor_name", "vendor_tax_id",
      "po_number", "currency", "subtotal", "tax", "total", "payment_terms"};
  json fields;
  double p = 0, a = 0, c = 0;
  for (const auto& f : kScalarFields) {
    FieldMetric fm = computeFieldMetric(labels, preds, f);
    fields[f] = {{"exact", fm.exactMatch}, {"precision", fm.precision},
                 {"recall", fm.recall}, {"f1", fm.f1}};
    p += fm.counts.predicted;
    a += fm.counts.actual;
    c += fm.counts.correct;
  }
  double prec = p > 0 ? c / p : 0.0;
  double rec = a > 0 ? c / a : 0.0;
  double f1 = (prec + rec) > 0 ? 2 * prec * rec / (prec + rec) : 0.0;
  fields["micro"] = {{"exact", rec}, {"precision", prec}, {"recall", rec}, {"f1", f1}};

  FieldMetric liCount;
  std::map<std::string, const json*> byId;
  for (const auto& pr : preds) byId[pr.value("doc_id", "")] = &pr;
  for (const auto& l : labels) {
    auto it = byId.find(l.value("id", ""));
    if (it == byId.end()) continue;
    double actual = l.contains("labels") && l["labels"].contains("line_items") &&
                            l["labels"]["line_items"].is_array()
                        ? (double)l["labels"]["line_items"].size()
                        : 0.0;
    double predicted = it->second->contains("line_items") &&
                               (*it->second)["line_items"].is_array()
                           ? (double)(*it->second)["line_items"].size()
                           : 0.0;
    liCount.counts.actual += 1;
    liCount.counts.predicted += 1;
    if (actual == predicted) liCount.counts.correct += 1;
  }
  liCount.exactMatch = liCount.recall = liCount.precision =
      liCount.counts.actual > 0 ? liCount.counts.correct / liCount.counts.actual : 0.0;
  liCount.f1 = liCount.exactMatch;
  fields["line_item_count"] = {{"exact", liCount.exactMatch}, {"f1", liCount.f1}};
  return fields;
}

int cmdExtract(const Args& args) {
  std::string input = args.options.count("input") ? args.options.at("input") : "";
  std::string modelUrl = args.options.count("model") ? args.options.at("model") : "";
  std::string modelId = args.options.count("model-id") ? args.options.at("model-id") : "";
  std::string out = args.options.count("out") ? args.options.at("out") : "runs";
  std::string runId = args.options.count("run-id")
                          ? args.options.at("run-id")
                          : "run-" + std::to_string(nowStampMs());
  if (input.empty()) {
    std::cerr << "error: --input is required\n";
    return 2;
  }
  if (modelUrl.empty()) {
    std::cerr << "error: --model is required (e.g. --model http://localhost:8080 "
                 "--model-id qwen2.5-0.5b-instruct)\n";
    return 2;
  }

  PipelineConfig cfg;
  cfg.runId = runId;
  if (args.options.count("temperature")) cfg.gen.temperature = std::stod((*opt(args, "temperature")));
  if (args.options.count("max-tokens")) cfg.gen.maxTokens = std::stoi((*opt(args, "max-tokens")));
  if (args.options.count("seed")) cfg.gen.seed = std::stoll((*opt(args, "seed")));

  Schema schema = invoiceSchema();
  OpenAICompatModel model(modelUrl, modelId);
  ExtractionPipeline pipeline(schema, &model, cfg);
  RunStore store = RunStore::open(out);

  auto files = collectDocuments(input);
  if (files.empty()) {
    std::cerr << "error: no documents found at " << input << "\n";
    return 2;
  }
  BatchResult br = runBatch(files, pipeline, store);
  std::cout << "run " << br.runId << ": processed " << br.processed << " docs -> ok "
            << br.ok << ", needs_review " << br.needsReview << ", abstained " << br.abstained
            << "\nresults: " << br.resultsPath << "\n";
  return 0;
}

int cmdEvaluate(const Args& args) {
  std::string dataset = args.options.count("dataset") ? args.options.at("dataset") : "";
  std::string pred = args.options.count("pred") ? args.options.at("pred") : "";
  if (dataset.empty() || pred.empty()) {
    std::cerr << "error: --dataset and --pred are required\n";
    return 2;
  }
  auto labels = RunStore::loadJsonl(dataset);
  auto predictions = RunStore::loadJsonl(pred);
  if (labels.empty() || predictions.empty()) {
    std::cerr << "error: empty dataset or predictions\n";
    return 2;
  }

  json report;
  report["counts"] = {{"labels", labels.size()}, {"predictions", predictions.size()}};

  EvalReport rep = evaluate(labels, predictions);
  report["aggregate"] = rep.toJson();
  report["per_field"] = perFieldTable(labels, predictions);

  // synthetic-only subset (labels carry a "synthetic" flag)
  std::vector<json> synLabels, synPreds;
  std::map<std::string, bool> syn;
  for (const auto& l : labels) syn[l.value("id", "")] = l.value("synthetic", false);
  for (const auto& pr : predictions)
    if (syn[pr.value("doc_id", "")]) synPreds.push_back(pr);
  for (const auto& l : labels)
    if (l.value("synthetic", false)) synLabels.push_back(l);
  if (!synLabels.empty()) {
    report["synthetic_only"] = {{"aggregate", evaluate(synLabels, synPreds).toJson()},
                                {"per_field", perFieldTable(synLabels, synPreds)}};
  }

  // abstention quality: labels flagged "uncertain" should not be ok records
  {
    std::map<std::string, bool> uncertain;
    for (const auto& l : labels) uncertain[l.value("id", "")] = l.value("uncertain", false);
    int tp = 0, fp = 0, fn = 0, tn = 0;
    for (const auto& p : predictions) {
      auto it = uncertain.find(p.value("doc_id", ""));
      if (it == uncertain.end()) continue;
      bool flagged = p.value("status", "abstained") != "ok";
      if (it->second && flagged) ++tp;
      else if (it->second && !flagged) ++fn;
      else if (!it->second && flagged) ++fp;
      else ++tn;
    }
    double prec = (tp + fp) > 0 ? (double)tp / (tp + fp) : 0.0;
    double rec = (tp + fn) > 0 ? (double)tp / (tp + fn) : 0.0;
    report["abstention"] = {{"tp", tp}, {"fp", fp}, {"fn", fn}, {"tn", tn},
                            {"precision", prec}, {"recall", rec},
                            {"f1", (prec + rec) > 0 ? 2 * prec * rec / (prec + rec) : 0.0}};
  }

  if (args.options.count("compare")) {
    auto preds2 = RunStore::loadJsonl((*opt(args, "compare")));
    EvalReport rep2 = evaluate(labels, preds2);
    report["comparison"] = compareReports(rep2, rep);  // baseline = --compare
  }

  if (args.options.count("report")) {
    RunStore::writeJson((*opt(args, "report")), report);
    std::cout << "report written to " << (*opt(args, "report")) << "\n";
  }
  std::cout << report.dump(2) << "\n";
  return 0;
}

int cmdBench(const Args& args) {
  std::string input = args.options.count("input") ? args.options.at("input") : "";
  std::string modelUrl = args.options.count("model") ? args.options.at("model") : "";
  std::string modelId = args.options.count("model-id") ? args.options.at("model-id") : "";
  if (input.empty() || modelUrl.empty()) {
    std::cerr << "error: --input and --model are required\n";
    return 2;
  }
  int maxDocs = 50;
  if (args.options.count("docs")) maxDocs = std::stoi((*opt(args, "docs")));
  auto files = collectDocuments(input);
  if ((int)files.size() > maxDocs) files.resize(maxDocs);

  PipelineConfig cfg;
  cfg.runId = "bench";
  OpenAICompatModel model(modelUrl, modelId);

  std::vector<long long> lat;
  for (const auto& f : files) {
    Document doc = loadDocumentFile(f);
    NormalizedDocument nd = normalize(doc);
    auto messages = ExtractionPipeline::buildMessages(invoiceSchema(), nd.text, 0);
    auto t0 = std::chrono::steady_clock::now();
    GenResult r = model.chat(messages, cfg.gen);
    auto t1 = std::chrono::steady_clock::now();
    if (r.ok)
      lat.push_back(
          std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
  }
  if (lat.empty()) {
    std::cerr << "error: no successful inferences\n";
    return 1;
  }
  std::sort(lat.begin(), lat.end());
  long long total = 0;
  for (long long l : lat) total += l;
  json out;
  out["docs"] = lat.size();
  out["latency_p50_ms"] = lat[lat.size() / 2];
  out["latency_p95_ms"] = lat[std::min(lat.size() - 1, (size_t)((double)lat.size() * 0.95))];
  out["latency_mean_ms"] = total / (long long)lat.size();
  out["throughput_docs_per_minute"] = total > 0
                                         ? (double)lat.size() / ((double)total / 60000.0)
                                         : 0.0;
  std::cout << out.dump(2) << "\n";
  return 0;
}

int cmdDatasetCheck(const Args& args) {
  std::string dataset = args.options.count("dataset") ? args.options.at("dataset") : "";
  if (dataset.empty()) {
    std::cerr << "error: --dataset is required\n";
    return 2;
  }
  auto rows = RunStore::loadJsonl(dataset);
  if (rows.empty()) {
    std::cerr << "error: no rows\n";
    return 1;
  }
  json summary;
  summary["rows"] = rows.size();
  int syn = 0, uncer = 0, missingLabels = 0;
  std::map<std::string, int> splitCounts;
  for (const auto& r : rows) {
    if (r.value("synthetic", false)) ++syn;
    if (r.value("uncertain", false)) ++uncer;
    splitCounts[r.value("split", "none")]++;
    if (!r.contains("labels")) ++missingLabels;
  }
  summary["synthetic"] = syn;
  summary["uncertain"] = uncer;
  summary["missing_labels"] = missingLabels;
  summary["splits"] = splitCounts;
  std::ifstream in(dataset, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  summary["sha256"] = sha256Hex(ss.str());
  std::cout << summary.dump(2) << "\n";
  return 0;
}

// Prints the chat messages the pipeline would send for a document as JSON.
// Used by the prompt-parity test to keep training and inference identical.
int cmdPrompt(const Args& args) {
  std::string input = args.options.count("input") ? args.options.at("input") : "";
  if (input.empty()) {
    std::cerr << "error: --input is required\n";
    return 2;
  }
  Document doc = loadDocumentFile(input);
  NormalizedDocument nd = normalize(doc);
  auto msgs = ExtractionPipeline::buildMessages(invoiceSchema(), nd.text, 0);
  json out = json::array();
  for (const auto& m : msgs) out.push_back({{"role", m.role}, {"content", m.content}});
  std::cout << out.dump() << "\n";
  return 0;
}

int cmdValidate(const Args& args) {
  std::string input = args.options.count("input") ? args.options.at("input") : "";
  if (input.empty()) {
    std::cerr << "error: --input is required\n";
    return 2;
  }
  std::ifstream in(input);
  if (!in) {
    std::cerr << "error: cannot open " << input << "\n";
    return 2;
  }
  std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  json j = json::parse(content, nullptr, false);
  if (j.is_discarded()) {
    std::cout << "invalid JSON\n";
    return 1;
  }
  std::cout << "record parsed. status=" << j.value("status", "?") << ", issues="
            << (j.contains("issues") ? (long long)j["issues"].size() : 0) << "\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  Args args = parseArgs(argc, argv);
  if (args.command.empty() || args.command == "help" || args.command == "--help") {
    printUsage();
    return 0;
  }
  try {
    if (args.command == "extract") return cmdExtract(args);
    if (args.command == "evaluate") return cmdEvaluate(args);
    if (args.command == "bench") return cmdBench(args);
    if (args.command == "dataset-check") return cmdDatasetCheck(args);
    if (args.command == "prompt") return cmdPrompt(args);
    if (args.command == "validate") return cmdValidate(args);
    std::cerr << "unknown command: " << args.command << "\n";
    printUsage();
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "fatal: " << e.what() << "\n";
    return 1;
  }
}
