#include "platform/wayland/wayland_clipboard.hpp"

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "mimikit/geometry.hpp"
#include "platform/linux/file_uri.hpp"
#include "platform/platform.hpp"
#include "platform/unique_fd.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/task_queue.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "platform/wayland/wayland_window.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

// The newest wl_data_device_manager whose events the listeners handle.
constexpr uint32_t kDataDeviceVersion = 3;

// The types of text, best first. All are offered; the best one offered is asked for.
constexpr std::array<const char*, 5> kTextTypes = {"text/plain;charset=utf-8", "UTF8_STRING",
                                                   "text/plain", "STRING", "TEXT"};

// What the type begins with that marks a copy of a mimikit app.
constexpr std::string_view kMarkPrefix = "application/x-mimikit-";

// How much of a paste is kept.
constexpr size_t kMaxPasteSize = size_t{1} << 20;

// The type of a list of files, and how long one may be. A longer one is given up.
constexpr const char* kFilesType = "text/uri-list";
constexpr size_t kMaxFilesSize = size_t{16} << 20;

// How many copies may wait for their readers, so that readers that never read cannot use up the
// file descriptors.
constexpr size_t kMaxSends = 16;

// Returns the better of the text type at `best` and `type`, which may be none.
size_t BetterType(size_t best, std::string_view type) {
  const auto* found =
    std::ranges::find(kTextTypes, type, [](const char* text) { return std::string_view(text); });
  return std::min(best, static_cast<size_t>(found - kTextTypes.begin()));
}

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

enum class ReadState : uint8_t { kWaiting, kEnd, kFull, kFailed };

// Appends what has arrived at `fd` to `text`, until that is longer than `limit`.
ReadState ReadSome(int fd, std::string& text, size_t limit) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init): filled by read.
  std::array<char, 16384> buffer;
  while (text.size() <= limit) {
    const ssize_t count = read(fd, buffer.data(), buffer.size());
    if (count > 0) {
      text.append(buffer.data(), static_cast<size_t>(count));
    } else if (count == 0) {
      return ReadState::kEnd;
    } else if (errno != EINTR) {
      return errno == EAGAIN ? ReadState::kWaiting : ReadState::kFailed;
    }
  }
  return ReadState::kFull;
}

}  // namespace

