#include "platform/wayland/wayland_platform.hpp"

#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "mimikit/error.hpp"
#include "platform/linux/atspi_bridge.hpp"
#include "platform/linux/portal_file_chooser.hpp"
#include "platform/linux/portal_link.hpp"
#include "platform/linux/portal_request.hpp"
#include "platform/linux/portal_settings.hpp"
#include "platform/linux/session_bus.hpp"
#include "platform/platform.hpp"
#include "platform/unique_fd.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/task_queue.hpp"
#include "platform/wayland/wayland_activation.hpp"
#include "platform/wayland/wayland_clipboard.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "platform/wayland/wayland_window.hpp"
#include "text-input-unstable-v3-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-foreign-unstable-v2-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace mimikit {
namespace {

// The newest wl_compositor whose behaviour mimikit and the drivers of the GPU rely on.
constexpr uint32_t kCompositorVersion = 4;
// The first that says what the window manager can do. Version 3 can move a popup.
constexpr uint32_t kWmBaseVersion = 5;

// The timeout for poll that reaches `deadline`, or forever without one. Rounded up, or the last
// fraction of a millisecond would be spent spinning.
int PollTimeout(std::optional<WaylandSeat::Clock::time_point> deadline) {
  if (!deadline) {
    return -1;
  }
  const auto left =
    std::chrono::ceil<std::chrono::milliseconds>(*deadline - WaylandSeat::Clock::now());
  return static_cast<int>(std::clamp<int64_t>(left.count(), 0, std::numeric_limits<int>::max()));
}

// How long the first frame waits for the system's color scheme, so that it does not come out light
// and turn dark right after.
constexpr std::chrono::milliseconds kColorSchemeWait{100};

// The newest zwp_text_input_manager_v3 whose events are handled.
constexpr uint32_t kTextInputVersion = 2;

// The environment variable by which a program hands the one that it starts a token.
constexpr const char* kLaunchToken = "XDG_ACTIVATION_TOKEN";

// Describes why `display` stopped working. `system_error` is the errno of the failed call, for
// failures that libwayland does not record.
Error DisplayError(wl_display* display, int system_error) {
  const int error = wl_display_get_error(display);
  if (error == EPROTO) {
    const wl_interface* interface = nullptr;
    uint32_t id = 0;
    const uint32_t code = wl_display_get_protocol_error(display, &interface, &id);
    return {std::string("Wayland protocol error on ") +
            (interface != nullptr ? interface->name : "an unknown interface") + ", code " +
            std::to_string(code)};
  }
  return {"lost the connection to the Wayland compositor: " +
          std::system_category().message(error != 0 ? error : system_error)};
}

class WaylandPlatform final : public Platform {
 public:
  WaylandPlatform(Proxy<wl_display> display, std::unique_ptr<TaskQueue> tasks)
      : display_(std::move(display)),
        activation_(seat_),
        clipboard_(display_.get(), seat_, *tasks),
        tasks_(std::move(tasks)) {}

  // Binds the globals. Must succeed before any other call.
  std::expected<void, Error> Connect();

  std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const PlatformWindowOptions& options, WindowDelegate* delegate) override;
  std::expected<std::unique_ptr<PlatformWindow>, Error> CreatePopup(
    PlatformWindow& parent, const PopupOptions& options, WindowDelegate* delegate) override;
  void WatchSettings(std::function<void(const SystemSettings&)> handler) override;
  void ShowFileDialog(PlatformWindow* parent, const FileDialogOptions& options,
                      FileDialogDone done) override;
  void OpenUrl(PlatformWindow* parent, const std::string& url, OpenUrlDone done) override;
  void OpenFile(PlatformWindow* parent, UniqueFd file, OpenUrlDone done) override;
  std::expected<void, Error> Run() override;
  void* native_display() const override { return display_.get(); }
  void Quit() override { quit_ = true; }
  void Post(std::move_only_function<void()> task) override { tasks_->Push(std::move(task)); }
  void PostAt(WaylandSeat::Clock::time_point when, std::move_only_function<void()> task) override {
    timers_.emplace(when, std::move(task));
  }

