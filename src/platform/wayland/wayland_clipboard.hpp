#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_

#include <poll.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "platform/wayland/proxy.hpp"

namespace mimikit {

class TaskQueue;
class WaylandSeat;
class WaylandWindow;

// Sole owner of a file descriptor, or of none.
class UniqueFd {
 public:
  UniqueFd() = default;
  explicit UniqueFd(int fd) : fd_(fd) {}
  UniqueFd(UniqueFd&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
  UniqueFd& operator=(UniqueFd&& other) noexcept {
    std::swap(fd_, other.fd_);  // `other` closes what this held.
    return *this;
  }
  ~UniqueFd();

  int get() const { return fd_; }  // -1 for none.

 private:
  int fd_ = -1;
};

// Copy and paste of text through the wl_data_device of the seat. Never blocks: the pipes are read
// and written as far as they allow, and the event loop polls them for the rest. Without a
// wl_data_device_manager or a seat it does nothing. Belongs to the UI thread.
class WaylandClipboard {
 public:
  // Both are kept and must outlive this. `tasks` answers a paste of this client's own text.
  WaylandClipboard(const WaylandSeat& seat, TaskQueue& tasks) : seat_(seat), tasks_(tasks) {}
  WaylandClipboard(const WaylandClipboard&) = delete;
  WaylandClipboard& operator=(const WaylandClipboard&) = delete;
  ~WaylandClipboard() = default;

  // Binds the wl_data_device_manager global, unless one is bound already.
  void Bind(wl_registry* registry, uint32_t name, uint32_t version);
  // Makes the wl_data_device once both the manager and the seat are bound.
  void AddDevice();

  // Offers `text` as the selection, with the serial of the seat's latest input.
  void Copy(std::string text);
  // Asks for the selection's text, which `window`'s delegate gets in a later turn of the event
  // loop, if at all. Replaces the paste that waits.
  void Paste(WaylandWindow* window);
  // Drops the paste of `window`, if it is the one that waits.
  void CancelPaste(const WaylandWindow* window);

  // Appends what `poll` is to wait for: nothing while no transfer is under way.
  void AddPollFds(std::vector<pollfd>& fds) const;
  // Goes on with the transfers that `fds`, as appended by `AddPollFds`, report as ready.
  void HandlePoll(std::span<const pollfd> fds);

 private:
  // A wl_data_offer and the best text type it has.
  struct Offer {
    Proxy<wl_data_offer> proxy;
    size_t type = 0;  // Index into the text types; their number while there is none.
  };

  // A copy that another client reads more slowly than it can be written.
  struct Send {
    UniqueFd fd;
    std::shared_ptr<const std::string> text;  // Shared with the source, which may go first.
    size_t written = 0;
  };

  // The paste that waits.
  struct Receive {
    WaylandWindow* window = nullptr;
    uint64_t id = 0;
    UniqueFd fd;  // None for this client's own text.
    std::string text;
  };

  static void HandleDataOffer(void* data, wl_data_device* device, wl_data_offer* offer);
  static void HandleEnter(void* data, wl_data_device* device, uint32_t serial, wl_surface* surface,
                          wl_fixed_t x, wl_fixed_t y, wl_data_offer* offer);
  static void HandleLeave(void* data, wl_data_device* device);
  static void HandleMotion(void* /*data*/, wl_data_device* /*device*/, uint32_t /*time*/,
                           wl_fixed_t /*x*/, wl_fixed_t /*y*/) {}
  static void HandleDrop(void* data, wl_data_device* device);
  static void HandleSelection(void* data, wl_data_device* device, wl_data_offer* offer);

  static void HandleOfferType(void* data, wl_data_offer* offer, const char* type);
  static void HandleSourceActions(void* /*data*/, wl_data_offer* /*offer*/, uint32_t /*actions*/) {}
  static void HandleOfferAction(void* /*data*/, wl_data_offer* /*offer*/, uint32_t /*action*/) {}

  static void HandleTarget(void* /*data*/, wl_data_source* /*source*/, const char* /*type*/) {}
  static void HandleSend(void* data, wl_data_source* source, const char* type, int32_t fd);
  static void HandleCancelled(void* data, wl_data_source* source);
  static void HandleDropPerformed(void* /*data*/, wl_data_source* /*source*/) {}
  static void HandleDndFinished(void* /*data*/, wl_data_source* /*source*/) {}
  static void HandleSourceAction(void* /*data*/, wl_data_source* /*source*/, uint32_t /*action*/) {}

  // Returns the offer just introduced if it is `offer`, and null otherwise.
  std::unique_ptr<Offer> TakeIncoming(const wl_data_offer* offer);
  // Reads what has arrived, and delivers the paste if that was all.
  void Read();
  // Hands the paste that waits to its window.
  void Deliver();

  const WaylandSeat& seat_;
  TaskQueue& tasks_;

  // In creation order: the objects made later are destroyed first.
  Proxy<wl_data_device_manager> manager_;
  Proxy<wl_data_device> device_;
  std::unique_ptr<Offer> incoming_;          // Introduced, but not yet said what it is for.
  std::unique_ptr<Offer> selection_;         // The clipboard.
  std::unique_ptr<Offer> drag_;              // Never accepted; kept until it leaves.
  Proxy<wl_data_source> source_;             // Set while this client owns the selection.
  std::shared_ptr<const std::string> text_;  // What `source_` offers.

  std::vector<Send> sends_;  // Oldest first.
  std::optional<Receive> receive_;
  uint64_t last_receive_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_
