#include "testing/harness.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <format>
#include <iostream>
#include <iterator>
#include <mutex>
#include <span>
#include <utility>

#include "platform/linux/fontconfig_provider.hpp"
#include "renderer/renderer.hpp"

namespace mimikit::testing {
namespace {

// Draws nothing.
class NoTarget final : public RenderTarget {
 public:
  std::expected<void, Error> Draw(const Frame& /*frame*/,
                                  std::move_only_function<void()> before_present) override {
    before_present();
    return {};
  }
};

class NoRenderer final : public Renderer {
 public:
  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& /*surface*/) override {
    return std::make_unique<NoTarget>();
  }
  std::expected<Snapshot, Error> DrawToImage(const Frame& /*frame*/) override { return Snapshot{}; }
  std::vector<Error> TakeWarnings() override { return {}; }
  void ReleaseUnused() override {}
  AtlasStats atlas_stats() const override { return {}; }
  TextureStats texture_stats() const override { return {}; }
};

std::string_view NameOf(Role role) {
  switch (role) {
    case Role::kGroup:
      return "group";
    case Role::kText:
      return "text";
    case Role::kButton:
      return "button";
    case Role::kTextField:
      return "text field";
    case Role::kList:
      return "list";
    case Role::kListItem:
      return "list item";
    case Role::kDialog:
      return "dialog";
    case Role::kNotification:
      return "notification";
    case Role::kCheckbox:
      return "checkbox";
    case Role::kSwitch:
      return "switch";
    case Role::kSelect:
      return "select";
    case Role::kRadioGroup:
      return "radio group";
    case Role::kRadioButton:
      return "radio button";
    case Role::kSlider:
      return "slider";
    case Role::kProgressBar:
      return "progress bar";
    case Role::kImage:
      return "image";
    case Role::kMenu:
      return "menu";
    case Role::kMenuItem:
      return "menu item";
    case Role::kSeparator:
      return "separator";
    case Role::kScrollView:
      return "scroll view";
    case Role::kLink:
      return "link";
    case Role::kWindow:
      return "window";
  }
  return "";
}

// Such as: button "Send".
std::string Describe(const Query& query) {
  std::string text(query.role ? NameOf(*query.role) : "widget");
  if (!query.name.empty()) {
    text += std::format(" \"{}\"", query.name);
  }
  if (!query.name_contains.empty()) {
    text += std::format(" with \"{}\" in its name", query.name_contains);
  }
  return text;
}

bool Matches(const Query& query, const AccessibleNode& node) {
  return (!query.role || *query.role == node.role) &&
         (query.name.empty() || query.name == node.name) && node.name.contains(query.name_contains);
}

// The line of a node in a tree.
std::string Line(const Node& node) {
  std::string line(NameOf(node.role));
  if (!node.name.empty()) {
    line += std::format(" \"{}\"", node.name);
  }
  if (!node.description.empty()) {
    line += std::format(", description \"{}\"", node.description);
  }
  if (!node.text.empty() && node.text != node.name) {
    line += std::format(", text \"{}\"", node.text);
  }
  if (node.value) {
    line += std::format(", value {}", *node.value);
  }
  const std::pair<bool, std::string_view> states[] = {
    {node.disabled, "disabled"}, {node.focused, "focused"},     {node.checked, "checked"},
    {node.mixed, "mixed"},       {node.selected, "selected"},   {node.expanded, "expanded"},
    {node.invalid, "invalid"},   {!node.visible, "out of view"}};
  for (const auto& [is, name] : states) {
    if (is) {
      line += std::format(", {}", name);
    }
  }
  return line;
}

Point Center(const Rect& rect) {
  return {.x = rect.x + (rect.width / 2), .y = rect.y + (rect.height / 2)};
}

}  // namespace

std::expected<std::unique_ptr<Harness>, Error> Harness::Create(TestOptions options) {
  auto fonts = FontconfigProvider::Create();
  if (!fonts) {
    return std::unexpected(std::move(fonts).error());
  }
  std::unique_ptr<Harness> harness(new Harness);
  harness->on_failure_ = std::move(options.on_failure);
  if (!harness->on_failure_) {
    harness->on_failure_ = [](const Failure& failure) {
      std::cerr << failure.where.file_name() << ':' << failure.where.line() << ": "
                << failure.message << '\n';
      std::abort();
    };
  }
  if (!options.app.on_error) {
    options.app.on_error = [harness = harness.get()](const Error& error) {
      harness->on_failure_({.message = "the App reported an error: " + error.message});
    };
  }
  auto platform = std::make_unique<TestPlatform>();
  harness->platform_ = platform.get();
  auto render_thread = std::make_unique<RenderThread>(
    [](std::vector<Error>& /*warnings*/) { return std::make_unique<NoRenderer>(); });
  harness->render_thread_ = render_thread.get();
  auto core = std::make_unique<AppCore>(std::move(platform), std::move(render_thread),
                                        std::move(*fonts), std::move(options.app), 0);
  harness->core_ = core.get();
  harness->app_.reset(new App(std::move(core)));
  return harness;
}