 private:
  static void HandleGlobal(void* data, wl_registry* registry, uint32_t name, const char* interface,
                           uint32_t version);
  static void HandleGlobalRemove(void* data, wl_registry* registry, uint32_t name);
  static void HandlePing(void* /*data*/, xdg_wm_base* wm_base, uint32_t serial) {
    xdg_wm_base_pong(wm_base, serial);
  }

  struct SeatGlobal {
    uint32_t name = 0;
    uint32_t version = 0;
  };

  // Makes a request for the window that the portal knows by this name, with the token for the app
  // that it starts. Each is empty for none.
  using MakeRequest = std::move_only_function<std::unique_ptr<PortalRequest>(
    const std::string& parent, const std::string& token)>;

  // What the portal was asked or is about to be, such as a file dialog.
  struct Asked {
    static void HandleHandle(void* data, zxdg_exported_v2* exported, const char* handle);
    // Makes the request once nothing is waited for any more.
    void Advance();

    MakeRequest make;
    std::optional<std::string> parent_name{};  // Empty while the compositor has not told it.
    std::optional<std::string> token{};        // Likewise.
    std::unique_ptr<ActivationRequest> token_request{};
    Proxy<zxdg_exported_v2> parent;            // Names the parent as long as it exists.
    std::unique_ptr<PortalRequest> request{};  // Null until it is made.
  };

  // Makes the request, once `parent`, which may be null, has a name, and for a request that
  // `starts_app` there is a token.
  void AskPortal(PlatformWindow* parent, bool starts_app, MakeRequest make);

  WindowGlobals window_globals();

  // Takes the first seat that is announced, unless one is in use. Only once the events at hand are
  // dispatched, as a later one of them may remove that seat.
  void BindSeat();

  // Runs the waiting tasks, then sleeps until there are events or more tasks, a clipboard transfer
  // can go on, a key repeats, a timer is due or a bus has something to do.
  std::expected<void, Error> Iterate();

  // Runs the tasks of `PostAt` whose time has come, but not those that they add.
  void RunTimers();

  // Handles what came for the requests in `asked_`, whose descriptors are the first of `fds`, and
  // ends those that are finished.
  void UpdateRequests(std::span<const pollfd> fds);

  // Tells the handler of `WatchSettings` what is new, then lets the windows draw.
  void UpdateSettings();

  // Destroyed bottom up: waiting tasks may own a PlatformWindow, which need the globals and the
  // connection.
  Proxy<wl_display> display_;
  Proxy<wl_registry> registry_;
  Proxy<wl_compositor> compositor_;
  Proxy<xdg_wm_base> wm_base_;
  Proxy<wp_viewporter> viewporter_;
  Proxy<wp_fractional_scale_manager_v1> fractional_scale_manager_;
  Proxy<zxdg_decoration_manager_v1> decoration_manager_;
  Proxy<zxdg_exporter_v2> exporter_;
  Proxy<wp_cursor_shape_manager_v1> cursor_shape_manager_;
  Proxy<zwp_text_input_manager_v3> text_input_manager_;
  // The wl_seat globals there are, in the order announced. `seat_` has the first.
  std::vector<SeatGlobal> seats_;
  WaylandSeat seat_;
  WaylandActivation activation_;  // Before `tasks_`, whose windows use it.
  std::string launch_token_;      // Of the start of the app, until the first window has it.
  AtspiBridge accessibility_;     // Before `tasks_`, whose windows leave it.
  WaylandClipboard clipboard_;    // Before `tasks_`, whose windows cancel their pastes.
  ConfigureGate gate_;            // Before `tasks_`, whose windows leave it.
  std::unique_ptr<TaskQueue> tasks_;
  // The tasks of `PostAt`, those for the same time in the order they were added.
  std::multimap<WaylandSeat::Clock::time_point, std::move_only_function<void()>> timers_;
  std::unique_ptr<PortalSettings> portal_;               // Null without a session bus.
  std::function<void(const SystemSettings&)> settings_;  // Empty until `WatchSettings`.
  std::optional<SystemSettings> told_settings_;          // What `settings_` was last told.
  // For the first answer, from the first turn of the event loop on, as only that reads answers.
  std::optional<WaylandSeat::Clock::time_point> scheme_deadline_;
  // In the order they were asked for. By pointer, as the compositor calls them.
  std::vector<std::unique_ptr<Asked>> asked_;
  std::vector<pollfd> fds_;  // Of the latest poll; kept to reuse its memory.
  bool quit_ = false;
};

