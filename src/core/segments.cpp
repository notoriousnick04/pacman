#include "core/segments.hpp"

std::vector<Segment> split_segments(unsigned long total, int max_count,
                                    unsigned long min_size) {
  int count = max_count < 1 ? 1 : max_count;
  while (count > 1 && total / static_cast<unsigned long>(count) < min_size) --count;

  std::vector<Segment> out;
  out.reserve(static_cast<size_t>(count));
  unsigned long start = 0;
  for (int i = 0; i < count; ++i) {
    const unsigned long remaining = total - start;
    const unsigned long size = remaining / static_cast<unsigned long>(count - i);
    out.push_back({start, start + size});
    start += size;
  }
  return out;
}
