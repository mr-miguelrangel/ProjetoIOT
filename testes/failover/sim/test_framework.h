#pragma once
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace TestFramework {

struct TestContext {
  int total = 0;
  int passed = 0;
  int failed = 0;
  std::string currentSuite;
  std::string currentTest;
  bool currentTestFailed = false;
  std::vector<std::string> failureMessages;

  static TestContext& instance() {
    static TestContext ctx;
    return ctx;
  }
};

inline void describe(const std::string& name, const std::function<void()>& fn) {
  auto& ctx = TestContext::instance();
  std::string prev = ctx.currentSuite;
  ctx.currentSuite = prev.empty() ? name : (prev + " > " + name);
  std::cout << "\n[SUITE] " << ctx.currentSuite << "\n";
  fn();
  ctx.currentSuite = prev;
}

inline void it(const std::string& name, const std::function<void()>& fn) {
  auto& ctx = TestContext::instance();
  ctx.total++;
  ctx.currentTest = name;
  ctx.currentTestFailed = false;
  ctx.failureMessages.clear();

  try {
    fn();
  } catch (const std::exception& e) {
    ctx.currentTestFailed = true;
    ctx.failureMessages.push_back(std::string("Unhandled exception: ") + e.what());
  } catch (...) {
    ctx.currentTestFailed = true;
    ctx.failureMessages.push_back("Unhandled unknown exception");
  }

  if (ctx.currentTestFailed) {
    ctx.failed++;
    std::cout << "  [FAIL] " << name << "\n";
    for (const auto& msg : ctx.failureMessages) {
      std::cout << "         " << msg << "\n";
    }
  } else {
    ctx.passed++;
    std::cout << "  [PASS] " << name << "\n";
  }
}

inline void recordFailure(const char* file, int line, const std::string& msg) {
  auto& ctx = TestContext::instance();
  ctx.currentTestFailed = true;
  std::ostringstream oss;
  oss << file << ":" << line << ": " << msg;
  ctx.failureMessages.push_back(oss.str());
}

inline int summarizeAndExitCode() {
  const auto& ctx = TestContext::instance();
  std::cout << "\n========================================\n";
  std::cout << "Tests: " << ctx.total << " | Passed: " << ctx.passed
            << " | Failed: " << ctx.failed << "\n";
  std::cout << "========================================\n";
  return ctx.failed == 0 ? 0 : 1;
}

}  // namespace TestFramework

using TestFramework::describe;
using TestFramework::it;

#define EXPECT_TRUE(cond)                                                     \
  do {                                                                        \
    if (!(cond)) {                                                            \
      TestFramework::recordFailure(__FILE__, __LINE__,                        \
                                   "EXPECT_TRUE failed: " #cond);             \
    }                                                                         \
  } while (0)

#define EXPECT_FALSE(cond)                                                    \
  do {                                                                        \
    if ((cond)) {                                                             \
      TestFramework::recordFailure(__FILE__, __LINE__,                        \
                                   "EXPECT_FALSE failed: " #cond);            \
    }                                                                         \
  } while (0)

#define EXPECT_EQ(a, b)                                                       \
  do {                                                                        \
    const auto _va = (a);                                                     \
    const auto _vb = (b);                                                     \
    if (!(_va == _vb)) {                                                      \
      std::ostringstream _oss;                                                \
      _oss << "EXPECT_EQ failed: " #a " (" << _va << ") != " #b " (" << _vb   \
           << ")";                                                            \
      TestFramework::recordFailure(__FILE__, __LINE__, _oss.str());           \
    }                                                                         \
  } while (0)

#define EXPECT_NE(a, b)                                                       \
  do {                                                                        \
    const auto _va = (a);                                                     \
    const auto _vb = (b);                                                     \
    if (!(_va != _vb)) {                                                      \
      std::ostringstream _oss;                                                \
      _oss << "EXPECT_NE failed: " #a " (" << _va << ") == " #b " (" << _vb   \
           << ")";                                                            \
      TestFramework::recordFailure(__FILE__, __LINE__, _oss.str());           \
    }                                                                         \
  } while (0)

#define EXPECT_GE(a, b)                                                       \
  do {                                                                        \
    const auto _va = (a);                                                     \
    const auto _vb = (b);                                                     \
    if (!(_va >= _vb)) {                                                      \
      std::ostringstream _oss;                                                \
      _oss << "EXPECT_GE failed: " #a " (" << _va << ") < " #b " (" << _vb    \
           << ")";                                                            \
      TestFramework::recordFailure(__FILE__, __LINE__, _oss.str());           \
    }                                                                         \
  } while (0)

#define EXPECT_LE(a, b)                                                       \
  do {                                                                        \
    const auto _va = (a);                                                     \
    const auto _vb = (b);                                                     \
    if (!(_va <= _vb)) {                                                      \
      std::ostringstream _oss;                                                \
      _oss << "EXPECT_LE failed: " #a " (" << _va << ") > " #b " (" << _vb    \
           << ")";                                                            \
      TestFramework::recordFailure(__FILE__, __LINE__, _oss.str());           \
    }                                                                         \
  } while (0)
