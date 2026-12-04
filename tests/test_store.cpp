#include "doctest/doctest.h"

#include <filesystem>

#include "slotfill/store.hpp"

using namespace slotfill;
using nlohmann::json;

TEST_CASE("sha256 matches known vectors") {
  CHECK(sha256Hex("") ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256Hex("abc") ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256Hex("The quick brown fox jumps over the lazy dog") ==
        "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
}

TEST_CASE("run store writes and reads results") {
  RunStore store = RunStore::open("build/test_runs");
  std::string runId = "unit-run-1";
  json meta = {{"run_id", runId}, {"schema", "invoice/v1"}};
  std::string dir = store.createRun(meta);
  CHECK(std::filesystem::exists(dir + "/run.json"));

  json rec = {{"doc_id", "d1"}, {"status", "ok"}};
  json raw = {{"doc_id", "d1"}, {"raw", "x"}};
  store.appendResult(dir, rec, raw);
  store.appendResult(dir, rec, raw);

  auto results = RunStore::loadResults(dir + "/results.jsonl");
  CHECK(results.size() == 2);
  CHECK(results[0]["status"] == "ok");
  auto raws = RunStore::loadJsonl(dir + "/raw.jsonl");
  CHECK(raws.size() == 2);
}

TEST_CASE("run id sanitization prevents path traversal") {
  RunStore store = RunStore::open("build/test_runs");
  json meta = {{"run_id", "../../evil"}};
  std::string dir = store.createRun(meta);
  CHECK(dir.find("evil") != std::string::npos);
  CHECK(dir.find("..") == std::string::npos);
}
