#include <gtest/gtest.h>
#include <string>

#define OBSERVER_FILTER_STATS 1
#define OBSERVER_NODE_CONFIG 1
#include "observer/ObserverCommand.h"
#include "helpers/MQTTNodeConfigJson.h"

using observer::parseNodeConfigRequest;

TEST(NodeConfigRequest, AcceptsACanonicalOffsetOnly) {
  uint32_t offset = 99;
  EXPECT_TRUE(parseNodeConfigRequest("get config.stats 0", offset));
  EXPECT_EQ(0u, offset);
  EXPECT_TRUE(parseNodeConfigRequest("get config.stats 4095", offset));
  EXPECT_EQ(4095u, offset);
  for (const char* bad : {"get config.stats", "get config.stats ", "get config.stats 00", "get config.stats 4096",
                          "get config.stats -1", "get config.stats 1 ", "get config.stats 1;reboot"}) {
    EXPECT_FALSE(parseNodeConfigRequest(bad, offset)) << bad;
  }
}

TEST(NodeConfigRequest, AllowsReadingAndNothingElse) {
  EXPECT_TRUE(observer::isAllowedReadCommand("get config.stats 512"));
  EXPECT_TRUE(observer::isAllowedReadCommand("get filter.stats 512"));
  for (const char* bad : {"get config", "set name x", "get guest.password", "password x", "reboot"}) {
    EXPECT_FALSE(observer::isAllowedReadCommand(bad)) << bad;
  }
}

static std::string toJson(const MQTTNodeConfigView& v) {
  JsonDocument doc;
  MQTTNodeConfigJson::fill(doc.to<JsonObject>(), v);
  EXPECT_FALSE(doc.overflowed());
  std::string out;
  serializeJson(doc, out);
  return out;
}

TEST(NodeConfigJson, UsesDmcKeysAndShowsALocationOnlyWhenShared) {
  MQTTNodeConfigView v;
  v.node_name = "Test";
  v.freq = 869.618f; v.bw = 62.5f; v.sf = 7; v.cr = 5;
  v.scopes[0] = {"nl", true, "*"};
  v.scope_count = 1;

  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, toJson(v)));
  for (const char* section : {"radio", "repeat", "region_gate", "battery_gate", "clock_mesh", "radio2", "fleet",
                              "region", "gps", "power", "room"}) {
    EXPECT_TRUE(doc[section].is<JsonObject>()) << section;
  }
  EXPECT_STREQ("Test", doc["node_name"]);
  EXPECT_STREQ("nl", doc["region"]["scopes"][0]["name"]);
  EXPECT_FALSE(doc["owner_info"].is<const char*>());
  EXPECT_FALSE(doc["gps"]["lat"].is<double>());

  v.has_location = true; v.lat = 52.1; v.lon = 5.2;
  // compare the text: ArduinoJson's own parser reads short numbers back as float
  EXPECT_NE(std::string::npos, toJson(v).find("\"lat\":52.1,\"lon\":5.2}"));
}

TEST(NodeConfigJson, TheLargestMessageFitsTheBuffer) {
  static const std::string name(30, 'r');
  static const std::string owner(119, '"');   // every character needs escaping
  MQTTNodeConfigView v;
  v.node_name = "NNNNNNNNNNNNNNNNNNNNNNNNNNNNNNN";
  v.owner_info = owner.c_str();
  v.region_home = name.c_str(); v.region_default = name.c_str();
  v.freq = 2499.123456f; v.bw = 500.0f; v.airtime_factor = 9.999999f; v.rx_delay = 20.123456f;
  v.tx_delay_factor = 1.234567f; v.direct_tx_delay_factor = 1.234567f; v.adc_multiplier = 9.999999f;
  v.uptime_secs = UINT32_MAX; v.gps_interval = UINT32_MAX;
  v.has_location = true; v.lat = -89.123456789; v.lon = -179.123456789;
  for (int i = 0; i < MQTTNodeConfigView::MAX_SCOPES; i++) v.scopes[i] = {name.c_str(), false, name.c_str()};
  v.scope_count = MQTTNodeConfigView::MAX_SCOPES;
  EXPECT_LT(toJson(v).size(), observer::kNodeConfigBytes);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
