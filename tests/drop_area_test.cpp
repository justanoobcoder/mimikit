#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using Paths = std::vector<std::string>;

// The places of the frames that are drawn.
std::vector<Rect> Frames(const Frame& frame) {
  std::vector<Rect> frames;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->border_width == style::kRingWidth &&
        rect->border_color == kLightTheme.ring) {
      frames.push_back(rect->rect);
    }
  }
  return frames;
}

TEST_CASE("a DropArea has a frame while files are over it, and gets their paths") {
  Paths dropped;
  TestWindow window(
    Column({.align = Align::kStart},
           DropArea({.on_drop = [&dropped](const Paths& paths) { dropped = paths; }},
                    Box({.width = 100, .height = 40}, Text("a"))),
           Box({.height = 40}, Text("b"))));
  window.Paint();
  CHECK(!window.root.OnFilesOver(Point{10, 60}));
  CHECK(Frames(window.Paint()).empty());
  CHECK(window.root.OnFilesOver(Point{90, 35}));
  const std::vector<Rect> shown = Frames(window.Paint());
  REQUIRE(shown.size() == 1);
  CHECK(shown[0].width == 100);
  CHECK(shown[0].height == 40);
  CHECK(shown[0].x == 0);
  SUBCASE("they leave") { CHECK(!window.root.OnFilesOver(std::nullopt)); }
  SUBCASE("they are dropped") {
    window.root.OnFilesOver(std::nullopt);
    window.root.OnFilesDropped({90, 35}, {"/a", "/b"});
    CHECK(dropped == Paths{"/a", "/b"});
    dropped.clear();
    window.root.OnFilesDropped({10, 60}, {"/a"});
    CHECK(dropped.empty());
  }
  CHECK(Frames(window.Paint()).empty());
}

TEST_CASE("of nested DropAreas the innermost one that takes files gets them") {
  std::string dropped;
  const Signal<bool> disabled{false};
  TestWindow window(DropArea(
    {.on_drop = [&dropped](const Paths& /*paths*/) { dropped += "outer "; }},
    Column({},
           DropArea({.on_drop = [&dropped](const Paths& /*paths*/) { dropped += "inner "; },
                     .disabled = disabled},
                    Button({.label = "a"})),
           DropArea({}, Box({.height = 20}, Text("b"))))));
  window.Paint();
  CHECK(window.root.OnFilesOver(Point{5, 5}));
  const std::vector<Rect> inner = Frames(window.Paint());
  REQUIRE(inner.size() == 1);
  window.root.OnFilesDropped({5, 5}, {"/a"});
  // While the files rest on it.
  disabled.set(true);
  const std::vector<Rect> outer = Frames(window.Paint());
  REQUIRE(outer.size() == 1);
  CHECK(outer[0].height > inner[0].height);
  window.root.OnFilesDropped({5, 5}, {"/a"});
  CHECK(dropped == "inner outer ");
}

TEST_CASE("a DropArea behind a dialog takes no files, and one in it does") {
  std::string dropped;
  const Signal<bool> open{false};
  TestWindow window(DropArea(
    {.on_drop = [&dropped](const Paths& /*paths*/) { dropped += "page "; }},
    Dialog({.open = open}, [&dropped] {
      return DropArea({.on_drop = [&dropped](const Paths& /*paths*/) { dropped += "dialog "; }},
                      Box({.width = 60, .height = 40}, Text("a")));
    })));
  window.Paint();
  window.root.OnFilesDropped({100, 50}, {"/a"});
  open.set(true);
  window.Paint();
  CHECK(!window.root.OnFilesOver(Point{2, 2}));
  CHECK(window.root.OnFilesOver(Point{100, 50}));
  window.root.OnFilesDropped({100, 50}, {"/a"});
  // The area goes while the files are over it.
  open.set(false);
  window.Paint();
  window.root.OnFilesOver(std::nullopt);
  CHECK(dropped == "page dialog ");
}

TEST_CASE("files find a DropArea in a row of a list, and end what is being composed") {
  const Signal<std::string> value{std::string()};
  std::string read;
  TestWindow window(
    Column({}, TextField({.value = value}),
           Grow(ListView([] { return std::vector<int>{1, 2}; }, [](int id) { return id; },
                         [&read, value](const Signal<int>&) {
                           return DropArea(
                             {.on_drop = [&read, value](const Paths&) { read = value.Peek(); }},
                             Text("row"));
                         }))));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  window.Paint();
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  CHECK(window.root.OnFilesOver(Point{10, 45}));
  window.root.OnFilesDropped({10, 45}, {"/a"});
  CHECK(read == "vi\u1ec7t");
}

TEST_CASE("a DropArea that a Show hides has lost its frame when it is back") {
  const Signal<bool> shown{true};
  TestWindow window(Column({}, Show(shown, DropArea({.on_drop = [](const Paths& /*paths*/) {}},
                                                    Box({.height = 40}, Text("a"))))));
  window.Paint();
  REQUIRE(window.root.OnFilesOver(Point{10, 10}));
  REQUIRE(Frames(window.Paint()).size() == 1);
  shown.set(false);
  window.Paint();
  window.root.OnFilesOver(std::nullopt);
  shown.set(true);
  CHECK(Frames(window.Paint()).empty());
}

}  // namespace
}  // namespace mimikit
