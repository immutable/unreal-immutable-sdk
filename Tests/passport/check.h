#pragma once

// Tiny test harness: no dependencies, so the core builds anywhere with a C++17 compiler.
#include <functional>
#include <iostream>
#include <string>
#include <vector>

struct TestCase {
  std::string name;
  std::function<void()> fn;
};
std::vector<TestCase>& Registry();
int& Failures();

struct Registrar {
  Registrar(const char* name, std::function<void()> fn) { Registry().push_back({name, std::move(fn)}); }
};

#define TEST(name)                                  \
  static void name();                               \
  static Registrar registrar_##name(#name, name);   \
  static void name()

#define CHECK_EQ(a, b)                                                                       \
  do {                                                                                       \
    const auto va = (a);                                                                     \
    const auto vb = (b);                                                                     \
    if (!(va == vb)) {                                                                       \
      ++Failures();                                                                          \
      std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK_EQ failed\n  actual:   " << va    \
                << "\n  expected: " << vb << "\n";                                           \
    }                                                                                        \
  } while (0)

#define CHECK_TRUE(cond)                                                              \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      ++Failures();                                                                   \
      std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK_TRUE failed: " #cond "\n"; \
    }                                                                                 \
  } while (0)
