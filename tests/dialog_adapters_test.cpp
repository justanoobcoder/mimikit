#include "app/dialog_adapters.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/signal.hpp"

namespace mimikit {
namespace {

TEST_CASE("the filter that a dialog starts with is one in the list") {
  const std::vector<FileFilter> filters = {{.name = "a", .patterns = {"*.a"}},
                                           {.name = "b", .patterns = {"*.b"}}};
  CHECK(PlaceOf(Signal<int>(0), filters) == 0);
  CHECK(PlaceOf(Signal<int>(1), filters) == 1);
  CHECK(PlaceOf(Signal<int>(2), filters) == std::nullopt);
  CHECK(PlaceOf(Signal<int>(-1), filters) == std::nullopt);
  CHECK(PlaceOf(Signal<int>(0), {}) == std::nullopt);
  CHECK(PlaceOf(std::nullopt, filters) == std::nullopt);
}

TEST_CASE("a dialog tells the filter it was left at before the result") {
  const Signal<int> filter(0);
  int seen = -1;
  std::vector<std::string> files;
  const auto done = [&](FilesResult result) {
    seen = filter.Peek();
    files = result.value_or(std::vector<std::string>());
  };
  Telling(filter, done)(std::vector<std::string>{"/a"}, 1);
  CHECK(seen == 1);
  CHECK(files == std::vector<std::string>{"/a"});
  // The system did not say.
  Telling(filter, done)(std::vector<std::string>(), std::nullopt);
  CHECK(filter.Peek() == 1);
  CHECK(files.empty());
  // Without a signal, only the result is passed on.
  Telling(std::nullopt, done)(std::vector<std::string>{"/b"}, 0);
  CHECK(filter.Peek() == 1);
  CHECK(files == std::vector<std::string>{"/b"});
}

TEST_CASE("a dialog for one file gives the path, nothing if cancelled, or the error") {
  std::optional<FileResult> result;
  const auto one = [&result] {
    return ForOne([&result](FileResult file) { result = std::move(file); });
  };
  one()(std::vector<std::string>{"/a"});
  REQUIRE(result);
  REQUIRE(*result);
  CHECK(**result == "/a");
  one()(std::vector<std::string>());
  REQUIRE(*result);
  CHECK_FALSE(result->value().has_value());
  one()(std::unexpected(Error{"no portal"}));
  REQUIRE_FALSE(result->has_value());
  CHECK(result->error().message == "no portal");
}

}  // namespace
}  // namespace mimikit