template <class T>
void Bind(Proxy<T>& global, wl_registry* registry, uint32_t name, const wl_interface& interface,
          uint32_t version) {
  if (!global) {
    global.reset(static_cast<T*>(wl_registry_bind(registry, name, &interface, version)));
  }
}

void WaylandPlatform::HandleGlobal(void* data, wl_registry* registry, uint32_t name,
                                   const char* interface, uint32_t version) {
  auto* platform = static_cast<WaylandPlatform*>(data);
  const std::string_view offered = interface;
  if (offered == wl_compositor_interface.name) {
    Bind(platform->compositor_, registry, name, wl_compositor_interface,
         std::min(version, kCompositorVersion));
  } else if (offered == xdg_wm_base_interface.name) {
    static constexpr xdg_wm_base_listener kListener = {.ping = &HandlePing};
    const bool first = !platform->wm_base_;
    Bind(platform->wm_base_, registry, name, xdg_wm_base_interface,
         std::min(version, kWmBaseVersion));
    if (first && platform->wm_base_) {
      xdg_wm_base_add_listener(platform->wm_base_.get(), &kListener, platform);
    }
  } else if (offered == wp_viewporter_interface.name) {
    Bind(platform->viewporter_, registry, name, wp_viewporter_interface, 1);
  } else if (offered == wp_fractional_scale_manager_v1_interface.name) {
    Bind(platform->fractional_scale_manager_, registry, name,
         wp_fractional_scale_manager_v1_interface, 1);
  } else if (offered == zxdg_decoration_manager_v1_interface.name) {
    Bind(platform->decoration_manager_, registry, name, zxdg_decoration_manager_v1_interface, 1);
  } else if (offered == zxdg_exporter_v2_interface.name) {
    Bind(platform->exporter_, registry, name, zxdg_exporter_v2_interface, 1);
  } else if (offered == xdg_activation_v1_interface.name) {
    platform->activation_.Bind(registry, name);
  } else if (offered == wp_cursor_shape_manager_v1_interface.name) {
    Bind(platform->cursor_shape_manager_, registry, name, wp_cursor_shape_manager_v1_interface, 1);
    platform->seat_.set_cursor_shape_manager(platform->cursor_shape_manager_.get());
  } else if (offered == zwp_text_input_manager_v3_interface.name) {
    if (!platform->text_input_manager_) {
      Bind(platform->text_input_manager_, registry, name, zwp_text_input_manager_v3_interface,
           std::min(version, kTextInputVersion));
      platform->seat_.set_text_input_manager(platform->text_input_manager_.get());
    }
  } else if (offered == wl_seat_interface.name) {
    platform->seats_.push_back({.name = name, .version = version});
  } else if (offered == wl_data_device_manager_interface.name) {
    platform->clipboard_.Bind(registry, name, version);
  } else if (offered == zwp_primary_selection_device_manager_v1_interface.name) {
    platform->clipboard_.BindPrimary(registry, name);
  }
}

void WaylandPlatform::HandleGlobalRemove(void* data, wl_registry* /*registry*/, uint32_t name) {
  auto* platform = static_cast<WaylandPlatform*>(data);
  std::vector<SeatGlobal>& seats = platform->seats_;
  const auto gone = std::ranges::find(seats, name, &SeatGlobal::name);
  if (gone == seats.end()) {
    return;
  }
  const bool in_use = gone == seats.begin() && platform->seat_.proxy() != nullptr;
  seats.erase(gone);
  if (in_use) {
    // The clipboard first, so that nothing the app does in response goes to the seat.
    platform->clipboard_.RemoveDevice();
    platform->seat_.Unbind();
  }
}

