#include "MyMesh.h"

#if defined(OBSERVER_FILTER_STATS)

#include <new>
#include <helpers/MQTTFilterStatsJson.h>
#include <observer/ObserverFilterStats.h>

// The message DMC's ESP32 MQTT observer publishes on the `filter` topic, without
// timestamp/origin/origin_id: the Bluetooth host adds those. The field mapping
// below is copied from MyMesh::publishFilterStatsIfDue on dmc-observer-dev.
size_t MyMesh::buildFilterStatsJson(char* out, size_t capacity) {
  static MQTTFilterStatsView v;     // too large for the loop task's stack
  new (&v) MQTTFilterStatsView();

  const Counters& c = _filter.getCounters();
  const FilterPrefs& p = _filter.getPrefs();

  v.enabled = _filter.isEnabled();
  v.channel_total = c.channel;
  v.hash_total = c.hash;
  v.malformed_total = c.malformed;
  for (int i = 0; i < MQTTFilterStatsView::TYPE_COUNT; i++) {
    v.hops[i] = c.hops[i];
    v.rate[i] = c.rate[i];
    v.cfg_limit[i] = p.payload_prefs[i].rate_limit;
    v.cfg_secs[i] = p.payload_prefs[i].rate_secs;
    v.cfg_soft[i] = p.soft_limit[i];
    v.cfg_hops_max[i] = p.payload_prefs[i].hops_max;
  }
  for (int j = 0; j < 4; j++) {
    v.hash_size[j] = c.hash_size[j];
    v.malformed_reason[j] = c.malformed_reason[j];
  }

  int nch = 0;
  for (int i = 0; i < FILTER_CHANNEL_COUNT && nch < 16; i++) {
    if (p.filter_channels[i].name[0] == '\0') continue;
    v.channels[nch].hash = p.filter_channels[i].channel.hash[0];
    v.channels[nch].name = p.filter_channels[i].name;
    v.channels[nch].drops = c.channel_slot[i];
    nch++;
  }
  v.channel_count = nch;

  FilterStat::TopEntry top[8];
  int nt = FilterStat::topSrc(c, top, 8);
  for (int i = 0; i < nt; i++) {
    v.top_sources[i].hash = top[i].hash;
    v.top_sources[i].drops = top[i].count;
  }
  v.top_count = nt;

  uint8_t hidx[3];
  uint32_t hval[3];
  int nh = FilterStat::topIndices(c.hash_type, PAYLOAD_TYPE_COUNT, 3, hidx, hval);
  for (int i = 0; i < nh; i++) {
    v.hash_top_types[i].type = hidx[i];
    v.hash_top_types[i].drops = hval[i];
  }
  v.hash_top_count = nh;

  // dry-run, per-origin advert window, path-prefix block list, saved airtime
  v.dryrun = p.dryrun != 0;
  v.advert_total = c.advert;
  v.path_total = c.path;
  v.air_ms = c.air_ms;
  v.advert_window_h = p.advert_hours;
  v.advert_cache = _filter.getAdvertCacheCount();
  v.advert_cache_size = _filter.getAdvertCacheCapacity();
  v.age_total = c.age;
  v.age_max_mins = p.age_mins;
  v.age_clock_set = MessageAge::clockSet(getRTCClock()->getCurrentTime());
  static char path_hex[FILTER_PATH_COUNT][2 * FILTER_PATH_MAX_LEN + 1];  // mesh task only
  int np = 0;
  for (int i = 0; i < FILTER_PATH_COUNT && np < FILTER_PATH_COUNT; i++) {
    if (p.path_block[i].len == 0) continue;
    FilterPath::format(path_hex[np], sizeof(path_hex[np]), p.path_block[i]);
    v.paths[np].prefix = path_hex[np];
    v.paths[np].drops = c.path_slot[i];
    np++;
  }
  v.path_count = np;

  // sender / text rules and the watch list (strings persist in prefs)
  v.sender_total = c.sender;
  v.text_total = c.text;
  int ns = 0, ntx = 0, nw = 0;
  for (int i = 0; i < FILTER_RULE_COUNT; i++) {
    if (p.sender_rules[i].name[0] != '\0') {
      v.senders[ns].pattern = p.sender_rules[i].name;
      v.senders[ns].secs = p.sender_rules[i].secs;
      v.senders[ns].prob = p.sender_rules[i].prob;
      v.senders[ns].drops = c.sender_slot[i];
      v.senders[ns].pass = c.sender_pass[i];
      ns++;
    }
    if (p.text_rules[i].text[0] != '\0') {
      v.texts[ntx].pattern = p.text_rules[i].text;
      v.texts[ntx].secs = p.text_rules[i].secs;
      v.texts[ntx].prob = p.text_rules[i].prob;
      v.texts[ntx].drops = c.text_slot[i];
      v.texts[ntx].pass = c.text_pass[i];
      ntx++;
    }
  }
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    if (p.watch_channels[i].name[0] == '\0') continue;
    v.watch_private[nw] = p.watch_keylen[i] != 0;   // the key itself is never published
    v.watch[nw++] = p.watch_channels[i].name;
  }
  v.sender_count = ns;
  v.text_count = ntx;
  v.watch_count = nw;

  // allow exceptions, minimum SNR
  v.snr_total = c.snr;
  v.allow_total = c.allow;
  v.snr_min_q = p.snr_min;
  int na = 0;
  for (int i = 0; i < FILTER_ALLOW_COUNT && na < 8; i++) {
    const AllowRule& r = p.allow_rules[i];
    if (r.name[0] == '\0') continue;
    MQTTFilterStatsView::Allow& a = v.allow[na++];
    a.pattern = r.name;
    a.hits = c.allow_slot[i];
    if (r.any) {
      a.channel = "any";
      a.hash = -1;
    } else {
      a.hash = r.channel;
      a.channel = nullptr;   // a channel no longer on the watch list
      if (r.channel == PUBLIC_CHANNEL_HASH) a.channel = "Public";
      for (int w = 0; w < FILTER_WATCH_COUNT && a.channel == nullptr; w++) {
        const FilterChannel& ch = p.watch_channels[w];
        if (ch.name[0] != '\0' && ch.channel.hash[0] == r.channel) a.channel = ch.name;
      }
    }
  }
  v.allow_count = na;

  // duty-cycle region gating state (lets the observer see which repeaters are
  // shedding inter-region traffic, and how hard, across the mesh)
  v.dc_gate_enabled = _prefs.dc_gate_enabled != 0;
  v.dc_gate_duty = getTxDutyCyclePercent();
  v.dc_gate_level = dc_gate_level;
  v.dc_gate_max_level = region_map.getMaxGateLevel();
  v.dc_gate_threshold = _prefs.dc_gate_threshold;
  v.dc_gate_hysteresis = _prefs.dc_gate_hysteresis;

  v.bat_gate_enabled = _prefs.bat_gate_enabled != 0;
  v.bat_gate_suspended = bat_gate.isSuspended();
  v.bat_gate_has_reading = bat_gate.hasReading();
  v.bat_gate_mv = bat_gate.lastMilliVolts();
  v.bat_gate_cut_mv = _prefs.bat_gate_cut_mv;
  v.bat_gate_resume_mv = _prefs.bat_gate_resume_mv;
  v.bat_gate_secs = bat_gate.secondsInState(getUptimeSecs());
  v.bat_gate_suspends = bat_gate.suspendCount();
  v.bat_gate_held = bat_gate.blockedCount();

  // mesh clock sync
  v.clock_mesh_enabled = _mesh_clock.isEnabled();
  v.clock_mesh_state = MeshClock::stateName(_mesh_clock.getState());
  v.clock_mesh_source = _mesh_clock.getState() == MeshClock::STANDBY
                          ? MeshClock::sourceName(_mesh_clock.getSource()) : nullptr;
  v.clock_mesh_sources = (uint8_t)_mesh_clock.getSourceCount();
  v.clock_mesh_quorum = _mesh_clock.getQuorum();
  v.clock_mesh_syncs = _mesh_clock.getSyncCount();
  v.clock_mesh_last_sync = _mesh_clock.getLastSyncTime();
  int64_t step = _mesh_clock.getLastStep();
  v.clock_mesh_last_step = step > INT32_MAX ? INT32_MAX : (step < INT32_MIN ? INT32_MIN : (int32_t)step);
  v.clock_mesh_refused = _mesh_clock.getRefusedCount();
  v.clock_mesh_rejected = _mesh_clock.getRejectedCount();

  // radio2
  v.radio2_enabled = _prefs.radio2.enabled != 0;
  switch (_r2_sched.state()) {
    case Radio2Scheduler::R2_IDLE: v.radio2_state = "off"; break;
    case Radio2Scheduler::R2_HOME: v.radio2_state = "home"; break;
    case Radio2Scheduler::R2_WAIT_SAFE: v.radio2_state = "waiting"; break;
    default: v.radio2_state = "alt"; break;
  }
  v.radio2_queue = (uint8_t)_r2_queue.count();
  v.radio2_queue_size = (uint8_t)_r2_queue.capacity();
  for (int i = 0; i < 2; i++) {
    v.radio2_rx[i] = _r2_stats.rx[i];
    v.radio2_tx[i] = _r2_stats.tx[i];
    v.radio2_air_s[i] = (uint32_t)(getPresetAirTime(i) / 1000);
  }
  v.radio2_cross_in = _r2_stats.cross_in;
  v.radio2_cross_out = _r2_stats.cross_out;
  v.radio2_windows_run = _r2_sched.windows_run;
  v.radio2_windows_skipped = _r2_sched.windows_skipped;
  v.radio2_windows_cut = _r2_sched.windows_cut;
  v.radio2_drop_full = _r2_stats.drop_full;
  v.radio2_drop_expired = _r2_stats.drop_expired;
  v.radio2_drop_listen = _r2_stats.drop_listen;
  v.radio2_drop_pool = _r2_stats.drop_pool;

