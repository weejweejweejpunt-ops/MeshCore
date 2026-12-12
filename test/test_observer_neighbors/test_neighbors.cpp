#include <gtest/gtest.h>
#include <string>
#include <vector>

#define OBSERVER_FILTER_STATS 1
#define OBSERVER_NEIGHBOR_SCAN 1
#include "observer/ObserverCommand.h"
#include "helpers/MQTTNeighborsJson.h"

using observer::NeighborStatus;

namespace {

constexpr int kSlots = 4;

struct FakeMesh {
  std::vector<std::string> slots = std::vector<std::string>(kSlots);   // "" = empty
  int discovers = 0;
  std::vector<uint8_t> queried;   // first id byte, in order
  bool can_send = true;
  uint32_t next_tag = 100;

  void scanDiscover() { ++discovers; }
  const uint8_t* scanNeighbor(int slot) {
    return slots[slot].empty() ? nullptr : reinterpret_cast<const uint8_t*>(slots[slot].data());
  }
  bool scanQuery(const uint8_t* id, uint32_t& tag) {
    if (!can_send) return false;
    tag = next_tag++;
    queried.push_back(id[0]);
    return true;
  }
};

std::string id(char c) { return std::string(observer::kNeighborIdBytes, c); }

std::vector<uint8_t> answer(uint32_t tag, const std::string& names) {
  std::vector<uint8_t> data(8 + names.size() + 5, 0);   // padded like a decrypted payload
  memcpy(data.data(), &tag, 4);
  memcpy(data.data() + 8, names.data(), names.size());
  return data;
}

const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

typedef observer::NeighborScan<kSlots> Scan;

}  // namespace

TEST(NeighborRequest, ParsesAndIsAllowed) {
  uint32_t offset = 99;
  EXPECT_TRUE(observer::parseNeighborReportRequest("get neighbors.stats 512", offset));
  EXPECT_EQ(offset, 512u);
  EXPECT_TRUE(observer::isAllowedReadCommand("get neighbors.stats 0"));
  EXPECT_FALSE(observer::isAllowedReadCommand("get neighbors.stats 8192"));
  EXPECT_FALSE(observer::isAllowedReadCommand("get neighbors.stats 00"));
  EXPECT_FALSE(observer::isAllowedReadCommand("discover.neighbors"));
  EXPECT_FALSE(observer::isAllowedReadCommand("neighbors"));
}

TEST(NeighborScan, StaysSilentUntilAHostAsks) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[0] = id('a');
  for (uint32_t t = 0; t < 600000; t += 1000) scan.loop(t, mesh);
  EXPECT_EQ(mesh.discovers, 0);
  EXPECT_TRUE(mesh.queried.empty());
  EXPECT_FALSE(scan.ready());
}

TEST(NeighborScan, DiscoversThenAsksEachNeighbourInTurn) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[0] = id('a');
  mesh.slots[2] = id('c');
  scan.hostAsked(1000);
  scan.loop(1000, mesh);
  EXPECT_EQ(mesh.discovers, 1);
  scan.loop(60999, mesh);
  EXPECT_TRUE(mesh.queried.empty());

  mesh.slots[3] = id('d');                  // heard because of the discover
  scan.loop(61000, mesh);                   // the discover window closes
  scan.loop(61001, mesh);
  ASSERT_EQ(mesh.queried.size(), 1u);
  ASSERT_NE(scan.pendingId(), nullptr);
  EXPECT_EQ(scan.pendingId()[0], 'a');
  scan.loop(61002, mesh);
  EXPECT_EQ(mesh.queried.size(), 1u) << "one at a time";

  std::vector<uint8_t> wrong = answer(999, "xx");
  EXPECT_FALSE(scan.onResponse(wrong.data(), wrong.size()));
  std::vector<uint8_t> a = answer(100, "*,nl,nl-ut");
  EXPECT_FALSE(scan.onResponse(a.data(), 7));
  EXPECT_TRUE(scan.onResponse(a.data(), a.size()));
  EXPECT_EQ(scan.pendingId(), nullptr);
  EXPECT_FALSE(scan.onResponse(a.data(), a.size())) << "only once";

  scan.loop(62000, mesh);                   // asks 'c'
  scan.loop(62000 + 20000, mesh);           // no answer
  scan.loop(82001, mesh);                   // asks 'd'
  mesh.can_send = true;
  std::vector<uint8_t> d = answer(102, "nl");
  EXPECT_TRUE(scan.onResponse(d.data(), d.size()));
  EXPECT_FALSE(scan.ready());
  scan.loop(83000, mesh);
  EXPECT_TRUE(scan.ready());
  EXPECT_FALSE(scan.busy());
  EXPECT_EQ(mesh.queried, (std::vector<uint8_t>{'a', 'c', 'd'}));

  const char* scopes;
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "*,nl,nl-ut");
  EXPECT_EQ(scan.result(2, bytes(mesh.slots[2]), scopes), NeighborStatus::Timeout);
  EXPECT_STREQ(scopes, "");
  EXPECT_EQ(scan.result(3, bytes(mesh.slots[3]), scopes), NeighborStatus::Responded);
  EXPECT_EQ(scan.result(1, bytes(id('b')), scopes), NeighborStatus::NotQueried);
  EXPECT_EQ(scan.result(0, bytes(id('z')), scopes), NeighborStatus::NotQueried) << "slot reused";
  EXPECT_STREQ(scopes, "");
}

