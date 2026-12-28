#ifndef MIMIKIT_TESTING_HARNESS_HPP_
#define MIMIKIT_TESTING_HARNESS_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <vector>

#include "app/app_core.hpp"
#include "app/render_thread.hpp"
#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/testing.hpp"
#include "testing/test_platform.hpp"

namespace mimikit::testing {

// What a TestApp and its TestWindows do: an App on a TestPlatform, with a renderer that draws
// nothing. Reads the windows as assistive technology does, and uses them by pointer and keys.
class Harness {
 public:
  using Where = std::source_location;

  // A node that was found, in one of the surfaces.
  struct Found {
    uint64_t surface = 0;
    AccessibleNode node{};
  };
  // Where the pointer has to go for a node.
  struct Spot {
    uint64_t surface = 0;
    Point point{};
    AccessibleId node{};
    bool on_inner = false;  // Something in the node gets the click, as it has no place of its own.
  };

  static std::expected<std::unique_ptr<Harness>, Error> Create(TestOptions options);

  App& app() { return *app_; }
  TestPlatform& platform() { return *platform_; }
  TestWindow Handle(uint64_t id) { return {this, id}; }

  void Fail(std::string message, const Where& where) const;

  // Returns whether it came to an end, which else is a failure.
  bool Settle(const Where& where) { return Settle(kMostFrames, where); }
  void Advance(std::chrono::milliseconds time, const Where& where);
  bool WaitUntil(const std::function<bool()>& done, std::chrono::milliseconds most,
                 const Where& where);

  // Returns the window, or null and fails if it is closed.
  TestSurface* Open(const TestWindow& window, const Where& where) const;
  // All that `query` matches, but for its `nth`. Nothing in a window that is closed.
  std::vector<Found> FindAll(const TestWindow& window, const Query& query) const;
  // The one that `query` is for. Fails if there is not one.
  std::optional<Found> FindOne(const TestWindow& window, const Query& query,
                               const Where& where) const;
  Node Describe(const Found& found) const;
  std::string TreeOf(const TestWindow& window) const;

  // Finds the node, scrolls to it if needed, and returns where the pointer reaches it. Fails if it
  // does not, or if the node is disabled and `use` is set.
  std::optional<Spot> Aim(const TestWindow& window, const Query& query, bool use,
                          const Where& where);
  // Moves the pointer there too. As that may change what is there, looks again until it is on the
  // node.
  std::optional<Spot> GoTo(const TestWindow& window, const Query& query, bool use,
                           const KeyModifiers& modifiers, const Where& where);
  // Drags from `from`, where the pointer is, to what `query` is for.
  void DragTo(const TestWindow& window, const Spot& from, const Query& query, const Where& where);
  void MoveTo(const Spot& spot, const KeyModifiers& modifiers, const Where& where);
  // Sends a press or a release there, unless the surface was closed meanwhile.
  void SendButton(const Spot& spot, PointerEvent event, const Where& where);
  // Returns where the pointer is in the window or its popup. Fails if it is in neither.
  std::optional<Spot> MouseIn(const TestWindow& window, const Where& where) const;
  // Moves the pointer out of all windows, which gives up what it holds.
  void LeaveMouse(const Where& where);
  // Whether SendButton has pressed the primary button and not let go of it.
  bool mouse_held() const { return mouse_held_; }
  // Drags from `from`, where the pointer is.
  void Drag(const Spot& from, Point to, const Where& where);

  // Returns what gets the keys. Fails if `window` is not active.
  TestSurface* KeyTarget(const TestWindow& window, const Where& where) const;
  void HoldKey(const TestWindow& window, KeyEvent event, const Where& where);
  // Lets go of the key that was held last, if there is one.
  void ReleaseKey(const Where& where);
  // Presses and releases a key.
  void Stroke(const TestWindow& window, KeyEvent event, const Where& where);
  void SendTextInput(const TestWindow& window, const TextInputEdit& edit, const Where& where);

 private:
  // A frame of an animation asks for the next one, so that in one moment there would be no end.
  // This many are enough for what needs another look at what was laid out.
  static constexpr int kMostFrames = 8;
  static constexpr std::chrono::milliseconds kFrameTime{16};

  Harness() = default;

  bool Settle(int most_frames, const Where& where);
  // Waits until the render thread has done its work, as it lets go of closed windows.
  void FinishRendering();
  // Whether `node` is in what `window` looks at.
  static bool InScope(const TestWindow& window, const AccessibleTree& tree, size_t node);
  // Returns where the pointer reaches the node as it is now, if it is still there and there is such
  // a place: `now` if that is one.
  std::optional<Spot> SpotOn(uint64_t surface, AccessibleId id,
                             std::optional<Point> now = std::nullopt) const;

  struct HeldKey {
    uint64_t surface = 0;
    KeyEvent event{};  // Of its release.
  };

  bool mouse_held_ = false;
  std::optional<HeldKey> held_key_;
  std::function<void(const Failure&)> on_failure_;
  // In the App, which they live as long as.
  TestPlatform* platform_ = nullptr;
  RenderThread* render_thread_ = nullptr;
  AppCore* core_ = nullptr;
  std::unique_ptr<App> app_;
};

}  // namespace mimikit::testing

#endif  // MIMIKIT_TESTING_HARNESS_HPP_
