#pragma once

#include <stdio.h>
#include <string.h>

#include "ObserverFilterStats.h"

// `get neighbors.stats <offset>`: the host reads the neighbour list (the body of
// DMC's `neighbors` topic message) in pieces, the same way as `get filter.stats`.
//
// NeighborScan collects what that list needs the way dmc-observer-dev does: once a
// day a zero-hop discover, then each neighbour is asked for its region names, one
// at a time. It only transmits while a host keeps asking for the list.
namespace observer {

constexpr size_t kNeighborReportBytes = 8192;
constexpr size_t kNeighborIdBytes = 32;
constexpr size_t kNeighborScopeBytes = 96;                 // as on dmc-observer-dev
constexpr uint32_t kNeighborScanIntervalMs = 24UL * 60 * 60 * 1000;
constexpr uint32_t kNeighborHostIdleMs = 2UL * 60 * 60 * 1000;
constexpr uint32_t kNeighborDiscoverMs = 60000;            // how long discover answers count
constexpr uint32_t kNeighborAnswerMs = 20000;              // per neighbour, queueing included

inline bool parseNeighborReportRequest(const char* command, uint32_t& offset) {
  return parsePieceRequest(command, "get neighbors.stats ", kNeighborReportBytes, offset);
}

enum class NeighborStatus : uint8_t { NotQueried, Responded, Timeout, SendFailed };

inline const char* neighborStatusName(NeighborStatus status) {
  switch (status) {
    case NeighborStatus::Responded: return "responded";
    case NeighborStatus::Timeout: return "timeout";
    case NeighborStatus::SendFailed: return "send_failed";
    default: return "not_queried";
  }
}

// The reply to `scan.neighbors`; `asked` is what NeighborScan::startNow returned.
inline void formatNeighborScanReply(char* reply, int asked) {
  if (asked < 0) {
    strcpy(reply, "Err - a round is already running");
  } else if (asked == 0) {
    strcpy(reply, "Err - no neighbours known yet");
  } else {
    sprintf(reply, "OK - asking %d neighbours, up to %lu s", asked,
            static_cast<unsigned long>(asked) * (kNeighborAnswerMs / 1000));
  }
}

// Bytes of the UTF-8 character at `text`, or 0 if it is not a valid one.
inline size_t utf8CharBytes(const uint8_t* text, size_t length) {
  const uint8_t lead = text[0];
  const size_t bytes = lead < 0x80 ? 1 : (lead >= 0xC2 && lead <= 0xDF) ? 2
                       : (lead >= 0xE0 && lead <= 0xEF) ? 3 : (lead >= 0xF0 && lead <= 0xF4) ? 4 : 0;
  if (bytes == 0 || bytes > length) return 0;
  for (size_t i = 1; i < bytes; ++i) {
    if ((text[i] & 0xC0) != 0x80) return 0;
  }
  return bytes;
}

// Another node's answer is untrusted: stop at NUL, keep whole UTF-8 characters,
// replace control and invalid bytes with '?'.
inline void copyNeighborScopes(char (&out)[kNeighborScopeBytes], const uint8_t* text, size_t length) {
  size_t used = 0;
  for (size_t i = 0; i < length && text[i] != 0;) {
    size_t bytes = utf8CharBytes(text + i, length - i);
    const bool bad = bytes == 0 || text[i] < 0x20 || text[i] == 0x7F;
    if (bad) bytes = 1;
    if (used + bytes >= kNeighborScopeBytes) break;
    if (bad) out[used++] = '?';
    else {
      memcpy(out + used, text + i, bytes);
      used += bytes;
    }
    i += bytes;
  }
  out[used] = 0;
}

// `Host` has:
//   void scanDiscover();                             send the zero-hop discover
//   const uint8_t* scanNeighbor(int slot);           public key, or nullptr if empty
//   bool scanQuery(const uint8_t* id, uint32_t& tag); send the regions request
// Times are millis(); all comparisons survive its wrap-around.
template <int N>
class NeighborScan {
 public:
  void hostAsked(uint32_t now) {
    _host_seen = true;
    _host_at = now;
  }

  // false until the first scan has finished: there is no complete list yet
  bool ready() const { return _completed; }
  bool busy() const { return _phase != Phase::Idle; }

