#include "platform/wayland/wayland_clipboard.hpp"

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "platform/platform.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/task_queue.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "platform/wayland/wayland_window.hpp"

namespace mimikit {
namespace {

// The newest wl_data_device_manager whose events the listeners handle.
constexpr uint32_t kDataDeviceVersion = 3;

// The types of text, best first. All are offered; the best one offered is asked for.
constexpr std::array<const char*, 5> kTextTypes = {"text/plain;charset=utf-8", "UTF8_STRING",
                                                   "text/plain", "STRING", "TEXT"};

// How much of a paste is kept.
constexpr size_t kMaxPasteSize = size_t{1} << 20;

// How many copies may wait for their readers, so that readers that never read cannot use up the
// file descriptors.
constexpr size_t kMaxSends = 16;

bool SetNonBlocking(int fd) {
  const int flags = fcntl(fd, F_GETFL);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Like `write`, but a reader that has gone gives EPIPE alone: a library must not change what the
// process does on SIGPIPE, so the signal is blocked for this thread and taken back.
ssize_t WriteWithoutSigpipe(int fd, std::string_view data) {
  sigset_t pipe_signal;
  sigemptyset(&pipe_signal);
  sigaddset(&pipe_signal, SIGPIPE);
  sigset_t old_mask;
  pthread_sigmask(SIG_BLOCK, &pipe_signal, &old_mask);
  sigset_t pending;
  sigpending(&pending);
  const bool was_pending = sigismember(&pending, SIGPIPE) == 1;

  const ssize_t written = write(fd, data.data(), data.size());
  const int error = errno;
  if (written < 0 && error == EPIPE && !was_pending) {
    const timespec no_wait{};
    while (sigtimedwait(&pipe_signal, nullptr, &no_wait) < 0 && errno == EINTR) {
    }
  }
  pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
  errno = error;
  return written;
}

// Writes what `fd` takes of `text` from `written` on. Returns whether nothing is left to do, which
// is also so once the reader has gone.
bool WriteSome(int fd, std::string_view text, size_t& written) {
  while (written < text.size()) {
    const ssize_t count = WriteWithoutSigpipe(fd, text.substr(written));
    if (count >= 0) {
      written += static_cast<size_t>(count);
    } else if (errno != EINTR) {
      return errno != EAGAIN;
    }
  }
  return true;
}

// Cuts `text` to at most `kMaxPasteSize` bytes, between two code points.
void Truncate(std::string& text) {
  size_t size = kMaxPasteSize;
  while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0U) == 0x80U) {
    --size;
  }
  text.resize(size);
}

}  // namespace

UniqueFd::~UniqueFd() {
  if (fd_ >= 0) {
    close(fd_);
  }
}

void WaylandClipboard::Bind(wl_registry* registry, uint32_t name, uint32_t version) {
  if (manager_) {
    return;
  }
  manager_.reset(static_cast<wl_data_device_manager*>(wl_registry_bind(
    registry, name, &wl_data_device_manager_interface, std::min(version, kDataDeviceVersion))));
  AddDevice();
}

void WaylandClipboard::AddDevice() {
  static constexpr wl_data_device_listener kListener = {
    .data_offer = &HandleDataOffer,
    .enter = &HandleEnter,
    .leave = &HandleLeave,
    .motion = &HandleMotion,
    .drop = &HandleDrop,
    .selection = &HandleSelection,
  };
  if (device_ || !manager_ || seat_.proxy() == nullptr) {
    return;
  }
  device_.reset(wl_data_device_manager_get_data_device(manager_.get(), seat_.proxy()));
  if (device_) {
    wl_data_device_add_listener(device_.get(), &kListener, this);
  }
}

void WaylandClipboard::Copy(std::string text) {
  static constexpr wl_data_source_listener kListener = {
    .target = &HandleTarget,
    .send = &HandleSend,
    .cancelled = &HandleCancelled,
    .dnd_drop_performed = &HandleDropPerformed,
    .dnd_finished = &HandleDndFinished,
    .action = &HandleSourceAction,
  };
  if (!device_) {
    return;
  }
  Proxy<wl_data_source> source(wl_data_device_manager_create_data_source(manager_.get()));
  if (!source) {
    return;
  }
  wl_data_source_add_listener(source.get(), &kListener, this);
  for (const char* type : kTextTypes) {
    wl_data_source_offer(source.get(), type);
  }
  wl_data_device_set_selection(device_.get(), source.get(), seat_.input_serial());
  // The old source goes after the new one has taken its place.
  source_ = std::move(source);
  text_ = std::make_shared<const std::string>(std::move(text));
}

void WaylandClipboard::Paste(WaylandWindow* window) {
  receive_.reset();
  const uint64_t id = ++last_receive_;
  if (source_) {
    receive_.emplace(Receive{.window = window, .id = id, .fd = {}, .text = *text_});
    tasks_.Push([this, id] {
      if (receive_ && receive_->id == id) {
        Deliver();
      }
    });
    return;
  }
  if (!selection_ || selection_->type == kTextTypes.size()) {
    return;
  }
  // Only the end that is read here does not block: the other client expects an ordinary pipe.
  std::array<int, 2> ends = {-1, -1};
  if (pipe2(ends.data(), O_CLOEXEC) != 0) {
    return;
  }
  UniqueFd read_end(ends[0]);
  const UniqueFd write_end(ends[1]);
  if (!SetNonBlocking(read_end.get())) {
    return;
  }
  // libwayland sends a duplicate, so this end can close now.
  wl_data_offer_receive(selection_->proxy.get(), kTextTypes[selection_->type], write_end.get());
  receive_.emplace(Receive{.window = window, .id = id, .fd = std::move(read_end), .text = {}});
}

