#include "MyMesh.h"

#if defined(OBSERVER_NEIGHBOR_SCAN)

#if !defined(OBSERVER_FILTER_STATS) || !MAX_NEIGHBOURS
  #error "OBSERVER_NEIGHBOR_SCAN needs OBSERVER_FILTER_STATS and MAX_NEIGHBOURS"
#endif

#include <helpers/MQTTNeighborsJson.h>

#define ANON_REQ_TYPE_REGIONS 0x01

// A clock before this was never set (an unset clock starts in 2024).
static const uint32_t kSyncedClockEpoch = 1735689600UL;   // 2025-01-01

// A stamp from before the clock was set would turn into an age of years.
static bool heardAgeUsable(uint32_t heard, uint32_t now) {
  if (heard == 0 || now < heard) return false;
  return now < kSyncedClockEpoch || heard >= kSyncedClockEpoch;
}

void MyMesh::scanDiscover() {
  sendNodeDiscoverReq();
}

const uint8_t* MyMesh::scanNeighbor(int slot) {
  return neighbours[slot].heard_timestamp > 0 ? neighbours[slot].id.pub_key : nullptr;
}

// As MyMesh::sendAnonRegionsReq on dmc-observer-dev: {tag}{type}{zero-hop reply path}.
bool MyMesh::scanQuery(const uint8_t* id, uint32_t& tag) {
  if (_mgr->getFreeCount() < 5) return false;   // keep the pool's emergency floor free

  const mesh::Identity target(id);
  uint8_t secret[PUB_KEY_SIZE];
  self_id.calcSharedSecret(secret, target);

  tag = getRTCClock()->getCurrentTimeUnique();
  uint8_t inner[6];
  memcpy(inner, &tag, 4);
  inner[4] = ANON_REQ_TYPE_REGIONS;
  inner[5] = 0x00;

  mesh::Packet* pkt = createAnonDatagram(PAYLOAD_TYPE_ANON_REQ, self_id, target, secret, inner, sizeof(inner));
  if (!pkt) return false;
  sendDirect(pkt, NULL, 0, 0);
  return true;
}

bool MyMesh::onNeighborScanResponse(const uint8_t* data, size_t len) {
  const uint8_t* pending = _neighbor_scan.pendingId();
  if (!pending) return false;
  const mesh::Identity id(pending);
  if (!_neighbor_scan.onResponse(data, len)) return false;
  // a zero-hop answer is proof that we hear this neighbour now
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp > 0 && neighbours[i].id.matches(id)) {
      neighbours[i].heard_timestamp = getRTCClock()->getCurrentTime();
      break;
    }
  }
  return true;
}

size_t MyMesh::buildNeighborReportJson(char* out, size_t capacity) {
  uint8_t order[MAX_NEIGHBOURS];
  int total = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp == 0) continue;
    int j = total++;   // newest first, so a full buffer drops the oldest
    for (; j > 0 && neighbours[order[j - 1]].heard_timestamp < neighbours[i].heard_timestamp; j--) {
      order[j] = order[j - 1];
    }
    order[j] = (uint8_t)i;
  }

  char self_scopes[96] = {};
  region_map.exportNamesTo(self_scopes, sizeof(self_scopes), REGION_DENY_FLOOD);
  const RegionEntry* def = region_map.getDefaultRegion();
  const char* def_name = (def && def->name[0]) ? def->name : "*";
  if (*def_name == '#') def_name++;

  MQTTNeighborsJson json(out, capacity);
  if (!json.begin(self_scopes, def_name)) return 0;

  const uint32_t now = getRTCClock()->getCurrentTime();
  int queried = 0;
  bool truncated = false;
  for (int i = 0; i < total; i++) {
    const NeighbourInfo& n = neighbours[order[i]];
    const char* scopes;
    const observer::NeighborStatus status = _neighbor_scan.result(order[i], n.id.pub_key, scopes);
    if (status != observer::NeighborStatus::NotQueried) queried++;
    if (truncated) continue;
    char hex[PUB_KEY_SIZE * 2 + 1];
    mesh::Utils::toHex(hex, n.id.pub_key, PUB_KEY_SIZE);
    const bool known = heardAgeUsable(n.heard_timestamp, now);
    truncated = !json.add(hex, n.snr / 4.0f, known, known ? now - n.heard_timestamp : 0,
                          scopes, observer::neighborStatusName(status));
  }
  return json.finish(total, queried, truncated);
}

void MyMesh::handleNeighborReportRequest(uint32_t offset, char* reply) {
  static char snapshot[observer::kNeighborReportBytes];
  static size_t length = 0;
  static uint16_t id = 0;
  if (offset == 0) {
    _neighbor_scan.hostAsked(millis());
    length = _neighbor_scan.ready() ? buildNeighborReportJson(snapshot, sizeof(snapshot)) : 0;
    ++id;
  }
  if (!observer::formatFilterStatsReply(reply, observer::kFilterStatsReplyBytes + 1, id,
                                        snapshot, length, offset)) {
    strcpy(reply, "ERR: no neighbor report yet");
  }
}

#endif
