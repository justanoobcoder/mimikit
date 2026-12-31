#include "testing/test_platform.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>

namespace mimikit::testing {
namespace {

constexpr Size kScreen = {.width = 1920, .height = 1080};

}  // namespace

TestSurface::TestSurface(TestPlatform& platform, uint64_t id, uint64_t parent, std::string title,
                         Size size, const WindowLimits& limits, WindowDelegate* delegate)
    : platform_(platform),
      id_(id),
      parent_(parent),
      title_(std::move(title)),
      size_(size),
      limits_(limits),
      delegate_(delegate) {}

void TestSurface::Configure() {
  configured_ = true;
  if (parent_ == 0) {
    delegate_->OnFullscreen(fullscreen_);
    if (maximized_ || !fullscreen_) {
      delegate_->OnMaximized(maximized_);
    }
  }
  const bool active = platform_.active() == (parent_ != 0 ? parent_ : id_);
  delegate_->OnConfigure(
    {.size = size_,
     .pixel_size = {.width = static_cast<uint32_t>(std::lround(std::max(size_.width, 1.0F))),
                    .height = static_cast<uint32_t>(std::lround(std::max(size_.height, 1.0F)))},
     .frame = {.active = active, .maximized = maximized_}});
}

Size TestSurface::Fit(Size size) const {
  return limits_.fixed ? limits_.min_size
                       : Size{.width = std::max(size.width, limits_.min_size.width),
                              .height = std::max(size.height, limits_.min_size.height)};
}

void TestSurface::Resize(Size size) {
  if (fills_screen()) {
    former_size_ = size;
    return;
  }
  size_ = Fit(size);
  Configure();
}

void TestSurface::SetFullscreen(bool fullscreen) { SetState(fullscreen_, fullscreen); }

void TestSurface::SetMaximized(bool maximized) { SetState(maximized_, maximized); }

void TestSurface::SetState(bool& state, bool value) {
  const bool filled = fills_screen();
  if (std::exchange(state, value) == value) {
    return;
  }
  if (!filled) {
    former_size_ = std::exchange(size_, kScreen);
  } else if (!fills_screen()) {
    size_ = Fit(former_size_);
  }
  // In a task, as this may come from an effect.
  platform_.Post([&platform = platform_, id = id_] {
    if (TestSurface* const surface = platform.Find(id)) {
      surface->Configure();
    }
  });
}

void TestSurface::DetachDelegate() {
  delegate_ = nullptr;
  platform_.Remove(*this);
}

void TestSurface::SetLimits(const WindowLimits& limits) {
  limits_ = limits;
  if (configured_ && !fills_screen() && Fit(size_) != size_) {
    Resize(size_);
  }
}

void TestSurface::Activate(std::string /*token*/) { platform_.SetActive(id_); }

bool TestSurface::Reposition(const Rect& /*anchor*/) {
  platform_.Post([&platform = platform_, id = id_] {
    if (TestSurface* const surface = platform.Find(id)) {
      surface->Configure();
    }
  });
  return true;
}

void TestSurface::SetClipboard(ClipboardKind kind, std::string text) {
  platform_.clipboards[kind] = std::move(text);
}

void TestSurface::RequestPaste(ClipboardKind kind) {
  platform_.Post([&platform = platform_, id = id_, text = platform_.clipboards[kind]] {
    TestSurface* const surface = platform.Find(id);
    if (surface != nullptr && !text.empty()) {
      surface->delegate().OnPaste(text);
    }
  });
}

std::move_only_function<void()> TestSurface::PrepareCommit() {
  frame_waits_ = true;
  return [] {};
}

size_t TestPlatform::RunTasks(size_t most) {
  size_t ran = 0;
  while (ran < most) {
    size_t waiting = 0;
    {
      const std::scoped_lock lock(mutex_);
      waiting = tasks_.size();
    }
    const size_t before = ran;
    for (; waiting > 0 && ran < most; --waiting, ++ran) {
      std::move_only_function<void()> task;
      {
        const std::scoped_lock lock(mutex_);
        if (tasks_.empty()) {
          break;  // A task has run them, which it must not, by settling or running the app.
        }
        task = std::move(tasks_.front());
        tasks_.pop_front();
      }
      task();
    }
    // Those that are added meanwhile come after the ones for the same time.
    auto due = std::distance(timers_.begin(), timers_.upper_bound(now_));
    for (; due > 0 && ran < most && !timers_.empty() && timers_.begin()->first <= now_;
         --due, ++ran) {
      std::move_only_function<void()> task = std::move(timers_.extract(timers_.begin()).mapped());
      task();
    }
    if (ran == before) {
      break;
    }
  }
  return ran;
}

bool TestPlatform::HasTasks() {
  const std::scoped_lock lock(mutex_);
  return !tasks_.empty();
}

void TestPlatform::WaitForTask(std::chrono::milliseconds time) {
  std::unique_lock lock(mutex_);
  posted_.wait_for(lock, time, [this] { return !tasks_.empty(); });
}

bool TestPlatform::ShowFrames(int most) {
  bool shown = false;
  // By id, as painting may close or open one.
  std::vector<uint64_t> ids;
  ids.reserve(surfaces_.size());
  for (const TestSurface* surface : surfaces_) {
    ids.push_back(surface->id());
  }
  for (const uint64_t id : ids) {
    TestSurface* const surface = Find(id);
    if (surface != nullptr && surface->frame_waits_ && surface->frames_ < most) {
      ++surface->frames_;
      surface->frame_waits_ = false;
      surface->delegate().OnFrameDone();
      shown = true;
    }
  }
  return shown;
}

void TestPlatform::StartFrames() {
  for (TestSurface* surface : surfaces_) {
    surface->frames_ = 0;
  }
}

bool TestPlatform::FrameWaits() const {
  return std::ranges::any_of(surfaces_, &TestSurface::frame_waits_);
}

std::optional<TestPlatform::TimePoint> TestPlatform::NextTimer() const {
  return timers_.empty() ? std::nullopt : std::optional(timers_.begin()->first);
}

TestSurface* TestPlatform::Find(uint64_t id) const {
  const auto it = std::ranges::find(surfaces_, id, &TestSurface::id);
  return it != surfaces_.end() ? *it : nullptr;
}

TestSurface* TestPlatform::PopupOf(uint64_t id) const {
  const auto it = std::ranges::find_if(surfaces_, [id](const TestSurface* surface) {
    return surface->parent() == id && surface->parent() != 0;
  });
  return it != surfaces_.end() ? *it : nullptr;
}

void TestPlatform::SetActive(uint64_t id) {
  const uint64_t before = std::exchange(active_, id);
  if (before == id) {
    return;
  }
  if (id != 0) {
    std::erase(used_, id);
    used_.push_back(id);
  }
  // In a task, as this may come from a handler.
  Post([this, before, id] {
    for (const uint64_t changed : {before, id}) {
      TestSurface* const surface = Find(changed);
      if (surface != nullptr && surface->configured_) {
        surface->Configure();
      }
    }
    UpdateFocus();
  });
}

void TestPlatform::UpdateFocus() {
  TestSurface* target = PopupOf(active_);
  if (target == nullptr || !target->configured_) {
    target = Find(active_);
  }
  const uint64_t next = target != nullptr && target->configured_ ? target->id() : 0;
  const uint64_t before = std::exchange(focused_, next);
  if (before == next) {
    return;
  }
  if (const TestSurface* const surface = Find(before)) {
    surface->delegate().OnFocusChange(false);
  }
  if (const TestSurface* const surface = Find(next)) {
    surface->delegate().OnFocusChange(true);
  }
}

void TestPlatform::MovePointer(TestSurface& surface, Point point, const KeyModifiers& modifiers) {
  const uint64_t before = std::exchange(under_pointer_, surface.id());
  pointer_ = point;
  if (const TestSurface* const left = Find(before); left != nullptr && left != &surface) {
    left->delegate().OnPointer({.action = PointerAction::kLeave});
  }
  surface.delegate().OnPointer(
    {.action = PointerAction::kMove, .position = point, .modifiers = modifiers});
}

void TestPlatform::LeavePointer() {
  if (const TestSurface* const left = Find(std::exchange(under_pointer_, 0))) {
    left->delegate().OnPointer({.action = PointerAction::kLeave});
  }
}

void TestPlatform::SetSettings(const SystemSettings& settings) {
  settings_ = settings;
  if (on_settings_) {
    on_settings_(settings);
  }
}

std::unique_ptr<PlatformWindow> TestPlatform::Add(std::unique_ptr<TestSurface> surface) {
  surfaces_.push_back(surface.get());
  Post([this, id = surface->id()] {
    TestSurface* const added = Find(id);
    if (added == nullptr) {
      return;
    }
    if (added->parent() == 0) {
      SetActive(id);  // Tells the one before it.
    }
    added->Configure();
    UpdateFocus();
  });
  return surface;
}

void TestPlatform::Remove(const TestSurface& surface) {
  std::erase(surfaces_, &surface);
  std::erase(used_, surface.id());
  if (active_ == surface.id()) {
    SetActive(used_.empty() ? 0 : used_.back());  // The one that was used before.
  }
  Post([this] { UpdateFocus(); });
}

std::expected<std::unique_ptr<PlatformWindow>, Error> TestPlatform::CreateWindow(
  const PlatformWindowOptions& options, WindowDelegate* delegate) {
  auto window = Add(std::make_unique<TestSurface>(*this, ++last_id_, 0, options.title, options.size,
                                                  options.limits, delegate));
  if (options.fullscreen) {
    window->SetFullscreen(true);
  }
  if (options.maximized) {
    window->SetMaximized(true);
  }
  return window;
}

std::expected<std::unique_ptr<PlatformWindow>, Error> TestPlatform::CreatePopup(
  PlatformWindow& parent, const PopupOptions& options, WindowDelegate* delegate) {
  // All windows of this platform are of this class.
  const uint64_t id = static_cast<TestSurface&>(parent).id();
  return Add(std::make_unique<TestSurface>(*this, ++last_id_, id, "", options.size, WindowLimits{},
                                           delegate));
}

void TestPlatform::WatchSettings(std::function<void(const SystemSettings&)> handler) {
  on_settings_ = std::move(handler);
}

void TestPlatform::ShowFileDialog(PlatformWindow* /*parent*/, const FileDialogOptions& options,
                                  FileDialogDone done) {
  file_dialogs.push_back({.options = options, .done = std::move(done)});
}

void TestPlatform::OpenUrl(PlatformWindow* /*parent*/, const std::string& url, OpenUrlDone done) {
  opened.push_back(url);
  Post([done = std::move(done)] mutable { done({}); });
}

void TestPlatform::OpenFile(PlatformWindow* /*parent*/, UniqueFd file, OpenUrlDone done) {
  std::error_code error;
  opened.push_back(
    std::filesystem::read_symlink("/proc/self/fd/" + std::to_string(file.get()), error).string());
  Post([done = std::move(done)] mutable { done({}); });
}

std::expected<void, Error> TestPlatform::Run() {
  RunTasks(SIZE_MAX);
  return {};
}

void TestPlatform::Post(std::move_only_function<void()> task) {
  const std::scoped_lock lock(mutex_);
  tasks_.push_back(std::move(task));
  posted_.notify_one();
}

void TestPlatform::PostAt(TimePoint when, std::move_only_function<void()> task) {
  timers_.emplace(when, std::move(task));
}

}  // namespace mimikit::testing