void WaylandClipboard::CancelPaste(const WaylandWindow* window) {
  if (receive_ && receive_->window == window) {
    receive_.reset();
  }
}

void WaylandClipboard::AddPollFds(std::vector<pollfd>& fds) const {
  for (const Send& send : sends_) {
    fds.push_back({.fd = send.fd.get(), .events = POLLOUT, .revents = 0});
  }
  if (receive_ && receive_->fd.get() >= 0) {
    fds.push_back({.fd = receive_->fd.get(), .events = POLLIN, .revents = 0});
  }
}

// Events dispatched since the poll may have replaced a transfer by one with the same descriptor.
// Nothing blocks, so whatever is reported is simply tried, and the call itself says how it went.
void WaylandClipboard::HandlePoll(std::span<const pollfd> fds) {
  const auto ready = [fds](int fd) {
    return std::ranges::any_of(
      fds, [fd](const pollfd& polled) { return polled.fd == fd && polled.revents != 0; });
  };
  std::erase_if(sends_, [&ready](Send& send) {
    return ready(send.fd.get()) && WriteSome(send.fd.get(), *send.text, send.written);
  });
  if (receive_ && ready(receive_->fd.get())) {
    Read();
  }
}

void WaylandClipboard::Read() {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init): filled by read.
  std::array<char, 16384> buffer;
  std::string& text = receive_->text;
  while (text.size() <= kMaxPasteSize) {
    const ssize_t count = read(receive_->fd.get(), buffer.data(), buffer.size());
    if (count > 0) {
      text.append(buffer.data(), static_cast<size_t>(count));
    } else if (count == 0) {
      Deliver();
      return;
    } else if (errno != EINTR) {
      if (errno != EAGAIN) {
        receive_.reset();
      }
      return;
    }
  }
  Truncate(text);
  Deliver();
}

void WaylandClipboard::Deliver() {
  // Taken first: the delegate may paste again.
  const Receive done = std::move(*receive_);
  receive_.reset();
  if (WindowDelegate* delegate = done.window->input_delegate()) {
    delegate->OnPaste(done.text);
  }
}

void WaylandClipboard::HandleDataOffer(void* data, wl_data_device* /*device*/,
                                       wl_data_offer* offer) {
  static constexpr wl_data_offer_listener kListener = {
    .offer = &HandleOfferType,
    .source_actions = &HandleSourceActions,
    .action = &HandleOfferAction,
  };
  auto* self = static_cast<WaylandClipboard*>(data);
  self->incoming_ =
    std::make_unique<Offer>(Offer{.proxy = Proxy<wl_data_offer>(offer), .type = kTextTypes.size()});
  wl_data_offer_add_listener(offer, &kListener, self->incoming_.get());
}

void WaylandClipboard::HandleOfferType(void* data, wl_data_offer* /*offer*/, const char* type) {
  auto* offer = static_cast<Offer*>(data);
  const auto* found = std::ranges::find(kTextTypes, std::string_view(type),
                                        [](const char* text) { return std::string_view(text); });
  offer->type = std::min(offer->type, static_cast<size_t>(found - kTextTypes.begin()));
}

std::unique_ptr<WaylandClipboard::Offer> WaylandClipboard::TakeIncoming(
  const wl_data_offer* offer) {
  if (incoming_ && incoming_->proxy.get() == offer) {
    return std::move(incoming_);
  }
  return nullptr;
}

void WaylandClipboard::HandleSelection(void* data, wl_data_device* /*device*/,
                                       wl_data_offer* offer) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->selection_ = self->TakeIncoming(offer);
}

void WaylandClipboard::HandleEnter(void* data, wl_data_device* /*device*/, uint32_t /*serial*/,
                                   wl_surface* /*surface*/, wl_fixed_t /*x*/, wl_fixed_t /*y*/,
                                   wl_data_offer* offer) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->drag_ = self->TakeIncoming(offer);
}

void WaylandClipboard::HandleLeave(void* data, wl_data_device* /*device*/) {
  static_cast<WaylandClipboard*>(data)->drag_.reset();
}

void WaylandClipboard::HandleDrop(void* data, wl_data_device* /*device*/) {
  static_cast<WaylandClipboard*>(data)->drag_.reset();
}

void WaylandClipboard::HandleSend(void* data, wl_data_source* source, const char* /*type*/,
                                  int32_t fd) {
  auto* self = static_cast<WaylandClipboard*>(data);
  Send send = {.fd = UniqueFd(fd), .text = self->text_};
  // Every type offered is the same bytes.
  if (source != self->source_.get() || !SetNonBlocking(fd) ||
      WriteSome(fd, *send.text, send.written)) {
    return;
  }
  if (self->sends_.size() == kMaxSends) {
    self->sends_.erase(self->sends_.begin());
  }
  self->sends_.push_back(std::move(send));
}

void WaylandClipboard::HandleCancelled(void* data, wl_data_source* source) {
  auto* self = static_cast<WaylandClipboard*>(data);
  if (source == self->source_.get()) {
    self->source_.reset();
    self->text_.reset();
  }
}

}  // namespace mimikit