  // A person asks for a round now (`scan.neighbors`): ask every neighbour in the table
  // for its regions, without a discover first. Returns how many will be asked, 0 if
  // the table is empty, or -1 while a round is already running. The next daily round
  // is then a day after this one.
  template <typename Host>
  int startNow(uint32_t now, Host& host) {
    if (busy()) return -1;
    int known = 0;
    for (int i = 0; i < N; ++i) {
      if (host.scanNeighbor(i) != nullptr) ++known;
    }
    if (known == 0) return 0;
    _started = true;
    _started_at = now;
    _phase = Phase::Querying;
    _next = 0;
    _waiting = false;
    return known;
  }

  // The neighbour whose answer is awaited, so the mesh can decrypt it.
  const uint8_t* pendingId() const { return _waiting ? _target : nullptr; }

  template <typename Host>
  void loop(uint32_t now, Host& host) {
    if (_phase == Phase::Idle) {
      if (!due(now)) return;
      _started = true;
      _started_at = now;
      host.scanDiscover();
      _phase = Phase::Discovering;
      _since = now;
    } else if (_phase == Phase::Discovering) {
      if (now - _since < kNeighborDiscoverMs) return;
      _phase = Phase::Querying;
      _next = 0;
      _waiting = false;
    } else if (_waiting) {
      if (now - _since >= kNeighborAnswerMs) store(NeighborStatus::Timeout, _target);
    } else {
      const uint8_t* id = nullptr;
      while (_next < N && (id = host.scanNeighbor(_next)) == nullptr) ++_next;
      if (_next >= N) {
        _phase = Phase::Idle;
        _completed = true;
        return;
      }
      memcpy(_target, id, kNeighborIdBytes);
      if (host.scanQuery(_target, _tag)) {
        _waiting = true;
        _since = now;
      } else {
        store(NeighborStatus::SendFailed, _target);
      }
    }
  }

  // Decrypted RESPONSE payload: {tag(4)}{responder clock(4)}{region names}.
  bool onResponse(const uint8_t* data, size_t length) {
    if (!_waiting || length < 8) return false;
    uint32_t tag;
    memcpy(&tag, data, 4);
    if (tag != _tag) return false;
    copyNeighborScopes(_results[_next].scopes, data + 8, length - 8);
    store(NeighborStatus::Responded, _target);
    return true;
  }

  // What to report about the neighbour now in `slot`. A neighbour that has answered
  // once stays `Responded` with its last regions when a later round gets no answer:
  // Cornmeister shows no regions for a neighbour that is not `responded`, and regions
  // change rarely. Only a neighbour that has not answered since the node started is
  // reported as `Timeout` or `SendFailed`, with no regions.
  NeighborStatus result(int slot, const uint8_t* id, const char*& scopes) const {
    scopes = "";
    if (slot < 0 || slot >= N) return NeighborStatus::NotQueried;
    const Result& r = _results[slot];
    if (r.status == NeighborStatus::NotQueried || memcmp(r.id, id, kNeighborIdBytes) != 0) {
      return NeighborStatus::NotQueried;
    }
    scopes = r.scopes;
    return r.answered ? NeighborStatus::Responded : r.status;
  }

 private:
  enum class Phase : uint8_t { Idle, Discovering, Querying };
  struct Result {
    uint8_t id[kNeighborIdBytes];
    NeighborStatus status;
    bool answered;                       // it has answered at some round since the start
    char scopes[kNeighborScopeBytes];    // from that answer
  };

  bool due(uint32_t now) const {
    if (!_host_seen || now - _host_at >= kNeighborHostIdleMs) return false;
    return !_started || now - _started_at >= kNeighborScanIntervalMs;
  }

  void store(NeighborStatus status, const uint8_t* id) {
    Result& r = _results[_next];
    // Another neighbour took this slot: what the old one answered is not his.
    if (status != NeighborStatus::Responded && memcmp(r.id, id, kNeighborIdBytes) != 0) {
      r.scopes[0] = 0;
      r.answered = false;
    }
    if (status == NeighborStatus::Responded) r.answered = true;
    memcpy(r.id, id, kNeighborIdBytes);
    r.status = status;
    _waiting = false;
    ++_next;
  }

  Result _results[N] = {};
  uint8_t _target[kNeighborIdBytes] = {};
  uint32_t _tag = 0, _since = 0, _started_at = 0, _host_at = 0;
  int _next = 0;
  Phase _phase = Phase::Idle;
  bool _waiting = false, _started = false, _completed = false, _host_seen = false;
};

}  // namespace observer