void Harness::Fail(std::string message, const Where& where) const {
  on_failure_({.message = std::move(message), .where = where});
}

void Harness::Settle(int most_frames, const Where& where) {
  // Far more than any app needs at once.
  constexpr size_t kMostTasks = 100000;
  size_t tasks = 0;
  platform_->StartFrames();
  while (true) {
    // Jobs before frames, as what they bring is then painted once.
    if (const size_t ran = platform_->RunTasks(1000); ran > 0) {
      tasks += ran;
    } else if (core_->RunNextJob()) {
      ++tasks;
    } else if (!platform_->ShowFrames(most_frames)) {
      FinishRendering();
      if (!platform_->HasTasks()) {
        return;
      }
    }
    if (tasks > kMostTasks) {
      Fail("the app does not settle: its tasks and jobs post new ones without end", where);
      return;
    }
  }
}

void Harness::FinishRendering() {
  std::mutex mutex;
  std::condition_variable changed;
  bool finished = false;
  // It does its work in order.
  render_thread_->RemoveTarget(render_thread_->AddTarget({}, [](const Error&) {}), [&] {
    const std::scoped_lock lock(mutex);
    finished = true;
    changed.notify_one();
  });
  std::unique_lock lock(mutex);
  changed.wait(lock, [&finished] { return finished; });
}

void Harness::Advance(std::chrono::milliseconds time, const Where& where) {
  Settle(where);
  const TestPlatform::TimePoint end =
    platform_->Now() + std::max(time, std::chrono::milliseconds(0));
  while (true) {
    std::optional<TestPlatform::TimePoint> next = platform_->NextTimer();
    if (platform_->FrameWaits()) {
      const TestPlatform::TimePoint frame = platform_->Now() + kFrameTime;
      next = std::min(next.value_or(frame), frame);
    }
    if (!next || *next > end) {
      break;
    }
    platform_->set_now(std::max(*next, platform_->Now()));
    Settle(1, where);
  }
  platform_->set_now(end);
  Settle(where);
}

bool Harness::WaitUntil(const std::function<bool()>& done, std::chrono::milliseconds most,
                        const Where& where) {
  const auto end = std::chrono::steady_clock::now() + most;
  while (true) {
    Settle(where);
    if (done()) {
      return true;
    }
    if (std::chrono::steady_clock::now() >= end) {
      return false;
    }
    // Not longer, as `done` may read something that comes without a task.
    platform_->WaitForTask(std::chrono::milliseconds(5));
  }
}

TestSurface* Harness::Open(const TestWindow& window, const Where& where) const {
  TestSurface* const surface = platform_->Find(window.id_);
  if (surface == nullptr) {
    Fail("the window is closed", where);
  }
  return surface;
}

bool Harness::InScope(const TestWindow& window, const AccessibleTree& tree, size_t node) {
  if (!window.scope_) {
    return true;
  }
  const AccessibleId scope{.widget = window.scope_->widget, .part = window.scope_->part};
  for (size_t at = tree.nodes[node].parent; at != AccessibleNode::kNoParent;
       at = tree.nodes[at].parent) {
    if (tree.nodes[at].id == scope) {
      return true;
    }
  }
  return false;
}

std::vector<Harness::Found> Harness::FindAll(const TestWindow& window, const Query& query) const {
  std::vector<Found> all;
  for (const TestSurface* const surface :
       {platform_->Find(window.id_), platform_->PopupOf(window.id_)}) {
    if (surface == nullptr || surface->accessible() == nullptr) {
      continue;
    }
    AccessibleTree tree = surface->accessible()->GetAccessibleTree();
    // The first is the window.
    for (size_t i = 1; i < tree.nodes.size(); ++i) {
      if (Matches(query, tree.nodes[i]) && InScope(window, tree, i)) {
        all.push_back({.surface = surface->id(), .node = tree.nodes[i]});
      }
    }
  }
  return all;
}

