#include "mimikit/testing.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "core/input.hpp"
#include "testing/harness.hpp"

namespace mimikit::testing {
namespace {

// The keys that type no character, by their names in a Shortcut.
constexpr std::pair<std::string_view, Key> kNamedKeys[] = {
  {"Enter", Key::kEnter},       {"Escape", Key::kEscape},
  {"Tab", Key::kTab},           {"Backspace", Key::kBackspace},
  {"Delete", Key::kDelete},     {"Home", Key::kHome},
  {"End", Key::kEnd},           {"PageUp", Key::kPageUp},
  {"PageDown", Key::kPageDown}, {"Left", Key::kLeft},
  {"Right", Key::kRight},       {"Up", Key::kUp},
  {"Down", Key::kDown},         {"Menu", Key::kMenu},
};

// Returns the length of the character that `text` starts with.
size_t CharacterLength(std::string_view text) {
  size_t length = 1;
  while (length < text.size() && (static_cast<uint8_t>(text[length]) & 0xC0) == 0x80) {
    ++length;
  }
  return length;
}

bool IsFunctionKey(std::string_view key) {
  return key.size() >= 2 && key.size() <= 3 && key[0] == 'F' &&
         std::ranges::all_of(key.substr(1), [](char c) { return c >= '0' && c <= '9'; });
}

// Returns the press of the key that `keys` names, or nothing if there is no such key.
std::optional<KeyEvent> KeyPress(const Shortcut& keys) {
  KeyEvent event{
    .modifiers = {
      .shift = keys.shift, .control = keys.control, .alt = keys.alt, .super = keys.super}};
  const auto* const named =
    std::ranges::find(kNamedKeys, keys.key, &std::pair<std::string_view, Key>::first);
  if (named != std::ranges::end(kNamedKeys)) {
    event.key = named->second;
    return event;
  }
  if (IsFunctionKey(keys.key)) {
    event.key = keys.key == "F10" ? Key::kF10 : Key::kUnknown;
    event.symbol = keys.key;
    return event;
  }
  if (keys.key.empty() || CharacterLength(keys.key) != keys.key.size()) {
    return std::nullopt;
  }
  constexpr std::pair<char, Key> kCharacters[] = {
    {' ', Key::kSpace}, {'a', Key::kA}, {'c', Key::kC}, {'v', Key::kV},
    {'x', Key::kX},     {'y', Key::kY}, {'z', Key::kZ}};
  std::string typed = keys.key;
  event.symbol = keys.key;
  if (const char letter = keys.key[0]; keys.key.size() == 1) {
    if (letter >= 'A' && letter <= 'Z') {
      event.modifiers.shift = true;
      event.symbol = {static_cast<char>(letter - 'A' + 'a')};
    } else if (letter >= 'a' && letter <= 'z' && keys.shift) {
      typed = {static_cast<char>(letter - 'a' + 'A')};
    }
    const auto* const known =
      std::ranges::find(kCharacters, event.symbol[0], &std::pair<char, Key>::first);
    if (known != std::ranges::end(kCharacters)) {
      event.key = known->second;
    }
  }
  if (!HasCommandModifier(event.modifiers)) {
    event.text = std::move(typed);
  }
  return event;
}

PointerButton ButtonOf(MouseButton button) {
  switch (button) {
    case MouseButton::kLeft:
      return PointerButton::kPrimary;
    case MouseButton::kRight:
      return PointerButton::kSecondary;
    case MouseButton::kMiddle:
      return PointerButton::kMiddle;
  }
  return PointerButton::kNone;
}

}  // namespace

bool TestWindow::is_open() const { return harness_->platform().Find(id_) != nullptr; }

std::string TestWindow::title() const {
  const TestSurface* const surface = harness_->platform().Find(id_);
  return surface != nullptr ? surface->title() : "";
}

bool TestWindow::active() const { return is_open() && harness_->platform().active() == id_; }

Size TestWindow::size() const {
  const TestSurface* const surface = harness_->platform().Find(id_);
  return surface != nullptr ? surface->size() : Size{};
}

bool TestWindow::fullscreen() const {
  const TestSurface* const surface = harness_->platform().Find(id_);
  return surface != nullptr && surface->fullscreen();
}

bool TestWindow::maximized() const {
  const TestSurface* const surface = harness_->platform().Find(id_);
  return surface != nullptr && surface->maximized();
}

bool TestWindow::Has(const Query& query) const {
  return harness_->FindAll(*this, query).size() > query.nth.value_or(0);
}

Node TestWindow::Get(const Query& query, const std::source_location& where) const {
  const auto found = harness_->FindOne(*this, query, where);
  return found ? harness_->Describe(*found) : Node{};
}

std::vector<Node> TestWindow::All(const Query& query) const {
  std::vector<Node> nodes;
  for (const Harness::Found& found : harness_->FindAll(*this, query)) {
    nodes.push_back(harness_->Describe(found));
  }
  return nodes;
}

TestWindow TestWindow::Within(const Query& query, const std::source_location& where) const {
  const auto found = harness_->FindOne(*this, query, where);
  TestWindow part = *this;
  // Nothing is in a node that does not exist.
  part.scope_ = found ? Scope{.widget = found->node.id.widget, .part = found->node.id.part}
                      : Scope{.widget = UINT64_MAX};
  return part;
}

std::string TestWindow::Tree() const { return harness_->TreeOf(*this); }

void TestWindow::Click(const Query& query, const ClickOptions& options,
                       const std::source_location& where) const {
  const KeyModifiers modifiers{.shift = options.shift, .control = options.control};
  // First, as the window may then look different.
  SetActive(true, where);
  const auto spot = is_open() ? harness_->GoTo(*this, query, true, modifiers, where) : std::nullopt;
  if (!spot) {
    return;
  }
  const PointerButton button = ButtonOf(options.button);
  for (int click = 1; click <= options.count; ++click) {
    harness_->SendButton(
      *spot,
      {.action = PointerAction::kPress, .button = button, .modifiers = modifiers, .clicks = click},
      where);
    harness_->SendButton(
      *spot, {.action = PointerAction::kRelease, .button = button, .modifiers = modifiers}, where);
  }
}

void TestWindow::Hover(const Query& query, const std::source_location& where) const {
  harness_->GoTo(*this, query, false, {}, where);
}

void TestWindow::Drag(const Query& from, const Query& to, const std::source_location& where) const {
  SetActive(true, where);
  if (!is_open()) {
    return;
  }
  if (const auto start = harness_->GoTo(*this, from, true, {}, where)) {
    harness_->DragTo(*this, *start, to, where);
  }
}

void TestWindow::DragBy(const Query& from, Point by, const std::source_location& where) const {
  SetActive(true, where);
  if (!is_open()) {
    return;
  }
  if (const auto start = harness_->GoTo(*this, from, true, {}, where)) {
    harness_->Drag(*start, {.x = start->point.x + by.x, .y = start->point.y + by.y}, where);
  }
}

void TestWindow::Scroll(const Query& over, Point by, const std::source_location& where) const {
  const auto spot = harness_->GoTo(*this, over, false, {}, where);
  if (!spot) {
    return;
  }
  // The fingers move, and leave the touchpad while they rest.
  for (const ScrollEvent& event :
       {ScrollEvent{.position = spot->point, .delta = by, .fingers = true},
        ScrollEvent{.position = spot->point, .fingers = true, .lifted = true}}) {
    if (const TestSurface* const surface = harness_->platform().Find(spot->surface)) {
      surface->delegate().OnScroll(event);
    }
    harness_->Settle(where);
  }
}

void TestWindow::HoldMouse(const Query& query, const std::source_location& where) const {
  SetActive(true, where);
  const auto spot = is_open() ? harness_->GoTo(*this, query, true, {}, where) : std::nullopt;
  if (spot) {
    harness_->SendButton(
      *spot, {.action = PointerAction::kPress, .button = PointerButton::kPrimary, .clicks = 1},
      where);
  }
}

void TestWindow::ReleaseMouse(const std::source_location& where) const {
  if (const auto spot = harness_->MouseIn(*this, where)) {
    harness_->SendButton(
      *spot, {.action = PointerAction::kRelease, .button = PointerButton::kPrimary}, where);
  }
}

void TestWindow::MoveMouse(Point by, const std::source_location& where) const {
  const auto spot = harness_->MouseIn(*this, where);
  if (!spot) {
    return;
  }
  const Point to{.x = spot->point.x + by.x, .y = spot->point.y + by.y};
  const Size size = harness_->platform().Find(spot->surface)->size();
  if (Contains({.width = size.width, .height = size.height}, to) || harness_->mouse_held()) {
    harness_->MoveTo({.surface = spot->surface, .point = to}, {}, where);
  } else {
    LeaveMouse(where);
  }
}

void TestWindow::LeaveMouse(const std::source_location& where) const {
  if (harness_->MouseIn(*this, where)) {
    harness_->LeaveMouse(where);
  }
}

void TestWindow::DropFiles(const Query& on, const std::vector<std::string>& paths,
                           const std::source_location& where) const {
  const auto spot = harness_->Aim(*this, on, false, where);
  if (!spot) {
    return;
  }
  WindowDelegate& delegate = harness_->platform().Find(spot->surface)->delegate();
  const bool takes = delegate.OnFilesOver(spot->point);
  delegate.OnFilesOver(std::nullopt);
  if (takes) {
    delegate.OnFilesDropped(spot->point, paths);
  }
  harness_->Settle(where);
  if (!takes) {
    harness_->Fail("nothing takes files there", where);
  }
}

void TestWindow::Type(std::string_view text, const std::source_location& where) const {
  while (!text.empty()) {
    const size_t length = CharacterLength(text);
    const std::string character(text.substr(0, length));
    text.remove_prefix(length);
    std::string key = character;
    if (character == "\n") {
      key = "Enter";
    } else if (character == "\t") {
      key = "Tab";
    }
    harness_->Stroke(*this, *KeyPress({.key = key}), where);
    if (!text.empty() && !active()) {
      harness_->Fail(std::format("the window is no longer active, so \"{}\" was not typed", text),
                     where);
      return;
    }
  }
}

void TestWindow::Press(const Shortcut& keys, int times, const std::source_location& where) const {
  const std::optional<KeyEvent> event = KeyPress(keys);
  if (!event) {
    harness_->Fail(std::format("there is no key \"{}\"", keys.key), where);
    return;
  }
  for (int i = 0; i < times; ++i) {
    harness_->Stroke(*this, *event, where);
  }
}

void TestWindow::HoldKey(const Shortcut& keys, const std::source_location& where) const {
  if (const std::optional<KeyEvent> event = KeyPress(keys)) {
    harness_->HoldKey(*this, *event, where);
  } else {
    harness_->Fail(std::format("there is no key \"{}\"", keys.key), where);
  }
}

void TestWindow::ReleaseKey(const std::source_location& where) const {
  harness_->ReleaseKey(where);
}

void TestWindow::Compose(const std::string& text, const std::source_location& where) const {
  harness_->SendTextInput(
    *this, {.preedit = text, .preedit_cursor = TextRange{.begin = text.size(), .end = text.size()}},
    where);
}

void TestWindow::Commit(const std::string& text, const std::source_location& where) const {
  harness_->SendTextInput(*this, {.commit = text}, where);
}

void TestWindow::Resize(Size size, const std::source_location& where) const {
  if (TestSurface* const surface = harness_->Open(*this, where)) {
    surface->Resize(size);
    harness_->Settle(where);
  }
}

void TestWindow::SetActive(bool active, const std::source_location& where) const {
  if (harness_->Open(*this, where) == nullptr) {
    return;
  }
  TestPlatform& platform = harness_->platform();
  if (active) {
    platform.SetActive(id_);
  } else if (platform.active() == id_) {
    platform.SetActive(0);
  }
  harness_->Settle(where);
}

void TestWindow::SetFullscreen(bool fullscreen, const std::source_location& where) const {
  if (TestSurface* const surface = harness_->Open(*this, where)) {
    surface->SetFullscreen(fullscreen);
    harness_->Settle(where);
  }
}

void TestWindow::SetMaximized(bool maximized, const std::source_location& where) const {
  if (TestSurface* const surface = harness_->Open(*this, where)) {
    surface->SetMaximized(maximized);
    harness_->Settle(where);
  }
}

void TestWindow::Close(const std::source_location& where) const {
  if (const TestSurface* const surface = harness_->Open(*this, where)) {
    surface->delegate().OnCloseRequested();
    harness_->Settle(where);
  }
}

TestApp::TestApp(std::unique_ptr<Harness> harness) : harness_(std::move(harness)) {}
TestApp::TestApp(TestApp&& other) noexcept = default;
TestApp& TestApp::operator=(TestApp&& other) noexcept = default;
TestApp::~TestApp() = default;

std::expected<TestApp, Error> TestApp::Create(TestOptions options) {
  auto harness = Harness::Create(std::move(options));
  if (!harness) {
    return std::unexpected(std::move(harness).error());
  }
  return TestApp(std::move(*harness));
}

App& TestApp::app() { return harness_->app(); }

std::vector<TestWindow> TestApp::windows() {
  harness_->Settle(std::source_location::current());
  std::vector<TestWindow> windows;
  for (const TestSurface* const surface : harness_->platform().surfaces()) {
    if (surface->parent() == 0) {
      windows.push_back(harness_->Handle(surface->id()));
    }
  }
  return windows;
}

TestWindow TestApp::window(std::string_view title, const std::source_location& where) {
  const std::vector<TestWindow> all = windows();
  std::vector<TestWindow> matching;
  std::string titles;
  for (const TestWindow& window : all) {
    if (title.empty() || window.title() == title) {
      matching.push_back(window);
    }
    titles += std::format("  \"{}\"\n", window.title());
  }
  if (matching.size() == 1) {
    return matching[0];
  }
  harness_->Fail(
    std::format("{} windows{} are open. All windows:\n{}", matching.size(),
                title.empty() ? "" : std::format(" with the title \"{}\"", title), titles),
    where);
  return harness_->Handle(0);
}

void TestApp::Settle(const std::source_location& where) { harness_->Settle(where); }

void TestApp::Advance(std::chrono::milliseconds time, const std::source_location& where) {
  harness_->Advance(time, where);
}

bool TestApp::WaitUntil(const std::function<bool()>& done, std::chrono::milliseconds most,
                        const std::source_location& where) {
  return harness_->WaitUntil(done, most, where);
}

const std::string& TestApp::clipboard() const {
  return harness_->platform().clipboards[ClipboardKind::kClipboard];
}

void TestApp::SetClipboard(std::string text) {
  harness_->platform().clipboards[ClipboardKind::kClipboard] = std::move(text);
}

void TestApp::SetDark(bool dark) {
  SystemSettings settings = harness_->platform().settings();
  settings.dark = dark;
  harness_->platform().SetSettings(settings);
  harness_->Settle(std::source_location::current());
}

void TestApp::SetReducedMotion(bool reduced) {
  SystemSettings settings = harness_->platform().settings();
  settings.reduced_motion = reduced;
  harness_->platform().SetSettings(settings);
  harness_->Settle(std::source_location::current());
}

std::vector<std::string> TestApp::TakeOpened() {
  harness_->Settle(std::source_location::current());
  return std::exchange(harness_->platform().opened, {});
}

std::optional<FileDialog> TestApp::file_dialog() const {
  const auto& waiting = harness_->platform().file_dialogs;
  if (waiting.empty()) {
    return std::nullopt;
  }
  const FileDialogOptions& options = waiting.front().options;
  return FileDialog{.title = options.title,
                    .name = options.name,
                    .directory = options.directory,
                    .save = options.save,
                    .multiple = options.multiple,
                    .choose_directory = options.choose_directory};
}

void TestApp::AnswerFileDialog(FilesResult result, const std::source_location& where) {
  auto& waiting = harness_->platform().file_dialogs;
  if (waiting.empty()) {
    harness_->Fail("no file dialog is open", where);
    return;
  }
  FileDialogDone done = std::move(waiting.front().done);
  waiting.pop_front();
  done(std::move(result), std::nullopt);
  harness_->Settle(where);
}

}  // namespace mimikit::testing
