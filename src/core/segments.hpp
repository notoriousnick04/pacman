#pragma once
#include <vector>

// Half-open byte range [start, end) of a file.
struct Segment {
  unsigned long start = 0;
  unsigned long end = 0;
};

// Splits total bytes into at most max_count contiguous segments, dropping
// segments until each holds at least min_size bytes. Always covers
// [0, total) exactly with at least one segment.
std::vector<Segment> split_segments(unsigned long total, int max_count,
                                    unsigned long min_size);
