#pragma once

#include <ArduinoJson.h>
#include <stdint.h>

// The node-settings message for the MQTT `config` topic. The keys follow
// MQTTMessageBuilder::buildConfigMessage on dmc-observer-dev. Left out: the sections
// this build has no settings for (mqtt, alert, snmp, timezone, bridge) and owner_key.
// Passwords and keys are not part of the view at all.
struct MQTTNodeConfigView {
  static const int MAX_SCOPES = 16;

  uint32_t uptime_secs = 0;
  uint16_t boot_id = 0;

  const char* node_name = nullptr;
  const char* owner_info = nullptr;   // free text; omitted when empty
  uint16_t advert_interval_min = 0;
  uint16_t flood_advert_interval_hrs = 0;

  float freq = 0, bw = 0;
  uint8_t sf = 0, cr = 0;
  int8_t tx_power = 0;
  uint8_t cad = 0, interference_threshold = 0;
  uint8_t rxgain = 0, fem_rxgain = 0, fem_txgain = 0;
  float airtime_factor = 0, rx_delay = 0, tx_delay_factor = 0, direct_tx_delay_factor = 0;
  uint16_t agc_reset_interval = 0;
  uint8_t path_hash_mode = 0, multi_acks = 0;
  uint8_t extra_sf[4] = {};
  uint8_t rxps = 0;

  uint8_t disable_fwd = 0, flood_max = 0, flood_max_unscoped = 0, flood_max_advert = 0, loop_detect = 0;

  bool rg_enabled = false;
  uint8_t rg_threshold = 0, rg_hysteresis = 0;
  bool bg_enabled = false;
  uint16_t bg_cut_mv = 0, bg_resume_mv = 0;
  bool clock_mesh = false;
  uint8_t clock_mesh_quorum = 0;
  uint16_t clock_mesh_window = 0, clock_mesh_timeout = 0;

  bool r2_enabled = false;
  float r2_freq = 0, r2_bw = 0;
  uint8_t r2_sf = 0, r2_cr = 0;
  uint16_t r2_period_s = 0, r2_window_ms = 0, r2_wait_ms = 0, r2_ttl_s = 0;
  uint8_t r2_tx = 0, r2_cross = 0, r2_dir = 0;

  bool fleet_enabled = false;

  const char* region_home = nullptr;
  const char* region_default = nullptr;
  bool region_wildcard_flood = false;
  struct Scope { const char* name; bool flood; const char* parent; };
  Scope scopes[MAX_SCOPES] = {};
  int scope_count = 0;

  uint8_t gps_enabled = 0;
  uint32_t gps_interval = 0;
  uint8_t advert_loc_policy = 0;
  bool has_location = false;   // only when the node shares it in its adverts
  double lat = 0, lon = 0;

  uint8_t powersaving = 0;
  float adc_multiplier = 0;
  uint16_t cpu_freq = 0, cpu_mhz = 0;
  uint8_t allow_read_only = 0;
};