std::optional<Harness::Found> Harness::FindOne(const TestWindow& window, const Query& query,
                                               const Where& where) const {
  const TestSurface* const surface = Open(window, where);
  if (surface == nullptr) {
    return std::nullopt;
  }
  std::vector<Found> all = FindAll(window, query);
  if (all.size() > query.nth.value_or(0) && (all.size() == 1 || query.nth)) {
    return std::move(all[query.nth.value_or(0)]);
  }
  const std::string problem = all.empty()
                                ? std::format("there is no {}", testing::Describe(query))
                                : std::format("there {} {} of: {}", all.size() == 1 ? "is" : "are",
                                              all.size(), testing::Describe(query));
  Fail(std::format("{} in the window \"{}\", which has:\n{}", problem, surface->title(),
                   TreeOf(window)),
       where);
  return std::nullopt;
}

Node Harness::Describe(const Found& found) const {
  const AccessibleNode& node = found.node;
  Node result{.role = node.role,
              .name = node.name,
              .description = node.description,
              .disabled = node.states.disabled,
              .focused = node.states.focused,
              .checked = node.states.checked,
              .mixed = node.states.mixed,
              .selected = node.states.selected,
              .expanded = node.states.expanded,
              .invalid = node.states.invalid,
              .visible = node.states.visible,
              .bounds = node.bounds};
  if (node.value) {
    result.value = node.value->now;
  }
  if (node.has_text) {
    if (auto text = platform_->Find(found.surface)->accessible()->GetAccessibleText(node.id)) {
      result.text = std::move(text->text);
    }
  }
  return result;
}

std::string Harness::TreeOf(const TestWindow& window) const {
  std::string all;
  for (const TestSurface* const surface :
       {platform_->Find(window.id_), platform_->PopupOf(window.id_)}) {
    if (surface == nullptr || surface->accessible() == nullptr) {
      continue;
    }
    const AccessibleTree tree = surface->accessible()->GetAccessibleTree();
    std::vector<size_t> depths(tree.nodes.size(), 0);
    for (size_t i = 1; i < tree.nodes.size(); ++i) {
      if (!InScope(window, tree, i)) {
        continue;
      }
      // One more than its parent, if that has a line.
      const size_t parent = tree.nodes[i].parent;
      depths[i] = parent != 0 && depths[parent] > 0 ? depths[parent] + 1 : 1;
      all += std::string(2 * depths[i], ' ') +
             Line(Describe({.surface = surface->id(), .node = tree.nodes[i]})) + '\n';
    }
  }
  return all;
}

std::optional<Harness::Found> Harness::Refresh(const Found& found) const {
  const TestSurface* const surface = platform_->Find(found.surface);
  if (surface == nullptr) {
    return std::nullopt;
  }
  AccessibleTree tree = surface->accessible()->GetAccessibleTree();
  const auto it = std::ranges::find(tree.nodes, found.node.id, &AccessibleNode::id);
  if (it == tree.nodes.end()) {
    return std::nullopt;
  }
  return Found{.surface = found.surface, .node = std::move(*it)};
}

std::optional<Point> Harness::PointOn(const Found& found) const {
  const TestSurface& surface = *platform_->Find(found.surface);
  const AccessibleSource& source = *surface.accessible();
  const AccessibleTree tree = source.GetAccessibleTree();
  const auto node = std::ranges::find(tree.nodes, found.node.id, &AccessibleNode::id);
  Rect area = node->bounds;
  // The bounds of a link that wraps are mostly not on it. Its first letter is.
  if (node->link && node->link->range.begin < node->link->range.end) {
    const AccessibleId parent = tree.nodes[node->parent].id;
    const TextRange range = source.GetAccessibleLine(parent, node->link->range.begin);
    area = source.GetAccessibleTextBounds(
      parent,
      {.begin = node->link->range.begin, .end = std::min(range.end, node->link->range.end)});
  }
  area = Intersect(area, {.width = surface.size().width, .height = surface.size().height});
  if (IsEmpty(area)) {
    return std::nullopt;
  }
  // What can be clicked by itself in the node, such as a button in a row.
  std::vector<Rect> inner;
  const auto index = static_cast<size_t>(node - tree.nodes.begin());
  std::vector<bool> below(tree.nodes.size(), false);
  below[index] = true;
  for (size_t i = index + 1; i < tree.nodes.size(); ++i) {
    below[i] = below[tree.nodes[i].parent];
    if (below[i] && (tree.nodes[i].clickable || tree.nodes[i].states.editable)) {
      inner.push_back(tree.nodes[i].bounds);
    }
  }
  std::vector<Point> points{Center(area)};
  constexpr int kSteps = 9;
  for (int row = 1; row < kSteps; ++row) {
    for (int column = 1; column < kSteps; ++column) {
      points.push_back({.x = area.x + (area.width * static_cast<float>(column) / kSteps),
                        .y = area.y + (area.height * static_cast<float>(row) / kSteps)});
    }
  }
  std::optional<Point> on_inner;
  for (const Point point : points) {
    if (!source.IsUnder(node->id, point)) {
      continue;
    }
    if (std::ranges::none_of(inner, [point](const Rect& rect) { return Contains(rect, point); })) {
      return point;
    }
    on_inner = on_inner.value_or(point);
  }
  return on_inner;
}