void WaylandPlatform::BindSeat() {
  if (seat_.proxy() == nullptr && !seats_.empty()) {
    seat_.Bind(registry_.get(), seats_.front().name, seats_.front().version);
    clipboard_.AddDevice();
  }
}

std::expected<void, Error> WaylandPlatform::Connect() {
  static constexpr wl_registry_listener kListener = {.global = &HandleGlobal,
                                                     .global_remove = &HandleGlobalRemove};
  registry_.reset(wl_display_get_registry(display_.get()));
  if (!registry_) {
    return std::unexpected(DisplayError(display_.get(), errno));
  }
  wl_registry_add_listener(registry_.get(), &kListener, this);
  if (wl_display_roundtrip(display_.get()) < 0) {
    return std::unexpected(DisplayError(display_.get(), errno));
  }
  if (!compositor_) {
    return std::unexpected(Error{"the Wayland compositor has no wl_compositor"});
  }
  if (!wm_base_) {
    return std::unexpected(Error{"the Wayland compositor has no xdg_wm_base"});
  }
  BindSeat();
  if (const char* token = std::getenv(kLaunchToken)) {
    launch_token_ = token;
    unsetenv(kLaunchToken);  // Not for the programs that this one starts.
  }
  return {};
}

std::expected<std::unique_ptr<PlatformWindow>, Error> WaylandPlatform::CreateWindow(
  const PlatformWindowOptions& options, WindowDelegate* delegate) {
  accessibility_.set_app_name(options.app_id);
  auto window = WaylandWindow::Create(window_globals(), options, delegate);
  if (window && !launch_token_.empty()) {
    (*window)->Activate(std::exchange(launch_token_, {}));
  }
  return window;
}

std::expected<std::unique_ptr<PlatformWindow>, Error> WaylandPlatform::CreatePopup(
  PlatformWindow& parent, const PopupOptions& options, WindowDelegate* delegate) {
  // Every window of this platform is one of its own.
  return WaylandWindow::CreatePopup(window_globals(), static_cast<WaylandWindow&>(parent), options,
                                    delegate);
}

WindowGlobals WaylandPlatform::window_globals() {
  return {.display = display_.get(),
          .compositor = compositor_.get(),
          .wm_base = wm_base_.get(),
          .viewporter = viewporter_.get(),
          .fractional_scale_manager = fractional_scale_manager_.get(),
          .decoration_manager = decoration_manager_.get(),
          .seat = &seat_,
          .clipboard = &clipboard_,
          .accessibility = &accessibility_,
          .activation = &activation_,
          .gate = &gate_};
}

void WaylandPlatform::WatchSettings(std::function<void(const SystemSettings&)> handler) {
  settings_ = std::move(handler);
  portal_ = PortalSettings::Open();
  gate_.closed = portal_ != nullptr;
}

void WaylandPlatform::UpdateSettings() {
  if (!settings_) {
    return;
  }
  // Only the colors are waited for: nothing moves before the first frame.
  std::optional<bool> dark = portal_ ? portal_->dark() : std::nullopt;
  if (!dark && (told_settings_ || WaylandSeat::Clock::now() >= *scheme_deadline_)) {
    dark = false;
  }
  if (dark) {
    const SystemSettings settings{.dark = *dark,
                                  .reduced_motion = portal_ && portal_->reduced_motion()};
    if (settings != told_settings_) {
      told_settings_ = settings;
      settings_(settings);
      seat_.text_input().Flush();
    }
  }
  if (told_settings_ && gate_.closed) {
    gate_.Open();
    seat_.text_input().Flush();
  }
}

void WaylandPlatform::Asked::HandleHandle(void* data, zxdg_exported_v2* /*exported*/,
                                          const char* handle) {
  auto* asked = static_cast<Asked*>(data);
  asked->parent_name = std::string("wayland:") + handle;
  asked->Advance();
}

void WaylandPlatform::Asked::Advance() {
  if (parent_name && token && !request) {
    request = make(*parent_name, *token);
  }
}