TEST(NeighborScan, ReportsAFullPacketPool) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[1] = id('b');
  mesh.can_send = false;
  scan.hostAsked(0);
  scan.loop(0, mesh);
  scan.loop(60000, mesh);
  scan.loop(60001, mesh);
  scan.loop(60002, mesh);
  EXPECT_TRUE(scan.ready());
  const char* scopes;
  EXPECT_EQ(scan.result(1, bytes(mesh.slots[1]), scopes), NeighborStatus::SendFailed);
}

TEST(NeighborScan, RepeatsOnceADayWhileTheHostKeepsAsking) {
  Scan scan;
  FakeMesh mesh;                            // no neighbours: only the discover
  const uint32_t start = 0xFFFF0000u;       // millis() wraps during the day
  scan.hostAsked(start);
  scan.loop(start, mesh);
  scan.loop(start + 60000, mesh);
  scan.loop(start + 60001, mesh);
  EXPECT_TRUE(scan.ready());

  const uint32_t day = observer::kNeighborScanIntervalMs;
  scan.hostAsked(start + day - 1000);
  scan.loop(start + day - 1000, mesh);
  EXPECT_EQ(mesh.discovers, 1);
  scan.loop(start + day, mesh);
  EXPECT_EQ(mesh.discovers, 2);
  EXPECT_TRUE(scan.ready()) << "the previous list stays available";

  scan.loop(start + day + 60000, mesh);
  scan.loop(start + day + 60001, mesh);
  scan.loop(start + 3 * day, mesh);         // host gone for two days
  EXPECT_EQ(mesh.discovers, 2);
  scan.hostAsked(start + 3 * day);
  scan.loop(start + 3 * day, mesh);
  EXPECT_EQ(mesh.discovers, 3);
}

TEST(NeighborScan, AManualRoundAsksTheKnownNeighboursWithoutADiscover) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[0] = id('a');
  mesh.slots[2] = id('c');
  EXPECT_EQ(scan.startNow(5000, mesh), 2) << "no host has to ask first";
  EXPECT_EQ(mesh.discovers, 0);
  EXPECT_TRUE(scan.busy());
  scan.loop(5000, mesh);                    // asks 'a'
  ASSERT_EQ(mesh.queried.size(), 1u);
  EXPECT_EQ(scan.startNow(5001, mesh), -1) << "one round at a time";

  std::vector<uint8_t> a = answer(100, "nl,nl-ut");
  EXPECT_TRUE(scan.onResponse(a.data(), a.size()));
  scan.loop(5002, mesh);                    // asks 'c'
  scan.loop(5002 + 20000, mesh);            // no answer
  scan.loop(25003, mesh);                   // nothing left
  EXPECT_TRUE(scan.ready());
  EXPECT_FALSE(scan.busy());
  EXPECT_EQ(mesh.discovers, 0);
  EXPECT_EQ(mesh.queried, (std::vector<uint8_t>{'a', 'c'}));

  const char* scopes;
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "nl,nl-ut");
  EXPECT_EQ(scan.result(2, bytes(mesh.slots[2]), scopes), NeighborStatus::Timeout);
}