WaylandClipboard::WaylandClipboard(wl_display* display, const WaylandSeat& seat, TaskQueue& tasks)
    : display_(display),
      seat_(seat),
      tasks_(tasks),
      // The time too, as process ids repeat between sandboxes.
      own_type_stem_(std::string(kMarkPrefix) + std::to_string(getpid()) + "-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) {}

void WaylandClipboard::Bind(wl_registry* registry, uint32_t name, uint32_t version) {
  if (manager_) {
    return;
  }
  manager_.reset(static_cast<wl_data_device_manager*>(wl_registry_bind(
    registry, name, &wl_data_device_manager_interface, std::min(version, kDataDeviceVersion))));
  AddDevice();
}

void WaylandClipboard::BindPrimary(wl_registry* registry, uint32_t name) {
  if (primary_manager_) {
    return;
  }
  primary_manager_.reset(static_cast<zwp_primary_selection_device_manager_v1*>(
    wl_registry_bind(registry, name, &zwp_primary_selection_device_manager_v1_interface, 1)));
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
  static constexpr zwp_primary_selection_device_v1_listener kPrimaryListener = {
    .data_offer = &HandlePrimaryOffer,
    .selection = &HandlePrimarySelection,
  };
  if (seat_.proxy() == nullptr) {
    return;
  }
  if (!device_ && manager_) {
    device_.reset(wl_data_device_manager_get_data_device(manager_.get(), seat_.proxy()));
    if (device_) {
      wl_data_device_add_listener(device_.get(), &kListener, this);
    }
  }
  if (!primary_device_ && primary_manager_) {
    primary_device_.reset(
      zwp_primary_selection_device_manager_v1_get_device(primary_manager_.get(), seat_.proxy()));
    if (primary_device_) {
      zwp_primary_selection_device_v1_add_listener(primary_device_.get(), &kPrimaryListener, this);
    }
  }
}

void WaylandClipboard::RemoveDevice() {
  // What is being sent or received has its pipe, and goes on.
  copying_.reset();
  source_.reset();
  text_.reset();
  EndDrag();
  selection_.reset();
  incoming_.reset();
  device_.reset();
  primary_source_.reset();
  primary_text_.reset();
  primary_selection_.reset();
  primary_incoming_.reset();
  primary_device_.reset();
}

void WaylandClipboard::Copy(ClipboardKind kind, std::string text) {
  static constexpr wl_callback_listener kAnswerListener = {.done = &HandleCopyAnswered};
  static constexpr wl_data_source_listener kListener = {
    .target = &HandleTarget,
    .send = &HandleSend,
    .cancelled = &HandleCancelled,
    .dnd_drop_performed = &HandleDropPerformed,
    .dnd_finished = &HandleDndFinished,
    .action = &HandleSourceAction,
  };
  if (kind == ClipboardKind::kPrimary) {
    CopyPrimary(std::move(text));
    return;
  }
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
  own_type_ = own_type_stem_ + "-" + std::to_string(++copies_);
  wl_data_source_offer(source.get(), own_type_.c_str());
  wl_data_device_set_selection(device_.get(), source.get(), seat_.input_serial());
  copying_.reset(wl_display_sync(display_));
  if (copying_) {
    wl_callback_add_listener(copying_.get(), &kAnswerListener, this);
  }
  // The old source goes after the new one has taken its place.
  source_ = std::move(source);
  text_ = std::make_shared<const std::string>(std::move(text));
  not_owner_ = false;
}

void WaylandClipboard::CopyPrimary(std::string text) {
  static constexpr zwp_primary_selection_source_v1_listener kListener = {
    .send = &HandlePrimarySend,
    .cancelled = &HandlePrimaryCancelled,
  };
  if (!primary_device_) {
    return;
  }
  Proxy<zwp_primary_selection_source_v1> source(
    zwp_primary_selection_device_manager_v1_create_source(primary_manager_.get()));
  if (!source) {
    return;
  }
  zwp_primary_selection_source_v1_add_listener(source.get(), &kListener, this);
  for (const char* type : kTextTypes) {
    zwp_primary_selection_source_v1_offer(source.get(), type);
  }
  zwp_primary_selection_device_v1_set_selection(primary_device_.get(), source.get(),
                                                seat_.input_serial());
  primary_source_ = std::move(source);
  primary_text_ = std::make_shared<const std::string>(std::move(text));
}

void WaylandClipboard::Paste(ClipboardKind kind, WaylandWindow* window) {
  receive_.reset();
  if (kind == ClipboardKind::kPrimary) {
    // Also for the text of this client: a compositor whose user turned the middle button off
    // ignores the source without a word, so only the offer says whose text it is.
    if (primary_selection_ && primary_selection_->type < kTextTypes.size()) {
      PasteFrom(window, [this](int fd) {
        zwp_primary_selection_offer_v1_receive(primary_selection_->proxy.get(),
                                               kTextTypes[primary_selection_->type], fd);
      });
    }
    return;
  }
  // The own text does not come through a pipe, which would cut it. It is taken to be the selection
  // right from the copy on.
  if (source_ && (copying_ || !not_owner_)) {
    const uint64_t id = ++last_receive_;
    receive_.emplace(Receive{.window = window, .id = id, .fd = {}, .text = *text_});
    tasks_.Push([this, id] {
      if (receive_ && receive_->id == id) {
        Deliver();
      }
    });
  } else if (selection_ && selection_->type < kTextTypes.size()) {
    PasteFrom(window, [this](int fd) {
      wl_data_offer_receive(selection_->proxy.get(), kTextTypes[selection_->type], fd);
    });
  }
}

UniqueFd WaylandClipboard::OpenPipe(const std::function<void(int fd)>& receive) {
  // Only the end that is read here does not block: the other client expects an ordinary pipe.
  std::array<int, 2> ends = {-1, -1};
  if (pipe2(ends.data(), O_CLOEXEC) != 0) {
    return {};
  }
  UniqueFd read_end(ends[0]);
  const UniqueFd write_end(ends[1]);
  if (!SetNonBlocking(read_end.get())) {
    return {};
  }
  // libwayland sends a duplicate, so this end can close now.
  receive(write_end.get());
  return read_end;
}

void WaylandClipboard::PasteFrom(WaylandWindow* window,
                                 const std::function<void(int fd)>& receive) {
  if (UniqueFd fd = OpenPipe(receive); fd.get() >= 0) {
    receive_.emplace(
      Receive{.window = window, .id = ++last_receive_, .fd = std::move(fd), .text = {}});
  }
}

void WaylandClipboard::RemoveWindow(const WaylandWindow* window) {
  if (receive_ && receive_->window == window) {
    receive_.reset();
  }
  if (drag_ && drag_->window == window) {
    drag_->window = nullptr;
  }
  if (drop_ && drop_->window == window) {
    drop_.reset();
  }
}

void WaylandClipboard::AddPollFds(std::vector<pollfd>& fds) const {
  for (const Send& send : sends_) {
    fds.push_back({.fd = send.fd.get(), .events = POLLOUT, .revents = 0});
  }
  if (receive_ && receive_->fd.get() >= 0) {
    fds.push_back({.fd = receive_->fd.get(), .events = POLLIN, .revents = 0});
  }
  if (drop_) {
    fds.push_back({.fd = drop_->fd.get(), .events = POLLIN, .revents = 0});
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
  if (drop_ && ready(drop_->fd.get())) {
    ReadDrop();
  }
}

void WaylandClipboard::Read() {
  std::string& text = receive_->text;
  switch (ReadSome(receive_->fd.get(), text, kMaxPasteSize)) {
    case ReadState::kWaiting:
      return;
    case ReadState::kFailed:
      receive_.reset();
      return;
    case ReadState::kFull:
      text.resize(FloorCodePoint(text, kMaxPasteSize));
      break;
    case ReadState::kEnd:
      break;
  }
  Deliver();
}

void WaylandClipboard::ReadDrop() {
  const ReadState state = ReadSome(drop_->fd.get(), drop_->list, kMaxFilesSize);
  if (state == ReadState::kWaiting) {
    return;
  }
  // Taken first: the delegate may do anything.
  const Drop done = std::move(*drop_);
  drop_.reset();
  if (state != ReadState::kEnd) {
    return;
  }
  wl_data_offer* offer = done.offer->proxy.get();
  // An error without an action, which a compositor should not drop.
  if (wl_data_offer_get_version(offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION &&
      done.offer->action != WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE) {
    wl_data_offer_finish(offer);
  }
  const std::vector<std::string> paths = PathsOfUriList(done.list);
  WindowDelegate* delegate = done.window->input_delegate();
  if (!paths.empty() && delegate != nullptr) {
    delegate->OnFilesDropped(done.position, paths);
  }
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
  self->incoming_ = std::make_unique<DataOffer>();
  self->incoming_->proxy.reset(offer);
  self->incoming_->type = kTextTypes.size();
  wl_data_offer_add_listener(offer, &kListener, self->incoming_.get());
}

void WaylandClipboard::HandleOfferType(void* data, wl_data_offer* /*offer*/, const char* type) {
  auto* offer = static_cast<DataOffer*>(data);
  offer->type = BetterType(offer->type, type);
  if (std::string_view(type).starts_with(kMarkPrefix)) {
    offer->mark = type;
  }
  offer->files = offer->files || std::string_view(type) == kFilesType;
}

template <typename Known, typename T>
std::unique_ptr<Known> WaylandClipboard::TakeIncoming(std::unique_ptr<Known>& incoming,
                                                      const T* offer) {
  if (incoming && incoming->proxy.get() == offer) {
    return std::move(incoming);
  }
  return nullptr;
}

void WaylandClipboard::HandleSelection(void* data, wl_data_device* /*device*/,
                                       wl_data_offer* offer) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->selection_ = TakeIncoming(self->incoming_, offer);
  self->not_owner_ = !self->selection_ || self->selection_->mark != self->own_type_;
}

void WaylandClipboard::HandleCopyAnswered(void* data, wl_callback* /*callback*/,
                                          uint32_t /*serial*/) {
  static_cast<WaylandClipboard*>(data)->copying_.reset();
}

void WaylandClipboard::HandleEnter(void* data, wl_data_device* /*device*/, uint32_t serial,
                                   wl_surface* surface, wl_fixed_t x, wl_fixed_t y,
                                   wl_data_offer* offer) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->EndDrag();
  std::unique_ptr<DataOffer> dragged = TakeIncoming(self->incoming_, offer);
  WaylandWindow* window = dragged && dragged->files ? self->seat_.Find(surface) : nullptr;
  self->drag_.emplace(Drag{
    .offer = std::move(dragged), .window = window, .serial = serial, .position = ToPoint(x, y)});
  self->UpdateDrag();
}

void WaylandClipboard::HandleMotion(void* data, wl_data_device* /*device*/, uint32_t /*time*/,
                                    wl_fixed_t x, wl_fixed_t y) {
  auto* self = static_cast<WaylandClipboard*>(data);
  if (self->drag_) {
    self->drag_->position = ToPoint(x, y);
    self->UpdateDrag();
  }
}

void WaylandClipboard::UpdateDrag() {
  WindowDelegate* delegate = drag_->window != nullptr ? drag_->window->input_delegate() : nullptr;
  // None may also stand for a client that is too old to name any, which copies.
  const uint32_t actions = drag_->offer ? drag_->offer->source_actions : 0;
  const bool copies = actions == 0 || (actions & WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) != 0;
  const bool accepted =
    delegate != nullptr &&
    delegate->OnFilesOver(copies ? std::optional(drag_->position) : std::nullopt);
  if (accepted == drag_->accepted) {
    return;
  }
  drag_->accepted = accepted;
  wl_data_offer* offer = drag_->offer->proxy.get();
  wl_data_offer_accept(offer, drag_->serial, accepted ? kFilesType : nullptr);
  if (wl_data_offer_get_version(offer) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
    const uint32_t action =
      accepted ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
    wl_data_offer_set_actions(offer, action, action);
  }
}

void WaylandClipboard::EndDrag() {
  if (!drag_) {
    return;
  }
  const Drag ended = std::move(*drag_);
  drag_.reset();
  if (ended.window != nullptr && ended.window->input_delegate() != nullptr) {
    ended.window->input_delegate()->OnFilesOver(std::nullopt);
  }
}

void WaylandClipboard::HandleLeave(void* data, wl_data_device* /*device*/) {
  static_cast<WaylandClipboard*>(data)->EndDrag();
}

void WaylandClipboard::HandleDrop(void* data, wl_data_device* /*device*/) {
  auto* self = static_cast<WaylandClipboard*>(data);
  if (self->drag_ && self->drag_->accepted && self->drag_->window != nullptr) {
    wl_data_offer* offer = self->drag_->offer->proxy.get();
    UniqueFd fd = OpenPipe([offer](int end) { wl_data_offer_receive(offer, kFilesType, end); });
    if (fd.get() >= 0) {
      self->drop_.emplace(Drop{.offer = std::move(self->drag_->offer),
                               .window = self->drag_->window,
                               .position = self->drag_->position,
                               .fd = std::move(fd),
                               .list = {}});
    }
  }
  self->EndDrag();
}

void WaylandClipboard::HandleSend(void* data, wl_data_source* /*source*/, const char* /*type*/,
                                  int32_t fd) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->StartSend(fd, self->text_);
}

