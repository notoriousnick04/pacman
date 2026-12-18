#include "harness.hpp"
#include "core/segments.hpp"

TEST(splits_evenly_and_contiguously) {
  auto segs = split_segments(100, 4, 10);
  CHECK_EQ(segs.size(), size_t(4));
  unsigned long expected = 0;
  for (const auto& s : segs) {
    CHECK_EQ(s.start, expected);
    CHECK_EQ(s.end - s.start, 25ul);
    expected = s.end;
  }
  CHECK_EQ(expected, 100ul);
}

TEST(fewer_segments_when_min_size_does_not_fit) {
  auto segs = split_segments(100, 4, 30);
  CHECK_EQ(segs.size(), size_t(3));
  CHECK_EQ(segs.back().end, 100ul);
}

TEST(single_segment_for_small_files) {
  auto segs = split_segments(10, 4, 30);
  CHECK_EQ(segs.size(), size_t(1));
  CHECK_EQ(segs[0].start, 0ul);
  CHECK_EQ(segs[0].end, 10ul);
}

TEST(handles_empty_total) {
  auto segs = split_segments(0, 4, 30);
  CHECK_EQ(segs.size(), size_t(1));
  CHECK_EQ(segs[0].start, segs[0].end);
}