void WaylandPlatform::AskPortal(PlatformWindow* parent, bool starts_app, MakeRequest make) {
  static constexpr zxdg_exported_v2_listener kListener = {.handle = &Asked::HandleHandle};
  auto asked = std::make_unique<Asked>(std::move(make));
  if (parent != nullptr && exporter_) {
    asked->parent.reset(zxdg_exporter_v2_export_toplevel(
      exporter_.get(), static_cast<wl_surface*>(parent->native_surface().surface)));
  }
  if (asked->parent) {
    zxdg_exported_v2_add_listener(asked->parent.get(), &kListener, asked.get());
  } else {
    asked->parent_name.emplace();
  }
  if (starts_app) {
    asked->token_request = activation_.Request([waiting = asked.get()](const std::string& token) {
      waiting->token = token;
      waiting->Advance();
    });
  }
  if (!asked->token_request) {
    asked->token.emplace();
  }
  asked->Advance();
  asked_.push_back(std::move(asked));
}

void WaylandPlatform::ShowFileDialog(PlatformWindow* parent, const FileDialogOptions& options,
                                     FileDialogDone done) {
  AskPortal(parent, false,
            [options, done = std::move(done)](const std::string& name,
                                              const std::string& /*token*/) mutable {
              return std::make_unique<PortalFileChooser>(options, name, std::move(done));
            });
}

void WaylandPlatform::OpenUrl(PlatformWindow* parent, const std::string& url, OpenUrlDone done) {
  AskPortal(
    parent, true,
    [url, done = std::move(done)](const std::string& name, const std::string& token) mutable {
      return std::make_unique<PortalLink>(url, name, token, std::move(done));
    });
}

void WaylandPlatform::OpenFile(PlatformWindow* parent, UniqueFd file, OpenUrlDone done) {
  AskPortal(parent, true,
            [file = std::move(file), done = std::move(done)](const std::string& name,
                                                             const std::string& token) mutable {
              return std::make_unique<PortalLink>(file, name, token, std::move(done));
            });
}

void WaylandPlatform::UpdateRequests(std::span<const pollfd> fds) {
  // Others may have been added since the poll.
  for (size_t i = 0; i < fds.size(); ++i) {
    if (PortalRequest* request = asked_[i]->request.get()) {
      ProcessIfDue(*request, fds[i]);
    }
  }
  // Taken out first, as Tell may ask for another one.
  const auto finished = std::ranges::stable_partition(
    asked_, [](const auto& asked) { return !asked->request || !asked->request->finished(); });
  std::vector<std::unique_ptr<Asked>> told(std::move_iterator(finished.begin()),
                                           std::move_iterator(finished.end()));
  asked_.erase(finished.begin(), finished.end());
  for (const auto& asked : told) {
    asked->request->Tell();
    seat_.text_input().Flush();
  }
}

void WaylandPlatform::RunTimers() {
  if (timers_.empty()) {
    return;
  }
  const auto now = WaylandSeat::Clock::now();
  std::vector<std::move_only_function<void()>> due;
  while (!timers_.empty() && timers_.begin()->first <= now) {
    due.push_back(std::move(timers_.extract(timers_.begin()).mapped()));
  }
  for (auto& task : due) {
    task();
    seat_.text_input().Flush();
  }
}

std::expected<void, Error> WaylandPlatform::Run() {
  while (!quit_) {
    if (auto result = Iterate(); !result) {
      return result;
    }
  }
  quit_ = false;
  // Sends what the last dispatch requested. A failure shows up in the next `Run`.
  wl_display_flush(display_.get());
  return {};
}

