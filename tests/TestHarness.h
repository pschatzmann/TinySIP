#pragma once
// Tiny test harness: TEST_CASE registers a function, CHECK records failures.

#include <stdio.h>

#include <functional>
#include <vector>

struct TestCase {
  const char* name;
  void (*fn)();
};

inline std::vector<TestCase>& testCases() {
  static std::vector<TestCase> tests;
  return tests;
}

inline int& testFailures() {
  static int failures = 0;
  return failures;
}

struct TestRegistrar {
  TestRegistrar(const char* name, void (*fn)()) { testCases().push_back({name, fn}); }
};

#define TEST_CASE(name)                                  \
  static void name();                                    \
  static TestRegistrar name##_registrar(#name, &name);   \
  static void name()

#define CHECK(cond)                                                         \
  do {                                                                      \
    if (!(cond)) {                                                          \
      testFailures()++;                                                     \
      printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
    }                                                                       \
  } while (0)

/// Compares two strings and prints both values on failure
#define CHECK_STR(actual, expected)                                                 \
  do {                                                                              \
    String _a = (actual);                                                           \
    String _e = (expected);                                                         \
    if (!(_a == _e)) {                                                              \
      testFailures()++;                                                             \
      printf("    FAIL %s:%d: expected \"%s\" got \"%s\"\n", __FILE__, __LINE__,      \
             _e.c_str(), _a.c_str());                                               \
    }                                                                               \
  } while (0)