void WaylandClipboard::StartSend(int fd, std::shared_ptr<const std::string> text) {
  Send send = {.fd = UniqueFd(fd), .text = std::move(text)};
  // Every type offered is the same bytes.
  if (!SetNonBlocking(fd) || WriteSome(fd, *send.text, send.written)) {
    return;
  }
  if (sends_.size() == kMaxSends) {
    sends_.erase(sends_.begin());
  }
  sends_.push_back(std::move(send));
}

void WaylandClipboard::HandleCancelled(void* data, wl_data_source* /*source*/) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->source_.reset();
  self->text_.reset();
}

void WaylandClipboard::HandlePrimaryOffer(void* data, zwp_primary_selection_device_v1* /*device*/,
                                          zwp_primary_selection_offer_v1* offer) {
  static constexpr zwp_primary_selection_offer_v1_listener kListener = {.offer =
                                                                          &HandlePrimaryOfferType};
  auto* self = static_cast<WaylandClipboard*>(data);
  self->primary_incoming_ = std::make_unique<PrimaryOffer>(
    PrimaryOffer{.proxy = Proxy<zwp_primary_selection_offer_v1>(offer), .type = kTextTypes.size()});
  zwp_primary_selection_offer_v1_add_listener(offer, &kListener, self->primary_incoming_.get());
}

void WaylandClipboard::HandlePrimaryOfferType(void* data, zwp_primary_selection_offer_v1* /*offer*/,
                                              const char* type) {
  auto* offer = static_cast<PrimaryOffer*>(data);
  offer->type = BetterType(offer->type, type);
}

void WaylandClipboard::HandlePrimarySelection(void* data,
                                              zwp_primary_selection_device_v1* /*device*/,
                                              zwp_primary_selection_offer_v1* offer) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->primary_selection_ = TakeIncoming(self->primary_incoming_, offer);
}

void WaylandClipboard::HandlePrimarySend(void* data, zwp_primary_selection_source_v1* /*source*/,
                                         const char* /*type*/, int32_t fd) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->StartSend(fd, self->primary_text_);
}

void WaylandClipboard::HandlePrimaryCancelled(void* data,
                                              zwp_primary_selection_source_v1* /*source*/) {
  auto* self = static_cast<WaylandClipboard*>(data);
  self->primary_source_.reset();
  self->primary_text_.reset();
}

}  // namespace mimikit
