#pragma once

#include <ArduinoJson.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// The neighbour-list message for the MQTT `neighbors` topic, with the keys of
// MQTTPayloadBuilder::buildNeighborsMessage on dmc-observer-dev. The host adds
// timestamp, origin and origin_id. Entries are serialized one at a time, so the
// list does not need a large JSON document on the heap.
class MQTTNeighborsJson {
 public:
  MQTTNeighborsJson(char* out, size_t capacity) : _out(out), _capacity(capacity) {}

  bool begin(const char* self_scopes, const char* default_scope) {
    JsonDocument doc;
    doc["scopes"] = self_scopes ? self_scopes : "";
    doc["default_scope"] = default_scope ? default_scope : "";
    _used = 0;
    _count = 0;
    return !doc.overflowed() && append("{\"self\":") && appendJson(doc) && append(",\"neighbors\":[");
  }

  // false when the entry does not fit any more; the list stays valid without it.
  bool add(const char* pubkey_hex, float snr, bool age_known, uint32_t age_secs,
           const char* scopes, const char* status) {
    JsonDocument doc;
    doc["pubkey"] = pubkey_hex;
    doc["snr"] = snr;
    if (age_known) doc["heard_secs_ago"] = age_secs;
    else doc["heard_secs_ago"] = nullptr;
    doc["scopes"] = scopes ? scopes : "";
    doc["status"] = status;
    if (doc.overflowed()) return false;
    const size_t comma = _count > 0 ? 1 : 0;
    if (_used + comma + measureJson(doc) + kTailBytes >= _capacity) return false;
    if (comma) append(",");
    appendJson(doc);
    ++_count;
    return true;
  }

  // Returns the length of the finished message, or 0 if it could not be written.
  size_t finish(int total, int queried, bool truncated) {
    char tail[kTailBytes];
    snprintf(tail, sizeof(tail), "],\"total_neighbors\":%d,\"queried_neighbors\":%d,\"truncated\":%s}",
             total, queried, truncated ? "true" : "false");
    return append(tail) ? _used : 0;
  }

 private:
  static const size_t kTailBytes = 96;

  bool append(const char* text) {
    const size_t length = strlen(text);
    if (_used + length >= _capacity) return false;
    memcpy(_out + _used, text, length + 1);
    _used += length;
    return true;
  }

  bool appendJson(const JsonDocument& doc) {
    const size_t length = measureJson(doc);
    if (_used + length >= _capacity) return false;
    serializeJson(doc, _out + _used, _capacity - _used);
    _used += length;
    return true;
  }

  char* _out;
  size_t _capacity;
  size_t _used = 0;
  int _count = 0;
};
