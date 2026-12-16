#include "harness.hpp"

std::vector<TestCase>& all_tests() { static std::vector<TestCase> t; return t; }
int g_failures = 0;

int main() {
  for (auto& t : all_tests()) {
    std::printf("[ RUN ] %s\n", t.name);
    t.fn();
  }
  std::printf(g_failures ? "[FAILED] %d\n" : "[ ALL PASSED ]\n", g_failures);
  return g_failures ? 1 : 0;
}
