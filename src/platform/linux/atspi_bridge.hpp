#ifndef MIMIKIT_PLATFORM_LINUX_ATSPI_BRIDGE_HPP_
#define MIMIKIT_PLATFORM_LINUX_ATSPI_BRIDGE_HPP_

#include <poll.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <systemd/sd-bus.h>

#include "core/accessibility.hpp"
#include "platform/linux/accessibility_status.hpp"
#include "platform/linux/atspi_tree.hpp"
#include "platform/linux/session_bus.hpp"

namespace mimikit {

// Shows the windows of the process to assistive technology over AT-SPI, while there is any. Until
// then it reads no tree, and wakes up only when the session bus says so. Never waits. Belongs to
// the UI thread.
//
// The objects are, below /org/a11y/atspi/accessible/:
//   root                     the application, whose children are the windows
//   WINDOW_WIDGET_PART       a node, by the number of its window and its AccessibleId
class AtspiBridge {
 public:
  AtspiBridge() = default;
  AtspiBridge(const AtspiBridge&) = delete;
  AtspiBridge& operator=(const AtspiBridge&) = delete;
  ~AtspiBridge() = default;

  // Names the application. Without it, that is the name of the program.
  void set_app_name(std::string name) { app_name_ = std::move(name); }

  // Has `source` tell what is in `window`, which is only a name for it here, or nobody if it is
  // null. Not used within this call, nor after another one for the window. `title` names the window
  // if the source does not.
  void SetSource(const void* window, AccessibleSource* source, bool popup, std::string title);
  // Replaces the title of `window`. Does nothing without a source, as SetSource brings a title.
  void SetTitle(const void* window, std::string title);
  // What the source of `window` tells may have changed.
  void Changed(const void* window);
  // Reads what changed and tells it. To be called at the end of events and tasks. Something that is
  // animated changes in every frame, so what comes soon after the last time waits for `deadline`.
  void Flush();

  // What to poll for, and when HandlePoll is due without events; empty for never.
  std::array<pollfd, 2> poll_fds() const;
  std::optional<SessionBus::Clock::time_point> deadline() const;
  // Handles what the poll of `poll_fds` found. A request may do what a click does.
  void HandlePoll(std::span<const pollfd> fds);

 private:
  // The text of the node with the focus, as it was last told.
  struct KnownText {
    AccessibleId node{};
    uint64_t revision = 0;
    AccessibleText content{};
  };
  struct Window {
    uint64_t number = 0;  // Never used again for another one.
    const void* key = nullptr;
    AccessibleSource* source = nullptr;
    bool popup = false;
    std::string title{};
    bool changed = true;
    // As it was last read and told. Empty until the first time.
    std::optional<AtspiTree> tree{};
    std::optional<KnownText> text{};
  };
  // What an object path names. Good until something is performed.
  struct Target {
    const Window* window = nullptr;  // Null for the application.
    size_t node = 0;
  };
  // The calls that D-Bus makes.
  struct Handlers;

  std::string name() const;
  void Connect(const std::string& address);
  void Disconnect();
  void Embed();
  static int HandleEmbedded(sd_bus_message* message, void* data, sd_bus_error* error);
  // The registry came or went. A new one knows no application.
  static int HandleRegistry(sd_bus_message* message, void* data, sd_bus_error* error);

  std::optional<Target> Resolve(const char* path) const;
  // Returns whether it was done. No Target is good afterwards.
  bool Perform(const Target& target, const AccessibleAction& action);

  void Emit(const std::string& path, const AtspiEvent& event, uint64_t window);
  // Reads the text of the node with the focus if it is another one, and adds what to tell.
  static void UpdateText(Window& window, std::vector<AtspiEvent>& events);
  void EmitRootChild(const char* detail, size_t index, uint64_t window);
  void Remove(size_t index);

  std::string app_name_;
  std::vector<Window> windows_;  // In the order they were opened.
  uint64_t last_window_ = 0;
  // Before it, no window is read. One time for all, so that they are told in the right order when
  // the focus goes from one to another.
  SessionBus::Clock::time_point next_read_{};
  bool started_ = false;
  std::unique_ptr<AccessibilityStatus> status_;  // Null without a source yet or a session bus.
  std::string address_;                          // Of `bus_`, or where it was before it was lost.
  std::unique_ptr<SessionBus> bus_;              // Of accessibility; null while nobody needs it.
  bool embedded_ = false;  // The bus is ready, and the registry was asked to take the application.
  BusSlot asked_embed_;
  BusSlot registry_;            // Tells of another registry.
  bool registry_lost_ = false;  // The one that was asked is gone.
  // The parent of the application, once the registry has told.
  std::string desktop_name_;
  std::string desktop_path_;
  int32_t app_id_ = 0;  // From the registry, which nobody needs, but it may ask for it.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_ATSPI_BRIDGE_HPP_