TEST(NeighborScan, ReportsANeighbourThatAnsweredBeforeAsRespondedWithItsLastRegions) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[0] = id('a');
  mesh.slots[1] = id('b');
  mesh.slots[2] = id('c');
  const char* scopes;

  // Round 1: a and b answer, c does not.
  EXPECT_EQ(scan.startNow(0, mesh), 3);
  scan.loop(0, mesh);
  std::vector<uint8_t> a = answer(100, "nl,nl-ut");
  EXPECT_TRUE(scan.onResponse(a.data(), a.size()));
  scan.loop(1, mesh);
  std::vector<uint8_t> b = answer(101, "nl");
  EXPECT_TRUE(scan.onResponse(b.data(), b.size()));
  scan.loop(2, mesh);
  scan.loop(2 + 20000, mesh);               // c: no answer
  scan.loop(20003, mesh);
  ASSERT_TRUE(scan.ready());
  EXPECT_EQ(scan.result(2, bytes(mesh.slots[2]), scopes), NeighborStatus::Timeout);
  EXPECT_STREQ(scopes, "") << "never answered";

  // Round 2: a does not answer, b answers with another list, c answers now.
  EXPECT_EQ(scan.startNow(100000, mesh), 3);
  scan.loop(100000, mesh);                  // asks a
  scan.loop(100000 + 20000, mesh);          // no answer
  scan.loop(120001, mesh);                  // asks b
  std::vector<uint8_t> b2 = answer(104, "nl,nl-zh");
  EXPECT_TRUE(scan.onResponse(b2.data(), b2.size()));
  scan.loop(120002, mesh);                  // asks c
  std::vector<uint8_t> c = answer(105, "*");
  EXPECT_TRUE(scan.onResponse(c.data(), c.size()));
  scan.loop(120003, mesh);
  ASSERT_FALSE(scan.busy());
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::Responded)
      << "no answer now, but it answered in round 1";
  EXPECT_STREQ(scopes, "nl,nl-ut");
  EXPECT_EQ(scan.result(1, bytes(mesh.slots[1]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "nl,nl-zh");
  EXPECT_EQ(scan.result(2, bytes(mesh.slots[2]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "*");

  // Round 3: nothing can be sent. The earlier answers are still reported.
  mesh.can_send = false;
  EXPECT_EQ(scan.startNow(300000, mesh), 3);
  for (uint32_t t = 300000; t < 300010; ++t) scan.loop(t, mesh);
  ASSERT_FALSE(scan.busy());
  EXPECT_EQ(scan.result(1, bytes(mesh.slots[1]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "nl,nl-zh");

  // A neighbour that answers with no regions at all replaces the old list, and stays
  // `Responded` (with none) when it does not answer later.
  mesh.can_send = true;
  mesh.slots[0] = "";
  mesh.slots[2] = "";
  EXPECT_EQ(scan.startNow(400000, mesh), 1);
  scan.loop(400000, mesh);                  // asks b
  std::vector<uint8_t> none = answer(mesh.next_tag - 1, "");
  EXPECT_TRUE(scan.onResponse(none.data(), none.size()));
  scan.loop(400001, mesh);
  EXPECT_EQ(scan.result(1, bytes(mesh.slots[1]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "");
  EXPECT_EQ(scan.startNow(500000, mesh), 1);
  scan.loop(500000, mesh);                  // asks b again
  scan.loop(520000, mesh);                  // no answer
  scan.loop(520001, mesh);
  EXPECT_EQ(scan.result(1, bytes(mesh.slots[1]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "");
}

TEST(NeighborScan, ANewNeighbourInASlotDoesNotInheritTheOldAnswer) {
  Scan scan;
  FakeMesh mesh;
  mesh.slots[0] = id('a');
  const char* scopes;
  EXPECT_EQ(scan.startNow(0, mesh), 1);
  scan.loop(0, mesh);
  std::vector<uint8_t> a = answer(100, "nl,nl-ut");
  EXPECT_TRUE(scan.onResponse(a.data(), a.size()));
  scan.loop(1, mesh);
  ASSERT_FALSE(scan.busy());

  mesh.slots[0] = id('z');                  // a is replaced by z, who does not answer
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::NotQueried);
  EXPECT_STREQ(scopes, "");
  EXPECT_EQ(scan.startNow(100000, mesh), 1);
  scan.loop(100000, mesh);
  scan.loop(120000, mesh);                  // no answer
  scan.loop(120001, mesh);                  // nothing left
  ASSERT_FALSE(scan.busy());
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::Timeout)
      << "z never answered";
  EXPECT_STREQ(scopes, "");
  EXPECT_EQ(scan.result(0, bytes(id('a')), scopes), NeighborStatus::NotQueried);

  // z answers later; then a no-answer round keeps what z said.
  EXPECT_EQ(scan.startNow(200000, mesh), 1);
  scan.loop(200000, mesh);
  std::vector<uint8_t> z = answer(mesh.next_tag - 1, "nl-zh");
  EXPECT_TRUE(scan.onResponse(z.data(), z.size()));
  scan.loop(200001, mesh);
  EXPECT_EQ(scan.result(0, bytes(mesh.slots[0]), scopes), NeighborStatus::Responded);
  EXPECT_STREQ(scopes, "nl-zh");
}

TEST(NeighborScan, AManualRoundNeedsKnownNeighboursAndNoRoundInProgress) {
  Scan scan;
  FakeMesh mesh;
  EXPECT_EQ(scan.startNow(0, mesh), 0);
  EXPECT_FALSE(scan.busy());
  EXPECT_FALSE(scan.ready());

  scan.hostAsked(0);
  scan.loop(0, mesh);                       // the daily round has started: discover
  mesh.slots[1] = id('b');
  EXPECT_EQ(scan.startNow(10, mesh), -1) << "also while the discover runs";
  EXPECT_EQ(mesh.discovers, 1);
}

TEST(NeighborScan, AManualRoundRestartsTheDailyClock) {
  Scan scan;
  FakeMesh mesh;
  const uint32_t day = observer::kNeighborScanIntervalMs;
  scan.hostAsked(0);
  scan.loop(0, mesh);                       // daily round: discover, no neighbours yet
  scan.loop(60000, mesh);
  scan.loop(60001, mesh);
  ASSERT_TRUE(scan.ready());
  EXPECT_EQ(mesh.discovers, 1);

  const uint32_t manual = day / 2;
  mesh.slots[0] = id('a');
  EXPECT_EQ(scan.startNow(manual, mesh), 1);
  scan.loop(manual, mesh);
  scan.loop(manual + 20000, mesh);          // times out
  scan.loop(manual + 20001, mesh);
  ASSERT_FALSE(scan.busy());

  scan.hostAsked(day);
  scan.loop(day, mesh);                     // a day after the first round, but not after the manual one
  EXPECT_EQ(mesh.discovers, 1);
  scan.hostAsked(manual + day);
  scan.loop(manual + day, mesh);
  EXPECT_EQ(mesh.discovers, 2);
}

TEST(NeighborScan, RepliesToTheCommand) {
  char reply[160];
  observer::formatNeighborScanReply(reply, 12);
  EXPECT_STREQ(reply, "OK - asking 12 neighbours, up to 240 s");
  observer::formatNeighborScanReply(reply, 0);
  EXPECT_STREQ(reply, "Err - no neighbours known yet");
  observer::formatNeighborScanReply(reply, -1);
  EXPECT_STREQ(reply, "Err - a round is already running");
}

TEST(NeighborScopes, DropsWhatCannotGoIntoJson) {
  char out[observer::kNeighborScopeBytes];
  const uint8_t raw[] = {'n', 'l', 0x01, 0xFF, 0xC3, 0xA2, 0xC3, 0, 'x'};
  observer::copyNeighborScopes(out, raw, sizeof(raw));
  EXPECT_STREQ(out, "nl??\xC3\xA2?");

  std::string longer(94, 'a');
  longer += "\xC3\xA2tail";                 // the 2-byte character does not fit
  observer::copyNeighborScopes(out, bytes(longer), longer.size());
  EXPECT_EQ(std::string(out), std::string(94, 'a'));
}

TEST(NeighborsJson, HasTheKeysOfDmcObservers) {
  char out[observer::kNeighborReportBytes];
  MQTTNeighborsJson json(out, sizeof(out));
  ASSERT_TRUE(json.begin("*,nl", "nl"));
  EXPECT_TRUE(json.add("AABB", 11.75f, true, 42, "nl,nl-ut", "responded"));
  EXPECT_TRUE(json.add("CCDD", -6.25f, false, 0, "", "timeout"));
  const size_t length = json.finish(2, 2, false);
  ASSERT_EQ(length, strlen(out));

  JsonDocument doc;
  ASSERT_EQ(deserializeJson(doc, out), DeserializationError::Ok) << out;
  EXPECT_STREQ(doc["self"]["scopes"], "*,nl");
  EXPECT_STREQ(doc["self"]["default_scope"], "nl");
  EXPECT_EQ(doc["total_neighbors"], 2);
  EXPECT_EQ(doc["queried_neighbors"], 2);
  EXPECT_EQ(doc["truncated"], false);
  ASSERT_EQ(doc["neighbors"].size(), 2u);
  EXPECT_STREQ(doc["neighbors"][0]["pubkey"], "AABB");
  EXPECT_EQ(doc["neighbors"][0]["snr"].as<float>(), 11.75f);
  EXPECT_EQ(doc["neighbors"][0]["heard_secs_ago"], 42);
  EXPECT_STREQ(doc["neighbors"][0]["scopes"], "nl,nl-ut");
  EXPECT_STREQ(doc["neighbors"][0]["status"], "responded");
  EXPECT_TRUE(doc["neighbors"][1]["heard_secs_ago"].isNull());
}

TEST(NeighborsJson, StaysValidWhenTheBufferFills) {
  char out[600];
  MQTTNeighborsJson json(out, sizeof(out));
  ASSERT_TRUE(json.begin("", "*"));
  const std::string key(64, 'F');
  int added = 0;
  while (added < 50 && json.add(key.c_str(), 1.0f, true, 100000, "nl,nl-ut,nl-ut-utr", "responded")) ++added;
  EXPECT_GT(added, 0);
  EXPECT_LT(added, 50);
  ASSERT_GT(json.finish(50, 50, true), 0u);
  JsonDocument doc;
  ASSERT_EQ(deserializeJson(doc, out), DeserializationError::Ok) << out;
  EXPECT_EQ(doc["neighbors"].size(), static_cast<size_t>(added));
  EXPECT_EQ(doc["truncated"], true);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
