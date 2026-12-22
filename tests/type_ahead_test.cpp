#include "ui/type_ahead.hpp"

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

using std::chrono::milliseconds;

// A list of names and where the user is in it.
struct Fixture {
  explicit Fixture(std::vector<std::string> items = {"Anh", "Bình", "Đà Lạt", "Đà Nẵng", "Dũng",
                                                     "Ánh"})
      : items(std::move(items)) {}

  // Types `text` after `wait`, goes where it says and returns that.
  std::optional<size_t> Type(std::string_view text, milliseconds wait = milliseconds(100)) {
    now += wait;
    const std::optional<size_t> found =
      type_ahead.Type(text, now, items.size(), [this](size_t i) { return items[i]; }, current);
    if (found) {
      current = found;
    }
    return found;
  }

  std::vector<std::string> items;
  std::optional<size_t> current;
  TypeAhead type_ahead;
  TypeAhead::TimePoint now;
};

TEST_CASE("a longer prefix stays at the current item while it matches") {
  Fixture f;
  CHECK(f.Type("d") == 2);
  CHECK(f.Type("a") == 2);
  CHECK(f.Type(" ") == 2);
  CHECK(f.Type("n") == 3);
  CHECK(f.Type("a") == 3);
}

TEST_CASE("one letter goes to the next item that starts with it, and wraps") {
  Fixture f;
  f.current = 0;
  CHECK(f.Type("a") == 5);
  CHECK(f.Type("a", milliseconds(1001)) == 0);
}

TEST_CASE("the same letter again cycles through its items") {
  Fixture f;
  CHECK(f.Type("d") == 2);
  CHECK(f.Type("d") == 3);
  CHECK(f.Type("D") == 4);
  CHECK(f.Type("đ") == 2);
}

TEST_CASE("an item that starts with all of a repeated letter comes before cycling") {
  Fixture f({"Aaron", "Abe", "Adam"});
  CHECK(f.Type("a") == 0);
  CHECK(f.Type("a") == 0);
  CHECK(f.Type("a") == 1);
  CHECK(f.Type("a") == 2);
}

TEST_CASE("what is typed is forgotten a second after the last letter") {
  Fixture f;
  CHECK(f.Type("b") == 1);
  CHECK(f.Type("i", milliseconds(1000)) == 1);
  CHECK(f.Type("n", milliseconds(1000)) == 1);
  CHECK(f.Type("a", milliseconds(1001)) == 5);
}

TEST_CASE("a space belongs to what is typed only after a letter") {
  Fixture f;
  const auto takes = [&](std::string_view text, milliseconds wait = milliseconds(0)) {
    return f.type_ahead.Takes(text, f.now + wait);
  };
  CHECK_FALSE(takes(" "));
  CHECK_FALSE(takes(""));
  CHECK(takes("a"));
  f.Type("a");
  CHECK(takes(" ", milliseconds(1000)));
  CHECK_FALSE(takes(" ", milliseconds(1001)));
  CHECK_FALSE(takes(""));
}

TEST_CASE("without a match nothing moves, and what is typed stays") {
  Fixture f;
  CHECK(f.Type("b") == 1);
  CHECK(f.Type("x") == std::nullopt);
  CHECK(f.Type("i") == std::nullopt);
  CHECK(f.current == 1);
  CHECK(f.type_ahead.Takes(" ", f.now));
}

TEST_CASE("a mark typed on its own belongs to the letter before it") {
  Fixture f;
  CHECK(f.Type("a") == 0);
  CHECK(f.Type("\u0301") == 0);
  CHECK(f.Type("n") == 0);
}

TEST_CASE("typing in an empty list finds nothing") {
  Fixture f({});
  CHECK(f.Type("a") == std::nullopt);
  CHECK(f.Type("a") == std::nullopt);
  CHECK(f.Type("b") == std::nullopt);
}

}  // namespace
}  // namespace mimikit
