#include "MyMesh.h"

#if defined(OBSERVER_NODE_CONFIG)

#if !defined(OBSERVER_FILTER_STATS)
  #error "OBSERVER_NODE_CONFIG needs OBSERVER_FILTER_STATS"
#endif

#include <new>
#include <helpers/MQTTNodeConfigJson.h>
#include <observer/ObserverNodeConfig.h>

// The field mapping follows MyMesh::publishConfigIfDue on dmc-observer-dev.
size_t MyMesh::buildNodeConfigJson(char* out, size_t capacity) {
  static MQTTNodeConfigView v;     // too large for the loop task's stack
  new (&v) MQTTNodeConfigView();

  v.uptime_secs = (uint32_t)(uptime_millis / 1000);
  v.boot_id = observerBootId();
  v.node_name = _prefs.node_name;
  v.owner_info = _prefs.owner_info;
  v.advert_interval_min = (uint16_t)_prefs.advert_interval * 2;   // stored as min/2
  v.flood_advert_interval_hrs = _prefs.flood_advert_interval;

  v.freq = _prefs.freq; v.bw = _prefs.bw; v.sf = _prefs.sf; v.cr = _prefs.cr;
  v.tx_power = _prefs.tx_power_dbm; v.cad = _prefs.cad_enabled;
  v.interference_threshold = _prefs.interference_threshold;
  v.rxgain = _prefs.rx_boosted_gain; v.fem_rxgain = _prefs.radio_fem_rxgain; v.fem_txgain = _prefs.radio_fem_txgain;
  v.airtime_factor = _prefs.airtime_factor;
  v.rx_delay = _prefs.rx_delay_base; v.tx_delay_factor = _prefs.tx_delay_factor;
  v.direct_tx_delay_factor = _prefs.direct_tx_delay_factor;
  v.agc_reset_interval = (uint16_t)_prefs.agc_reset_interval * 4;  // stored as secs/4
  v.path_hash_mode = _prefs.path_hash_mode; v.multi_acks = _prefs.multi_acks;
  for (int i = 0; i < 4; i++) v.extra_sf[i] = _prefs.extra_sf[i];
  v.rxps = _prefs.rx_powersave;

  v.disable_fwd = _prefs.disable_fwd; v.flood_max = _prefs.flood_max;
  v.flood_max_unscoped = _prefs.flood_max_unscoped; v.flood_max_advert = _prefs.flood_max_advert;
  v.loop_detect = _prefs.loop_detect;

  v.rg_enabled = _prefs.dc_gate_enabled != 0;
  v.rg_threshold = _prefs.dc_gate_threshold; v.rg_hysteresis = _prefs.dc_gate_hysteresis;
  v.bg_enabled = _prefs.bat_gate_enabled != 0;
  v.bg_cut_mv = _prefs.bat_gate_cut_mv; v.bg_resume_mv = _prefs.bat_gate_resume_mv;
  v.clock_mesh = _prefs.clock_mesh != 0; v.clock_mesh_quorum = _prefs.clock_mesh_quorum;
  v.clock_mesh_window = _prefs.clock_mesh_window; v.clock_mesh_timeout = _prefs.clock_mesh_timeout;

  const Radio2Prefs& r2 = _prefs.radio2;
  v.r2_enabled = r2.enabled != 0; v.r2_freq = r2.freq; v.r2_bw = r2.bw; v.r2_sf = r2.sf; v.r2_cr = r2.cr;
  v.r2_period_s = r2.period_s; v.r2_window_ms = r2.window_ms; v.r2_wait_ms = r2.wait_ms; v.r2_ttl_s = r2.ttl_s;
  v.r2_tx = r2.tx; v.r2_cross = r2.cross; v.r2_dir = r2.dir;

#ifdef WITH_FLEET
  v.fleet_enabled = _fleet.isEnabled();
#endif

  const RegionEntry& wildcard = region_map.getWildcard();
  v.region_wildcard_flood = (wildcard.flags & REGION_DENY_FLOOD) == 0;
  const RegionEntry* home = region_map.getHomeRegion();
  const RegionEntry* def = region_map.getDefaultRegion();
  v.region_home = home ? home->name : nullptr;
  v.region_default = def ? def->name : nullptr;
  int count = 0;
  for (int i = 0; i < region_map.getCount() && count < MQTTNodeConfigView::MAX_SCOPES; i++) {
    const RegionEntry* r = region_map.getByIdx(i);
    if (!r || r->name[0] == '\0') continue;
    v.scopes[count].name = r->name;
    v.scopes[count].flood = (r->flags & REGION_DENY_FLOOD) == 0;
    const RegionEntry* parent = (r->parent == 0) ? nullptr : region_map.findById(r->parent);
    v.scopes[count].parent = parent ? parent->name : "*";
    count++;
  }
  v.scope_count = count;

  v.gps_enabled = _prefs.gps_enabled; v.gps_interval = _prefs.gps_interval;
  v.advert_loc_policy = _prefs.advert_loc_policy;
  if (_prefs.advert_loc_policy != ADVERT_LOC_NONE) {   // mirrors CommonCLI::buildAdvertData
    v.has_location = true;
    if (_prefs.advert_loc_policy == ADVERT_LOC_SHARE) {
      v.lat = sensors.node_lat; v.lon = sensors.node_lon;
    } else {
      v.lat = _prefs.node_lat; v.lon = _prefs.node_lon;
    }
  }

  v.powersaving = _prefs.powersaving_enabled; v.adc_multiplier = _prefs.adc_multiplier;
  v.cpu_freq = _prefs.cpu_freq_mhz; v.cpu_mhz = board.getCpuFreqMHz();
  v.allow_read_only = _prefs.allow_read_only;

  JsonDocument doc;
  MQTTNodeConfigJson::fill(doc.to<JsonObject>(), v);
  if (doc.overflowed()) return 0;             // out of memory: send nothing rather than half
  if (measureJson(doc) >= capacity) return 0;
  return serializeJson(doc, out, capacity);
}

void MyMesh::handleNodeConfigRequest(uint32_t offset, char* reply) {
  static char snapshot[observer::kNodeConfigBytes];
  static size_t length = 0;
  static uint16_t id = 0;
  if (offset == 0) {
    length = buildNodeConfigJson(snapshot, sizeof(snapshot));
    ++id;
  }
  if (!observer::formatFilterStatsReply(reply, observer::kFilterStatsReplyBytes + 1, id,
                                        snapshot, length, offset)) {
    strcpy(reply, "ERR: no node settings");
  }
}

#endif