std::expected<void, Error> WaylandPlatform::Iterate() {
  wl_display* display = display_.get();
  for (auto& task : tasks_->TakeAll()) {
    task();
    // What a task owns goes in the order posted too: a popup before its parent.
    task = nullptr;
    // Effects may change a text field in a task too.
    seat_.text_input().Flush();
  }
  if (quit_) {
    return {};
  }

  // Before this thread may read, as the render thread would wait for that.
  accessibility_.Flush();

  // The driver of the GPU reads the same connection on the render thread, so reading takes the
  // prepare/read protocol, which only starts once this thread's queue is empty.
  while (wl_display_prepare_read(display) != 0) {
    if (wl_display_dispatch_pending(display) < 0) {
      return std::unexpected(DisplayError(display, errno));
    }
    accessibility_.Flush();
  }
  // All that was read is dispatched, also what came since the last turn.
  BindSeat();
  if (quit_) {
    wl_display_cancel_read(display);
    return {};
  }

  int16_t display_events = POLLIN;
  if (wl_display_flush(display) < 0) {
    if (errno == EAGAIN) {
      display_events |= POLLOUT;
    } else if (errno != EPIPE) {  // After EPIPE, reading still yields the compositor's error.
      const int error = errno;
      wl_display_cancel_read(display);
      return std::unexpected(DisplayError(display, error));
    }
  }

  fds_.clear();
  fds_.push_back({.fd = wl_display_get_fd(display), .events = display_events, .revents = 0});
  fds_.push_back({.fd = tasks_->fd(), .events = POLLIN, .revents = 0});
  fds_.push_back(portal_ ? portal_->poll_fd() : kNothingToPoll);
  fds_.append_range(accessibility_.poll_fds());
  const size_t first_asked = fds_.size();
  const size_t asked_count = asked_.size();
  for (const auto& asked : asked_) {
    fds_.push_back(asked->request ? asked->request->poll_fd() : kNothingToPoll);
  }
  clipboard_.AddPollFds(fds_);
  std::optional<WaylandSeat::Clock::time_point> deadline = seat_.next_repeat();
  if (!timers_.empty()) {
    deadline = Earlier(deadline, timers_.begin()->first);
  }
  deadline = Earlier(deadline, accessibility_.deadline());
  if (portal_) {
    deadline = Earlier(deadline, portal_->deadline());
  }
  for (const auto& asked : asked_) {
    if (asked->request) {
      deadline = Earlier(deadline, asked->request->deadline());
    }
  }
  if (settings_ && !told_settings_) {
    if (!scheme_deadline_) {
      // Without a bus there is nothing to wait for.
      scheme_deadline_ =
        WaylandSeat::Clock::now() + (portal_ ? kColorSchemeWait : decltype(kColorSchemeWait){});
    }
    deadline = Earlier(deadline, scheme_deadline_);
  }
  if (poll(fds_.data(), fds_.size(), PollTimeout(deadline)) < 0) {
    const int error = errno;
    wl_display_cancel_read(display);
    if (error == EINTR) {
      return {};
    }
    return std::unexpected(Error{"cannot poll: " + std::system_category().message(error)});
  }

  if ((fds_[0].revents & (POLLIN | POLLERR | POLLHUP)) == 0) {
    wl_display_cancel_read(display);
  } else if (wl_display_read_events(display) < 0) {
    return std::unexpected(DisplayError(display, errno));
  }
  if (wl_display_dispatch_pending(display) < 0) {
    return std::unexpected(DisplayError(display, errno));
  }
  clipboard_.HandlePoll(std::span(fds_).subspan(first_asked + asked_count));
  // What was pasted has changed the text field.
  seat_.text_input().Flush();
  if (portal_) {
    ProcessIfDue(*portal_, fds_[2]);
  }
  UpdateSettings();
  UpdateRequests(std::span(fds_).subspan(first_asked, asked_count));
  accessibility_.HandlePoll(std::span(fds_).subspan(3, 2));
  // What was asked for may have changed the text field.
  seat_.text_input().Flush();
  // After the events, so that a release which has arrived stops the repetition first.
  seat_.Repeat(WaylandSeat::Clock::now());
  RunTimers();
  return {};
}

}  // namespace

std::expected<std::unique_ptr<Platform>, Error> CreateWaylandPlatform() {
  Proxy<wl_display> display(wl_display_connect(nullptr));
  if (!display) {
    return std::unexpected(
      Error{"cannot connect to the Wayland display: " + std::system_category().message(errno)});
  }
  auto tasks = TaskQueue::Create();
  if (!tasks) {
    return std::unexpected(std::move(tasks).error());
  }
  auto platform = std::make_unique<WaylandPlatform>(std::move(display), std::move(*tasks));
  if (auto connected = platform->Connect(); !connected) {
    return std::unexpected(std::move(connected).error());
  }
  return platform;
}

}  // namespace mimikit