class MQTTNodeConfigJson {
  static void setIfText(JsonObject o, const char* key, const char* v) {
    if (v && v[0] != '\0') o[key] = v;
  }

public:
  static void fill(JsonObject root, const MQTTNodeConfigView& v) {
    root["uptime_secs"] = v.uptime_secs;
    root["boot_id"] = v.boot_id;
    setIfText(root, "node_name", v.node_name);
    setIfText(root, "owner_info", v.owner_info);
    root["advert_interval"] = v.advert_interval_min;
    root["flood_advert_interval"] = v.flood_advert_interval_hrs;

    JsonObject radio = root["radio"].to<JsonObject>();
    radio["freq"] = v.freq;
    radio["bw"] = v.bw;
    radio["sf"] = v.sf;
    radio["cr"] = v.cr;
    radio["tx_power"] = v.tx_power;
    radio["cad"] = v.cad;
    radio["interference_threshold"] = v.interference_threshold;
    radio["rxgain"] = v.rxgain;
    radio["fem_rxgain"] = v.fem_rxgain;
    radio["fem_txgain"] = v.fem_txgain;
    radio["airtime_factor"] = v.airtime_factor;
    radio["rx_delay"] = v.rx_delay;
    radio["tx_delay_factor"] = v.tx_delay_factor;
    radio["direct_tx_delay_factor"] = v.direct_tx_delay_factor;
    radio["agc_reset_interval"] = v.agc_reset_interval;
    radio["path_hash_mode"] = v.path_hash_mode;
    radio["multi_acks"] = v.multi_acks;
    JsonArray extra = radio["extra_sf"].to<JsonArray>();
    for (int i = 0; i < 4; i++) extra.add(v.extra_sf[i]);
    radio["rxps"] = v.rxps;

    JsonObject rep = root["repeat"].to<JsonObject>();
    rep["disable_fwd"] = v.disable_fwd;
    rep["flood_max"] = v.flood_max;
    rep["flood_max_unscoped"] = v.flood_max_unscoped;
    rep["flood_max_advert"] = v.flood_max_advert;
    rep["loop_detect"] = v.loop_detect;

    JsonObject rg = root["region_gate"].to<JsonObject>();
    rg["enabled"] = v.rg_enabled;
    rg["threshold"] = v.rg_threshold;
    rg["hysteresis"] = v.rg_hysteresis;

    JsonObject bg = root["battery_gate"].to<JsonObject>();
    bg["enabled"] = v.bg_enabled;
    bg["cut_mv"] = v.bg_cut_mv;
    bg["resume_mv"] = v.bg_resume_mv;

    JsonObject clk = root["clock_mesh"].to<JsonObject>();
    clk["enabled"] = v.clock_mesh;
    clk["quorum"] = v.clock_mesh_quorum;
    clk["window"] = v.clock_mesh_window;
    clk["timeout"] = v.clock_mesh_timeout;

    JsonObject r2 = root["radio2"].to<JsonObject>();
    r2["enabled"] = v.r2_enabled;
    r2["freq"] = v.r2_freq;
    r2["bw"] = v.r2_bw;
    r2["sf"] = v.r2_sf;
    r2["cr"] = v.r2_cr;
    r2["period_s"] = v.r2_period_s;
    r2["window_ms"] = v.r2_window_ms;
    r2["wait_ms"] = v.r2_wait_ms;
    r2["ttl_s"] = v.r2_ttl_s;
    r2["tx"] = v.r2_tx;
    r2["cross"] = v.r2_cross;
    r2["dir"] = v.r2_dir;

    root["fleet"]["enabled"] = v.fleet_enabled;

    JsonObject region = root["region"].to<JsonObject>();
    setIfText(region, "home", v.region_home);
    setIfText(region, "default", v.region_default);
    region["wildcard_flood"] = v.region_wildcard_flood;
    JsonArray scopes = region["scopes"].to<JsonArray>();
    for (int i = 0; i < v.scope_count && i < MQTTNodeConfigView::MAX_SCOPES; i++) {
      JsonObject s = scopes.add<JsonObject>();
      s["name"] = v.scopes[i].name;
      s["flood"] = v.scopes[i].flood;
      if (v.scopes[i].parent) s["parent"] = v.scopes[i].parent;
    }

    JsonObject gps = root["gps"].to<JsonObject>();
    gps["enabled"] = v.gps_enabled;
    gps["interval"] = v.gps_interval;
    gps["advert_loc_policy"] = v.advert_loc_policy;
    if (v.has_location) {
      gps["lat"] = v.lat;
      gps["lon"] = v.lon;
    }

    JsonObject power = root["power"].to<JsonObject>();
    power["powersaving"] = v.powersaving;
    power["adc_multiplier"] = v.adc_multiplier;
    power["cpu_freq"] = v.cpu_freq;
    power["cpu_mhz"] = v.cpu_mhz;

    root["room"]["allow_read_only"] = v.allow_read_only;
  }
};
