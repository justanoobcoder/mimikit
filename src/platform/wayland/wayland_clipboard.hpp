#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_

#include <poll.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/input.hpp"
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

// Copy and paste of text: the clipboard through the wl_data_device of the seat, and the primary
// selection through its zwp_primary_selection_device_v1. Never blocks: the pipes are read and
// written as far as they allow, and the event loop polls them for the rest. Without a seat, or the
// manager of a kind, that kind does nothing. Belongs to the UI thread.
class WaylandClipboard {
 public:
  // All are kept and must outlive this. `tasks` answers a paste of this client's own clipboard.
  WaylandClipboard(wl_display* display, const WaylandSeat& seat, TaskQueue& tasks);
  WaylandClipboard(const WaylandClipboard&) = delete;
  WaylandClipboard& operator=(const WaylandClipboard&) = delete;
  ~WaylandClipboard() = default;

  // Binds the wl_data_device_manager global, unless one is bound already.
  void Bind(wl_registry* registry, uint32_t name, uint32_t version);
  // Binds the zwp_primary_selection_device_manager_v1 global, unless one is bound already.
  void BindPrimary(wl_registry* registry, uint32_t name);
  // Makes the device of each manager once both that and the seat are bound.
  void AddDevice();
  // Drops the devices and what was copied or offered through them, as their seat is gone.
  void RemoveDevice();

  // Offers `text` as the selection of that kind, with the serial of the seat's latest input.
  void Copy(ClipboardKind kind, std::string text);
  // Asks for the text of the selection of that kind, which `window`'s delegate gets in a later turn
  // of the event loop, if at all. Replaces the paste that waits.
  void Paste(ClipboardKind kind, WaylandWindow* window);
  // Drops the paste of `window`, if it is the one that waits.
  void CancelPaste(const WaylandWindow* window);

  // Appends what `poll` is to wait for: nothing while no transfer is under way.
  void AddPollFds(std::vector<pollfd>& fds) const;
  // Goes on with the transfers that `fds`, as appended by `AddPollFds`, report as ready.
  void HandlePoll(std::span<const pollfd> fds);

 private:
  // What another client offers, and the best text type it has.
  template <typename T>
  struct Offer {
    Proxy<T> proxy;
    size_t type = 0;     // Index into the text types; their number while there is none.
    std::string mark{};  // The type that says whose copy it is, if one of mimikit's was offered.
  };
  using DataOffer = Offer<wl_data_offer>;
  using PrimaryOffer = Offer<zwp_primary_selection_offer_v1>;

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
    UniqueFd fd;  // None for this client's own clipboard.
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
  static void HandleCopyAnswered(void* data, wl_callback* callback, uint32_t serial);

  static void HandleOfferType(void* data, wl_data_offer* offer, const char* type);
  static void HandleSourceActions(void* /*data*/, wl_data_offer* /*offer*/, uint32_t /*actions*/) {}
  static void HandleOfferAction(void* /*data*/, wl_data_offer* /*offer*/, uint32_t /*action*/) {}

  static void HandleTarget(void* /*data*/, wl_data_source* /*source*/, const char* /*type*/) {}
  static void HandleSend(void* data, wl_data_source* source, const char* type, int32_t fd);
  static void HandleCancelled(void* data, wl_data_source* source);
  static void HandleDropPerformed(void* /*data*/, wl_data_source* /*source*/) {}
  static void HandleDndFinished(void* /*data*/, wl_data_source* /*source*/) {}
  static void HandleSourceAction(void* /*data*/, wl_data_source* /*source*/, uint32_t /*action*/) {}

  static void HandlePrimaryOffer(void* data, zwp_primary_selection_device_v1* device,
                                 zwp_primary_selection_offer_v1* offer);
  static void HandlePrimarySelection(void* data, zwp_primary_selection_device_v1* device,
                                     zwp_primary_selection_offer_v1* offer);
  static void HandlePrimaryOfferType(void* data, zwp_primary_selection_offer_v1* offer,
                                     const char* type);
  static void HandlePrimarySend(void* data, zwp_primary_selection_source_v1* source,
                                const char* type, int32_t fd);
  static void HandlePrimaryCancelled(void* data, zwp_primary_selection_source_v1* source);

  // Returns the offer just introduced if it is `offer`, and null otherwise.
  template <typename T>
  static std::unique_ptr<Offer<T>> TakeIncoming(std::unique_ptr<Offer<T>>& incoming,
                                                const T* offer);
  void CopyPrimary(std::string text);
  // Pastes what `receive` has the owner write to the descriptor that it is given.
  void PasteFrom(WaylandWindow* window, const std::function<void(int fd)>& receive);
  // Writes `text` to `fd`, which it owns from now on.
  void StartSend(int fd, std::shared_ptr<const std::string> text);
  // Reads what has arrived, and delivers the paste if that was all.
  void Read();
  // Hands the paste that waits to its window.
  void Deliver();

  wl_display* const display_;
  const WaylandSeat& seat_;
  TaskQueue& tasks_;

  // In creation order: the objects made later are destroyed first.
  Proxy<wl_data_device_manager> manager_;
  Proxy<wl_data_device> device_;
  std::unique_ptr<DataOffer> incoming_;      // Introduced, but not yet said what it is for.
  std::unique_ptr<DataOffer> selection_;     // The clipboard.
  std::unique_ptr<DataOffer> drag_;          // Never accepted; kept until it leaves.
  Proxy<wl_data_source> source_;             // Set while this client owns the selection.
  std::shared_ptr<const std::string> text_;  // What `source_` offers.
  // A type that `source_` offers besides text, which no other client and no earlier copy does: a
  // clipboard manager offers the types of the copy that it kept.
  std::string own_type_;
  const std::string own_type_stem_;  // What the types of all copies of this object begin with.
  uint64_t copies_ = 0;
  // Set from a copy until the compositor has answered it. Until then it may still name what is
  // older than the copy, such as an earlier copy or what another client had, so `not_owner_` does
  // not count yet. It names the copy itself before it answers.
  Proxy<wl_callback> copying_;
  // The selection that the compositor named last, since the copy, is not `source_`. Once
  // `copying_` is answered, that means `source_` does not have it: the compositor drops a request
  // with an old serial without a word.
  bool not_owner_ = false;

  // The same for the primary selection.
  Proxy<zwp_primary_selection_device_manager_v1> primary_manager_;
  Proxy<zwp_primary_selection_device_v1> primary_device_;
  std::unique_ptr<PrimaryOffer> primary_incoming_;
  std::unique_ptr<PrimaryOffer> primary_selection_;
  Proxy<zwp_primary_selection_source_v1> primary_source_;
  std::shared_ptr<const std::string> primary_text_;

  std::vector<Send> sends_;  // Oldest first.
  std::optional<Receive> receive_;
  uint64_t last_receive_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_CLIPBOARD_HPP_