#ifdef WITH_FLEET
  // fleet jobs
  const FleetStats& fs = _fleet.stats();
  v.fleet_enabled = _fleet.isEnabled();
  v.fleet_busy = _fleet.isBusy();
  v.fleet_rx = fs.rx; v.fleet_run = fs.run; v.fleet_failed = fs.failed;
  v.fleet_bad = fs.bad; v.fleet_untargeted = fs.untargeted; v.fleet_dup = fs.dup; v.fleet_stale = fs.stale;
  v.fleet_bad_sig = fs.bad_sig; v.fleet_denied = fs.denied; v.fleet_expired = fs.expired;
  v.fleet_rate_limited = fs.rl_verify + fs.rl_exec; v.fleet_busy_refused = fs.busy;
  v.fleet_acks = fs.acks; v.fleet_ack_suppressed = fs.ack_suppressed;
#endif

  v.uptime_secs = (uint32_t)(uptime_millis / 1000);

  v.boot_id = observerBootId();

  JsonDocument doc;
  JsonObject root = doc.to<JsonObject>();
  MQTTFilterStatsJson::fill(root, v);
  root.remove("timestamp");
  root.remove("origin");
  root.remove("origin_id");
  if (doc.overflowed()) return 0;             // out of memory: send nothing rather than half
  if (measureJson(doc) >= capacity) return 0;
  return serializeJson(doc, out, capacity);
}

// Per-boot id so an analyzer can tell a counter reset (reboot / clear stats) from a
// genuine drop in the rate. Seeded once from the boot-time wall clock.
uint16_t MyMesh::observerBootId() {
  static uint16_t s_boot_id = 0;
  if (s_boot_id == 0) s_boot_id = (uint16_t)((getRTCClock()->getCurrentTime() & 0xFFFF) | 1);
  return s_boot_id;
}

void MyMesh::handleFilterStatsRequest(uint32_t offset, char* reply) {
  static char snapshot[observer::kFilterStatsBytes];
  static size_t length = 0;
  static uint16_t id = 0;
  if (offset == 0) {
    length = buildFilterStatsJson(snapshot, sizeof(snapshot));
    ++id;
  }
  if (!observer::formatFilterStatsReply(reply, observer::kFilterStatsReplyBytes + 1, id,
                                        snapshot, length, offset)) {
    strcpy(reply, "ERR: no filter statistics");
  }
}

#endif
