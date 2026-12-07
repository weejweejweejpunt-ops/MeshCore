#include <gtest/gtest.h>
#include <string>

#define OBSERVER_FILTER_STATS 1
#include "observer/ObserverCommand.h"

using observer::formatFilterStatsReply;
using observer::parseFilterStatsRequest;

TEST(FilterStatsRequest, AcceptsACanonicalOffsetOnly) {
  uint32_t offset = 99;
  EXPECT_TRUE(parseFilterStatsRequest("get filter.stats 0", offset));
  EXPECT_EQ(0u, offset);
  EXPECT_TRUE(parseFilterStatsRequest("get filter.stats 8191", offset));
  EXPECT_EQ(8191u, offset);
  for (const char* bad : {"get filter.stats", "get filter.stats ", "get filter.stats 00",
                          "get filter.stats 8192", "get filter.stats 1 ", "get filter.stats -1",
                          "get filter.stats 99999999999", "filter reset", "get filter.stats 1;reboot"}) {
    EXPECT_FALSE(parseFilterStatsRequest(bad, offset)) << bad;
  }
}

TEST(FilterStatsRequest, IsPartOfTheReadAllowlistAndNothingElseIsAdded) {
  EXPECT_TRUE(observer::isAllowedReadCommand("get filter.stats 512"));
  EXPECT_TRUE(observer::isAllowedReadCommand("ver"));
  for (const char* bad : {"filter", "filter off", "filter reset", "set dc.gate on", "reboot"}) {
    EXPECT_FALSE(observer::isAllowedReadCommand(bad)) << bad;
  }
}

static std::string collect(const std::string& text, int* pieces) {
  std::string joined;
  char reply[observer::kFilterStatsReplyBytes + 1];
  *pieces = 0;
  while (joined.size() < text.size()) {
    EXPECT_TRUE(formatFilterStatsReply(reply, sizeof(reply), 65535, text.data(), text.size(), joined.size()));
    const std::string out(reply);
    EXPECT_LE(out.size(), observer::kFilterStatsReplyBytes);
    const std::string header = "FS1 65535 " + std::to_string(joined.size()) + " " + std::to_string(text.size()) + " ";
    EXPECT_EQ(header, out.substr(0, header.size()));
    const std::string piece = out.substr(header.size());
    EXPECT_FALSE(piece.empty());
    // never starts or ends inside a UTF-8 character
    EXPECT_NE(0x80, static_cast<unsigned char>(piece[0]) & 0xC0);
    joined += piece;
    if (++*pieces > 64) break;
  }
  return joined;
}

TEST(FilterStatsReply, PiecesJoinToTheOriginalText) {
  std::string text(observer::kFilterStatsBytes - 1, 'x');
  int pieces = 0;
  EXPECT_EQ(text, collect(text, &pieces));
  EXPECT_EQ(16, pieces);
}

TEST(FilterStatsReply, NeverSplitsAMultiByteCharacter) {
  for (int shift = 0; shift < 5; ++shift) {
    std::string text(shift, 'a');
    while (text.size() < 3000) text += "\xF0\x9F\x8E\xB8";   // a guitar emoji
    int pieces = 0;
    EXPECT_EQ(text, collect(text, &pieces)) << shift;
  }
}

TEST(FilterStatsReply, RefusesOffsetsOutsideTheSnapshot) {
  char reply[observer::kFilterStatsReplyBytes + 1];
  EXPECT_FALSE(formatFilterStatsReply(reply, sizeof(reply), 1, "abc", 3, 3));
  EXPECT_FALSE(formatFilterStatsReply(reply, sizeof(reply), 1, "abc", 0, 0));
  EXPECT_FALSE(formatFilterStatsReply(reply, 160, 1, "abc", 3, 0));   // buffer too small
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
