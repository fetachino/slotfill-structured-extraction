#include "doctest/doctest.h"

#include "slotfill/model.hpp"

using namespace slotfill;

TEST_CASE("fixture model returns queued responses in order") {
  FixtureModel m({"{\"invoice_id\": \"A\"}", "{\"invoice_id\": \"B\"}"});
  std::vector<ChatMessage> msgs = {{"user", "doc"}};
  auto r1 = m.chat(msgs, {});
  CHECK(r1.ok);
  CHECK(r1.text.find("A") != std::string::npos);
  auto r2 = m.chat(msgs, {});
  CHECK(r2.ok);
  CHECK(r2.text.find("B") != std::string::npos);
}

TEST_CASE("fixture model abstains by default when queue empty") {
  FixtureModel m;
  std::vector<ChatMessage> msgs = {{"user", "doc"}};
  auto r = m.chat(msgs, {});
  CHECK(r.ok);
  CHECK(r.text.find("null") != std::string::npos);
}

TEST_CASE("fixture model failure path simulates runtime errors") {
  FixtureModel m;
  m.failWith("connection timeout");
  std::vector<ChatMessage> msgs = {{"user", "doc"}};
  auto r = m.chat(msgs, {});
  CHECK_FALSE(r.ok);
  CHECK(r.error.find("timeout") != std::string::npos);
}

TEST_CASE("model info is labeled as fixture backend") {
  FixtureModel m;
  CHECK(m.info().backend == "fixture");
}
