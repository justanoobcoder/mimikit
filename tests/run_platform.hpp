#ifndef MIMIKIT_TESTS_RUN_PLATFORM_HPP_
#define MIMIKIT_TESTS_RUN_PLATFORM_HPP_

#include <chrono>
#include <functional>

#include <doctest/doctest.h>

#include "platform/platform.hpp"

namespace mimikit {

// Runs the event loop for `time`.
inline void RunFor(Platform& platform, std::chrono::milliseconds time) {
  platform.PostAt(std::chrono::steady_clock::now() + time, [&platform] { platform.Quit(); });
  REQUIRE(platform.Run());
}

// Runs the event loop until `done`, or fails the test after a few seconds.
inline void RunUntil(Platform& platform, const std::function<bool()>& done) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!done()) {
    // Not REQUIRE, which goes on without exceptions.
    if (std::chrono::steady_clock::now() >= deadline) {
      FAIL_CHECK("nothing came");
      return;
    }
    RunFor(platform, std::chrono::milliseconds(5));
  }
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_RUN_PLATFORM_HPP_
