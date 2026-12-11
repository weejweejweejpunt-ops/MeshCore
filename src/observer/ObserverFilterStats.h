#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// `get filter.stats <offset>`: the host reads one snapshot of the packet-filter
// statistics (DMC's `filter` topic JSON) in pieces, because a CoC reply holds at
// most 544 bytes. Offset 0 takes a new snapshot. A reply is
//   FS1 <snapshot> <offset> <total> <piece>
namespace observer {

constexpr size_t kFilterStatsBytes = 8192;       // DMC's FILTER_JSON_BUFFER_SIZE
constexpr size_t kFilterStatsPieceBytes = 512;
constexpr size_t kFilterStatsReplyBytes = 544;   // coc::kRecordBytes

// `<prefix><offset>` with a canonical decimal offset below `limit`.
inline bool parsePieceRequest(const char* command, const char* prefix, size_t limit, uint32_t& offset) {
  const size_t prefix_length = strlen(prefix);
  if (strncmp(command, prefix, prefix_length) != 0) return false;
  const char* digits = command + prefix_length;
  if (digits[0] == 0 || (digits[0] == '0' && digits[1] != 0)) return false;
  uint32_t value = 0;
  for (; *digits; ++digits) {
    if (*digits < '0' || *digits > '9') return false;
    value = value * 10 + static_cast<uint32_t>(*digits - '0');
    if (value >= limit) return false;
  }
  offset = value;
  return true;
}

inline bool parseFilterStatsRequest(const char* command, uint32_t& offset) {
  return parsePieceRequest(command, "get filter.stats ", kFilterStatsBytes, offset);
}

// Writes the reply for `offset` (NUL-terminated). A piece never ends inside a
// UTF-8 character, because the host may decode every reply on its own.
inline bool formatFilterStatsReply(char* reply, size_t capacity, uint16_t snapshot,
                                   const char* text, size_t length, size_t offset) {
  if (!reply || !text || offset >= length || length > kFilterStatsBytes) return false;
  const int header = snprintf(reply, capacity, "FS1 %u %u %u ", static_cast<unsigned>(snapshot),
                              static_cast<unsigned>(offset), static_cast<unsigned>(length));
  if (header <= 0 || static_cast<size_t>(header) + kFilterStatsPieceBytes >= capacity) return false;
  size_t piece = length - offset;
  if (piece > kFilterStatsPieceBytes) {
    piece = kFilterStatsPieceBytes;
    while (piece > 0 && (static_cast<uint8_t>(text[offset + piece]) & 0xC0) == 0x80) --piece;
    if (piece == 0) piece = kFilterStatsPieceBytes;  // not UTF-8: cut anywhere
  }
  memcpy(reply + header, text + offset, piece);
  reply[header + piece] = 0;
  return true;
}

}  // namespace observer
