#pragma once

#include "ObserverFilterStats.h"

// `get config.stats <offset>`: the host reads the node settings (the body of DMC's
// `config` topic message) in pieces, the same way as `get filter.stats`.
namespace observer {

constexpr size_t kNodeConfigBytes = 4096;

inline bool parseNodeConfigRequest(const char* command, uint32_t& offset) {
  return parsePieceRequest(command, "get config.stats ", kNodeConfigBytes, offset);
}

}  // namespace observer