std::optional<Harness::Spot> Harness::Aim(const TestWindow& window, const Query& query, bool use,
                                          const Where& where) {
  std::optional<Found> found = FindOne(window, query, where);
  if (!found) {
    return std::nullopt;
  }
  if (use && found->node.states.disabled) {
    Fail(std::format("the {} is disabled", testing::Describe(query)), where);
    return std::nullopt;
  }
  std::optional<Point> point = PointOn(*found);
  if (!point) {
    platform_->Find(found->surface)
      ->accessible()
      ->Perform(found->node.id, {.kind = AccessibleAction::Kind::kScrollTo});
    Settle(where);
    found = Refresh(*found);
    point = found ? PointOn(*found) : std::nullopt;
  }
  if (!point) {
    Fail(
      std::format("the {} cannot be reached with the mouse: it is hidden, or behind a dialog, an "
                  "open menu or another widget. The window has:\n{}",
                  testing::Describe(query), TreeOf(window)),
      where);
    return std::nullopt;
  }
  return Spot{.surface = found->surface, .point = *point};
}

std::optional<Harness::Spot> Harness::CenterOf(const TestWindow& window, const Query& query,
                                               const Where& where) const {
  const std::optional<Found> found = FindOne(window, query, where);
  if (!found) {
    return std::nullopt;
  }
  return Spot{.surface = found->surface, .point = Center(found->node.bounds)};
}

void Harness::MoveTo(const Spot& spot, const KeyModifiers& modifiers, const Where& where) {
  if (TestSurface* const surface = platform_->Find(spot.surface)) {
    platform_->MovePointer(*surface, spot.point, modifiers);
  }
  Settle(where);
}

void Harness::SendButton(const Spot& spot, PointerEvent event, const Where& where) {
  event.position = spot.point;
  if (const TestSurface* const surface = platform_->Find(spot.surface)) {
    surface->delegate().OnPointer(event);
  }
  Settle(where);
}

void Harness::Drag(const Spot& from, Point to, const Where& where) {
  MoveTo(from, {}, where);
  SendButton(
    from, {.action = PointerAction::kPress, .button = PointerButton::kPrimary, .clicks = 1}, where);
  // Widgets tell a drag from a click by how it goes on.
  constexpr int kSteps = 8;
  for (int step = 1; step <= kSteps; ++step) {
    const float part = static_cast<float>(step) / kSteps;
    MoveTo({.surface = from.surface,
            .point = {.x = std::lerp(from.point.x, to.x, part),
                      .y = std::lerp(from.point.y, to.y, part)}},
           {}, where);
  }
  SendButton({.surface = from.surface, .point = to},
             {.action = PointerAction::kRelease, .button = PointerButton::kPrimary}, where);
}

TestSurface* Harness::KeyTarget(const TestWindow& window, const Where& where) const {
  const TestSurface* const surface = Open(window, where);
  if (surface == nullptr) {
    return nullptr;
  }
  TestSurface* const focused = platform_->focused();
  if (platform_->active() != window.id_ || focused == nullptr) {
    Fail(std::format("the window \"{}\" is not active, so it gets no keys", surface->title()),
         where);
    return nullptr;
  }
  return focused;
}

void Harness::Stroke(const TestWindow& window, KeyEvent event, const Where& where) {
  const TestSurface* const target = KeyTarget(window, where);
  if (target == nullptr) {
    return;
  }
  const uint64_t id = target->id();
  target->delegate().OnKey(event);
  Settle(where);
  event.pressed = false;
  event.text.clear();
  event.symbol.clear();
  // As the window system does, the release goes to what has the focus by then.
  if (const TestSurface* const after = platform_->focused();
      after != nullptr && after->id() == id) {
    after->delegate().OnKey(event);
  }
  Settle(where);
}

void Harness::SendTextInput(const TestWindow& window, const TextInputEdit& edit,
                            const Where& where) {
  const TestSurface* const target = KeyTarget(window, where);
  if (target == nullptr) {
    return;
  }
  if (target->text_input() == nullptr) {
    Fail(std::format("no text field has the focus. The window has:\n{}", TreeOf(window)), where);
    return;
  }
  target->delegate().OnTextInput(edit);
  Settle(where);
}

}  // namespace mimikit::testing
