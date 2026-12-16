#pragma once
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct TestCase { const char* name; std::function<void()> fn; };
std::vector<TestCase>& all_tests();
extern int g_failures;

struct TestRegistrar {
  TestRegistrar(const char* name, std::function<void()> fn) { all_tests().push_back({name, fn}); }
};

#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)
#define CHECK_EQ(a, b) do { auto va = (a); auto vb = (b); if (!(va == vb)) { std::printf("FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); ++g_failures; } } while (0)
#define TEST(name) \
  static void name(); \
  static TestRegistrar reg_##name(#name, name); \
  static void name()
