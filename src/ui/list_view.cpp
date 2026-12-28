#include "ui/list_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/root.hpp"
#include "ui/scrolling.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/type_ahead.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The rows are arranged in coordinates of the content that start anywhere, relative to the top of
// the list. Once the view is this far from 0, they are moved back, before a float gets too coarse
// for them; by a multiple of kRebaseStep, which is whole physical pixels at every scale (they are
// multiples of 1/120), so that nothing is rounded differently.
constexpr float kRebaseDistance = 20000;
constexpr float kRebaseStep = 120;
// A row takes at least this much. Rows without height, such as images that are not read yet, would
// else all be made to fill the view, and it would end up past the last of them.
constexpr float kLeastRowHeight = 1;

// Its children are the rows in view and one more on each side, for Tab to go to, in the order of
// the items. A row out of view that has the focus stays too, as the first or last child.
//
// Heights are only known of rows that exist, so a position is a row and a distance from it: the
// anchor, the first row in view. All else is placed from there.
class ListWidget : public Widget {
 public:
  ListWidget(std::unique_ptr<detail::ListRows> rows, bool popup, Role role, RowStyle style,
             ScrollOptions scroll, Prop<std::string> accessible_name,
             std::function<void()> on_near_end)
      : Widget(role),
        rows_(std::move(rows)),
        popup_(popup),
        style_(style),
        bar_(*this, std::move(scroll)) {
    name_.Start(*this, std::move(accessible_name));
    if (on_near_end) {
      on_near_end_ = std::make_shared<const std::function<void()>>(std::move(on_near_end));
    }
    if (rows_->is_constant()) {
      rows_->Update();
    } else {
      items_effect_.emplace([this] { Sync(); });
    }
    request_effect_.emplace([this] {
      rows_->FollowRequests();
      if (Root* const root = FindRoot()) {
        root->StopGlide(*this);
      }
      RequestLayout();
    });
    if (rows_->multiple()) {
      selected_effect_.emplace([this] { TakeSelection(rows_->Selection()); });
    } else if (rows_->selectable()) {
      selected_effect_.emplace([this] { FollowSelected(); });
    }
  }

  Point scroll_offset() const override { return {.y = offset_}; }
  bool clips_children() const override { return true; }

  // Like a Scroll if no row can be selected.
  bool focusable() const override {
    if (rows_->selectable()) {
      return rows_->count() > 0;
    }
    return can_scroll_ &&
           !std::ranges::any_of(children(), [](const auto& row) { return HasTabStop(*row); });
  }

  // What cannot take the focus leaves the pointer to the list, but for a row that a press closes.
  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    if (bar_.Contains(point)) {
      return this;
    }
    const std::optional<size_t> child = ChildAt(point.y);
    if (child) {
      Widget* hit = children()[*child]->HitTest({.x = point.x, .y = point.y + offset_});
      for (const Widget* widget = hit; widget != nullptr && widget != this;
           widget = widget->parent()) {
        if (widget->focusable() || widget->swiped_open()) {
          return hit;
        }
      }
    }
    return this;
  }

  Widget* Beneath(Point point) override {
    const std::optional<size_t> child = bar_.Contains(point) ? std::nullopt : ChildAt(point.y);
    Widget* hit =
      child ? children()[*child]->HitTest({.x = point.x, .y = point.y + offset_}) : nullptr;
    return hit != nullptr ? hit : this;
  }

  bool PressMovesFocus(Point point) const override { return !bar_.Contains(point); }
  bool drags() const override { return bar_.held(); }

  // A hand over the rows that a click chooses.
  CursorShape cursor(Point point) const override {
    return RowToChoose(point) ? CursorShape::kPointer : CursorShape::kDefault;
  }

  void OnPointer(const PointerEvent& event) override {
    // What is for the scrollbar chooses nothing, the end of a drag over a row included.
    if (const auto request = bar_.OnPointer(event)) {
      if (request->grabbed) {
        Grab(*request->grabbed);
      }
      if (request->way) {
        DragTo(*request->way);
      }
      ScrollBy(request->scroll);
      return;
    }
    const bool primary = event.button == PointerButton::kPrimary;
    const bool selects = popup_ ? event.action == PointerAction::kMove
                                : primary && event.action == PointerAction::kPress;
    const bool activates =
      popup_ ? primary && event.action == PointerAction::kRelease : selects && event.clicks == 2;
    // A press moves the pointer out of the list too.
    if ((!selects && !activates) || !Contains(bounds(), event.position)) {
      return;
    }
    const std::optional<size_t> child = ChildAt(event.position.y);
    if (!child) {
      return;
    }
    const size_t index = indices_[*child];
    if (!rows_->enabled(index)) {
      return;
    }
    const bool multiple = rows_->multiple();
    if (selects) {
      if (multiple) {
        Click(index, event.modifiers);
      } else {
        SelectInPlace(index);
      }
    }
    // A double click with Ctrl or Shift is two changes of the selection.
    if (activates && !(multiple && (event.modifiers.control || event.modifiers.shift))) {
      rows_->Activate(index);
    }
  }

  void OnHover(bool hovered) override { bar_.OnHover(hovered); }

  // In a popup the pointer selects the row instead.
  void OnPointerWithin(std::optional<Point> point) override {
    const std::optional<size_t> row = point && !popup_ ? RowToChoose(*point) : std::nullopt;
    if (row != hovered_row_) {
      hovered_row_ = row;
      RequestPaint();
    }
  }

  void OnUseChange() override { bar_.OnUseChange(); }

  bool OnScroll(Point delta) override { return ScrollBy(delta.y); }

  bool CanScroll(Point delta) const override { return delta.y != 0 && CanScrollBy(delta.y); }

  bool OnKey(const KeyEvent& event) override {
    // Only a list that several rows can be selected in takes Ctrl.
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || held.alt || held.super || (held.control && !rows_->multiple()) ||
        rows_->count() == 0) {
      return false;
    }
    return rows_->selectable() ? OnSelectKey(event) : OnScrollKey(event.key);
  }

  // Passes a request for the list itself on to a row: the one at the pointer, which it selects
  // first, or for a key the selected one. A menu has no menus of its own.
  bool OnContextMenu(ContextRequest& request) override {
    if (popup_ || request.target != this) {
      return false;
    }
    return request.by_pointer ? AskRowAt(request) : AskSelectedRow(request);
  }

  void OnFocusChange(bool /*focused*/, bool ring) override {
    if (ring != ring_) {
      ring_ = ring;
      RequestPaint();
    }
  }

  Rect Reveal(const Rect& area) override {
    for (size_t i = 0; i < children().size(); ++i) {
      const Rect& row = children()[i]->bounds();
      if ((i < front_ || i > back_) && area.y >= row.y && area.y < row.y + row.height) {
        // A row that is only kept for its focus: go to where it belongs.
        GoTo(indices_[i]);
        return PartInView(area, bounds(), row.y - bounds().y);
      }
    }
    ScrollBy(RevealDistance(area, bounds().y + offset_, bounds().height));
    return PartInView(area, bounds(), offset_);
  }

  void Paint(Painter& painter) override {
    painter.PushClip(bounds(), scroll_offset());
    for (size_t child = 0; child < children().size(); ++child) {
      if (IsSelected(indices_[child])) {
        PaintSelected(painter, child);
      } else if (indices_[child] == hovered_row_) {
        PaintFill(painter, RowArea(painter, child), painter.theme().hovered_row);
      }
    }
    PaintRows(painter);
    // With several rows selected, only the ring tells where the keys are.
    const std::optional<size_t> ringed = ring_ ? RingedChild() : std::nullopt;
    if (ringed) {
      PaintRowRing(painter, *ringed);
    }
    painter.PopClip();
    PaintIndicator(painter);
    TellNearEnd();
    if (ring_ && !ringed) {
      PaintFocusRing(painter, bounds());
    }
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text();
    node.states.multiselectable = rows_->multiple();
  }

  bool DescribeItem(size_t child, AccessibleNode& node) const override {
    if (children()[child]->role() == Role::kSeparator) {
      return false;
    }
    const size_t index = indices_[child];
    const bool enabled = rows_->enabled(index);
    if (role() == Role::kMenu) {
      node.role = Role::kMenuItem;
      node.states.disabled = !enabled;
      const std::optional<bool> checked = rows_->checked(index);
      node.states.checkable = checked.has_value();
      node.states.checked = checked.value_or(false);
    } else {
      node.role = Role::kListItem;
      node.index = static_cast<int64_t>(index);
      node.count = static_cast<int64_t>(rows_->count());
    }
    node.states.selectable = enabled && rows_->selectable();
    node.states.selected = IsSelected(index);
    node.states.current = rows_->multiple() && index == current_;
    node.clickable = enabled && rows_->selectable();
    return true;
  }

  // The row with the focus or the pointer stays, however far away. Rows that are leaving, which may
  // end a drag just now, are still children but have no index any more.
  bool LeavesOutBefore(size_t child) const override {
    return child > 0 && child < indices_.size() && indices_[child] > indices_[child - 1] + 1;
  }

  // Selects as the keys do. A click then also does what Enter does. Where several rows can be
  // selected, kSelect and kDeselect add and remove one.
  bool OnItemAction(size_t child, const AccessibleAction& action) override {
    using Kind = AccessibleAction::Kind;
    const size_t index = indices_[child];
    if (action.kind == Kind::kDeselect) {
      if (!rows_->multiple()) {
        return false;
      }
      if (IsSelected(index)) {
        std::vector<size_t> places = selection_;
        std::erase(places, index);
        Put(std::move(places), true);
      }
      return true;
    }
    if (!rows_->selectable() || !rows_->enabled(index)) {
      return false;
    }
    if (action.kind == Kind::kShowMenu) {
      if (rows_->multiple()) {
        PressForMenu(index);
      }
      return rows_->multiple();
    }
    if (action.kind != Kind::kClick && action.kind != Kind::kSelect) {
      return false;
    }
    if (action.kind == Kind::kSelect && rows_->multiple()) {
      if (!IsSelected(index)) {
        Toggle(index);
      } else {
        current_ = index;
        range_start_ = index;
      }
    } else {
      Choose(index);
    }
    GoTo(index);
    if (action.kind == Kind::kClick) {
      rows_->Activate(index);
    }
    return true;
  }

  // All rows at once, of a list that several can be selected in.
  bool OnAction(const AccessibleAction& action) override {
    if (!rows_->multiple()) {
      return false;
    }
    if (action.kind == AccessibleAction::Kind::kSelectAll) {
      SelectAll();
      return true;
    }
    if (action.kind == AccessibleAction::Kind::kClearSelection) {
      Put({}, false);
      return true;
    }
    return false;
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) override {
    const Size max = constraints.max;
    return {.width = std::isfinite(max.width) ? max.width : style::kListWidth,
            .height = std::isfinite(max.height) ? max.height : style::kListHeight};
  }

  // Its rows are not all there to ask, and each gets whatever width the list has.
  float OnMinWidth(LayoutContext& /*context*/) override { return 0; }

  void OnArrange(LayoutContext& context) override {
    placed_ = true;
    Layout layout(*this, context);
    const size_t count = rows_->count();
    if (count == 0) {
      anchor_ = 0;
      anchor_top_ = 0;
      offset_ = 0;
      front_ = 0;
      back_ = 0;
      layout.Finish(1, 0);
      can_scroll_ = false;
      jump_.reset();  // The place was one among rows that are gone.
      rows_->TellPosition(0, 0);
      return;
    }
    anchor_ = std::min(anchor_, count - 1);
    if (const std::optional<double> row = std::exchange(jump_, std::nullopt)) {
      MoveAnchorTo(*row, layout);
    }
    if (const auto request = rows_->TakeRequest()) {
      MoveTo(*request, layout);
    }
    if (const std::optional<size_t> index = std::exchange(reveal_, std::nullopt)) {
      const size_t shown = std::min(*index, count - 1);
      // No key goes to a heading above the first row that can be selected, so it is shown with it.
      if (IsFirstEnabled(shown)) {
        MoveAnchorToShow(0, layout);
      }
      MoveAnchorToShow(shown, layout);
    }

    const float view = bounds().height;
    FindAnchor(layout);
    size_t last = anchor_;
    float end = anchor_top_ + layout.Height(last);
    while (last + 1 < count && end < offset_ + view) {
      end += layout.Height(++last);
    }
    if (end < offset_ + view) {
      // The view is past the end.
      offset_ = end - view;
      FindAnchor(layout);
    }

    size_t first = anchor_;
    float top = anchor_top_;
    if (first > 0) {
      top -= layout.Height(--first);
    }
    if (last + 1 < count) {
      ++last;
    }
    if (std::abs(offset_) > kRebaseDistance) {
      const float distance = std::round(offset_ / kRebaseStep) * kRebaseStep;
      offset_ -= distance;
      anchor_top_ -= distance;
      top -= distance;
    }
    layout.Finish(first, last);
    PlaceRows(first, last, top, layout);
    can_scroll_ = CanScrollBy(-1) || CanScrollBy(1);
    rows_->TellPosition(anchor_, offset_ - anchor_top_);
  }

 private:
  // The rows while they are arranged. Makes those that are asked for.
  class Layout {
   public:
    Layout(ListWidget& list, LayoutContext& context) : list_(list), context_(context) {
      for (size_t i = 0; i < list.indices_.size(); ++i) {
        rows_.emplace(list.indices_[i], Row{.widget = list.children()[i].get(), .place = i});
      }
    }

    // Returns the height of the row at `index`, at least kLeastRowHeight.
    float Height(size_t index) {
      const auto [row, added] = rows_.try_emplace(index);
      if (added) {
        row->second.made = Untracked([&] { return list_.rows_->Build(index); }).Take();
        row->second.widget = row->second.made.get();
      }
      const float width = list_.bounds().width;
      const Size size = row->second.widget->Measure(
        {.min = {.width = width}, .max = {.width = width, .height = kUnbounded}}, context_);
      return std::max(size.height, kLeastRowHeight);
    }

    // Makes the rows from `first` to `last` the children of the list, and those with the focus.
    void Finish(size_t first, size_t last) {
      for (size_t index = first; index <= last; ++index) {
        Height(index);
      }
      const size_t old_count = list_.children().size();
      std::vector<std::unique_ptr<Widget>> added;
      std::vector<size_t> order;
      std::vector<size_t> gone;
      list_.indices_.clear();
      for (auto& [index, row] : rows_) {
        if ((index < first || index > last) &&
            (row.made != nullptr || !row.widget->HasFocusWithin())) {
          gone.push_back(index);
          continue;
        }
        list_.indices_.push_back(index);
        if (row.made != nullptr) {
          order.push_back(old_count + added.size());
          added.push_back(std::move(row.made));
        } else {
          order.push_back(row.place);
        }
      }
      list_.SetChildrenInArrange(std::move(added), order);
      for (const size_t index : gone) {
        list_.rows_->Forget(index);
      }
    }

    LayoutContext& context() { return context_; }

   private:
    struct Row {
      Widget* widget = nullptr;
      size_t place = 0;                // In the children of the list, unless it is new.
      std::unique_ptr<Widget> made{};  // A new row, until it is among the children.
    };

    ListWidget& list_;
    LayoutContext& context_;
    std::map<size_t, Row> rows_;
  };

  // A drag of the scrollbar goes by rows and parts of rows, so that it need not know the heights of
  // those in between.
  struct Grabbed {
    float way = 0;   // Of the indicator when it was grabbed.
    double row = 0;  // What was at the top of the view then.
    double end = 0;  // About what is there at the end of the list.
  };

  void Grab(float way) {
    auto row = static_cast<double>(anchor_);
    const auto found = std::ranges::find(indices_, anchor_);
    if (found != indices_.end()) {
      const float height =
        children()[static_cast<size_t>(found - indices_.begin())]->bounds().height;
      if (height > 0) {
        row += std::clamp((offset_ - anchor_top_) / height, 0.0F, 1.0F);
      }
    }
    const double end = static_cast<double>(rows_->count()) - (bounds().height / AverageHeight());
    grab_ = {.way = way, .row = row, .end = std::max(end, row)};
  }

  // Has the next layout show the part of the list that belongs to the indicator at `way`: from the
  // start over where it was grabbed to the end, exact at all three.
  void DragTo(float way) {
    double row = 0;
    if (way >= 1) {
      row = static_cast<double>(rows_->count());
    } else if (way > grab_.way) {
      row = grab_.row + ((grab_.end - grab_.row) * (way - grab_.way) / (1 - grab_.way));
    } else if (way > 0) {
      row = grab_.row * way / grab_.way;
    }
    jump_ = row;
    reveal_.reset();
    placed_ = false;
    RequestLayout();
  }

  // Makes `row`, an index and a part of its height, the top of the view. Past the last row, the
  // layout then ends the view with it.
  void MoveAnchorTo(double row, Layout& layout) {
    anchor_ = std::min(static_cast<size_t>(row), rows_->count() - 1);
    const double part = std::min(row - static_cast<double>(anchor_), 1.0);
    anchor_top_ = offset_ - (static_cast<float>(part) * layout.Height(anchor_));
  }

  bool IsSelected(size_t index) const {
    return rows_->multiple() ? std::ranges::binary_search(selection_, index) : index == current_;
  }

  // Returns the child of the current row, if several rows can be selected and it is in view.
  std::optional<size_t> RingedChild() const {
    if (!rows_->multiple() || !current_) {
      return std::nullopt;
    }
    const auto found = std::ranges::lower_bound(indices_, *current_);
    if (found == indices_.end() || *found != *current_) {
      return std::nullopt;
    }
    const auto child = static_cast<size_t>(found - indices_.begin());
    const bool in_view = End(child) > offset_ && Top(child) < offset_ + bounds().height;
    return in_view ? std::optional(child) : std::nullopt;
  }

  // Selects the items at `places`, as the user does. They are taken first, so that the effect that
  // follows the signal sees nothing new, and does not move.
  void Put(std::vector<size_t> places, bool keep_missing) {
    selection_ = std::move(places);
    rows_->SetSelection(selection_, keep_missing);
    RequestPaint();
  }

  void SelectOnly(size_t index) {
    current_ = index;
    range_start_ = index;
    Put({index}, false);
  }

  void Toggle(size_t index) {
    current_ = index;
    range_start_ = index;
    std::vector<size_t> places = selection_;
    const auto found = std::ranges::lower_bound(places, index);
    if (found != places.end() && *found == index) {
      places.erase(found);
    } else {
      places.insert(found, index);
    }
    Put(std::move(places), true);
  }

  // Selects the enabled rows from `from` to `to`, in either order, and no others unless `add`.
  void SelectRange(size_t from, size_t to, bool add) {
    std::vector<size_t> range;
    for (size_t index = std::min(from, to); index <= std::max(from, to); ++index) {
      if (rows_->enabled(index)) {
        range.push_back(index);
      }
    }
    if (add) {
      std::vector<size_t> both;
      std::ranges::set_union(selection_, range, std::back_inserter(both));
      range = std::move(both);
    }
    Put(std::move(range), add);
  }

  // Selects all enabled rows.
  void SelectAll() {
    std::vector<size_t> all;
    for (size_t index = 0; index < rows_->count(); ++index) {
      if (rows_->enabled(index)) {
        all.push_back(index);
      }
    }
    Put(std::move(all), true);
  }

  // A click on an enabled row of a list that several can be selected in.
  void Click(size_t index, const KeyModifiers& held) {
    if (held.shift) {
      current_ = index;
      SelectRange(range_start_.value_or(index), index, held.control);
    } else if (held.control) {
      Toggle(index);
    } else {
      SelectOnly(index);
    }
  }

  // A press for a context menu on an enabled row.
  void PressForMenu(size_t index) {
    if (!rows_->multiple()) {
      SelectInPlace(index);
    } else if (IsSelected(index)) {
      current_ = index;
      RequestPaint();
    } else {
      SelectOnly(index);
    }
  }

  // A row that is partly in view stays there, for a second click to hit it too.
  void SelectInPlace(size_t index) {
    if (rows_->selectable() && index != current_) {
      clicked_ = true;
      rows_->Select(index);
    }
  }

  // Asks the widgets of the row at the pointer, from the deepest one there up.
  bool AskRowAt(ContextRequest request) {
    const Point point = FromWindow({.x = request.anchor.x, .y = request.anchor.y});
    const std::optional<size_t> child = ChildAt(point.y);
    if (!child) {
      return false;
    }
    if (rows_->enabled(indices_[*child])) {
      PressForMenu(indices_[*child]);
    }
    Widget& row = *children()[*child];
    Widget* from = row.HitTest({.x = point.x, .y = point.y + offset_});
    if (from == nullptr) {
      from = &row;
    }
    request.target = from;
    for (Widget* widget = from; widget != this; widget = widget->parent()) {
      if (widget->OnContextMenu(request)) {
        return true;
      }
    }
    return false;
  }

  // Scrolls to the selected row and asks it, and what only wraps its content, for a menu at it. A
  // menu of what is around the list goes there too.
  bool AskSelectedRow(ContextRequest& request) {
    if (!current_) {
      return false;
    }
    // The row may be out of view or not exist, and the menu is wanted now.
    GoTo(*current_);
    LayoutContext context{.shaper = *shaper()};  // There is one, as the key came through a Root.
    Arrange(bounds(), context);
    const auto found = std::ranges::find(indices_, *current_);
    if (found == indices_.end()) {
      return false;  // Not expected, as every row has some height, but it would be a crash.
    }
    Widget* widget = children()[static_cast<size_t>(found - indices_.begin())].get();
    // A row as high as the list may leave no room beside it, so the corner of the list is better.
    if (widget->bounds().height < bounds().height) {
      request.anchor = widget->PlaceInWindow(widget->bounds());
    }
    ContextRequest of_row = request;
    while (widget != nullptr && !widget->focusable()) {
      of_row.target = widget;
      if (widget->OnContextMenu(of_row)) {
        return true;
      }
      widget = widget->children().size() == 1 ? widget->children()[0].get() : nullptr;
    }
    return false;
  }

  // Returns the enabled item at `from` or the nearest one further in this direction, or else in the
  // other one. None if no item is enabled.
  std::optional<size_t> Nearest(size_t from, bool down) const {
    const auto after = [this, from] -> std::optional<size_t> {
      for (size_t index = from; index < rows_->count(); ++index) {
        if (rows_->enabled(index)) {
          return index;
        }
      }
      return std::nullopt;
    };
    const auto before = [this, from] -> std::optional<size_t> {
      for (size_t end = from + 1; end > 0; --end) {
        if (rows_->enabled(end - 1)) {
          return end - 1;
        }
      }
      return std::nullopt;
    };
    return down ? after().or_else(before) : before().or_else(after);
  }

  // Whether no row above that at `index` can be selected.
  bool IsFirstEnabled(size_t index) const {
    while (index > 0 && !rows_->enabled(index - 1)) {
      --index;
    }
    return index == 0;
  }

  // Goes where the app asks to, and not to a row that was selected meanwhile.
  void MoveTo(const detail::ListRows::Request& request, Layout& layout) {
    reveal_.reset();
    if (request.least) {
      reveal_ = request.row;
      return;
    }
    anchor_ = request.row.value_or(0);
    anchor_top_ =
      offset_ -
      (std::isnan(request.offset) ? 0 : std::clamp(request.offset, 0.0F, layout.Height(anchor_)));
    bar_.OnMove();
  }

  // Makes the first row in view the anchor again, after the view or a height has changed. A view
  // above the first row is moved to it.
  void FindAnchor(Layout& layout) {
    while (anchor_ > 0 && anchor_top_ > offset_) {
      anchor_top_ -= layout.Height(--anchor_);
    }
    offset_ = std::max(offset_, anchor_ == 0 ? anchor_top_ : offset_);
    while (anchor_ + 1 < rows_->count() && anchor_top_ + layout.Height(anchor_) <= offset_) {
      anchor_top_ += layout.Height(anchor_++);
    }
  }

  // Moves the view as little as needed to show the row at `index`.
  void MoveAnchorToShow(size_t index, Layout& layout) {
    FindAnchor(layout);
    const float view_end = offset_ + bounds().height;
    float top = anchor_top_;
    size_t row = anchor_;
    while (row < index && top < view_end) {
      top += layout.Height(row++);
    }
    const float height = layout.Height(index);
    if (row == index && top >= offset_ && top + height <= view_end) {
      return;
    }
    // At the top if it is above the view or higher than that, or else at the bottom.
    const bool above = index <= anchor_ || height > bounds().height;
    anchor_ = index;
    anchor_top_ = above ? offset_ : view_end - height;
    bar_.OnMove();
  }

  // Arranges the children, of which those from `first` to `last` follow each other from `top` on.
  void PlaceRows(size_t first, size_t last, float top, Layout& layout) {
    const auto place = [&](size_t child, float y) {
      const float height = layout.Height(indices_[child]);
      children()[child]->Arrange(
        {.x = bounds().x, .y = bounds().y + y, .width = bounds().width, .height = height},
        layout.context());
      return height;
    };
    front_ = static_cast<size_t>(std::ranges::lower_bound(indices_, first) - indices_.begin());
    back_ = front_ + (last - first);
    // Kept rows are next to the others, where the view does not get without a new layout.
    float above = top;
    for (size_t child = front_; child > 0; --child) {
      above -= layout.Height(indices_[child - 1]);
      place(child - 1, above);
    }
    for (size_t child = front_; child < children().size(); ++child) {
      top += place(child, top);
    }
  }

  // Follows the items: rows whose items are gone are destroyed, and the anchor stays where it is.
  void Sync() {
    const size_t old_count = rows_->count();
    const std::vector<size_t> from = rows_->Update();
    const detail::UntrackedScope untracked;
    const bool same_end =
      from.empty() ? old_count == 0 : old_count > 0 && from.back() == old_count - 1;
    if (!same_end) {
      told_near_end_ = false;
    }
    std::vector<size_t> to(old_count, detail::kNewRow);
    for (size_t i = 0; i < from.size(); ++i) {
      if (from[i] != detail::kNewRow) {
        to[from[i]] = i;
      }
    }
    // At the very top, new rows above are to be seen.
    if (anchor_ != 0 || offset_ > anchor_top_) {
      while (anchor_ < old_count && to[anchor_] == detail::kNewRow) {
        ++anchor_;  // The next one takes the place of a row that is gone.
      }
      anchor_ = anchor_ < old_count ? to[anchor_] : from.size();
    }
    if (reveal_) {
      reveal_ = *reveal_ < old_count && to[*reveal_] != detail::kNewRow
                  ? std::optional(to[*reveal_])
                  : std::nullopt;
    }
    std::map<size_t, size_t> places;  // Of the children that stay, by their new index.
    for (size_t child = 0; child < indices_.size(); ++child) {
      if (const size_t index = to[indices_[child]]; index != detail::kNewRow) {
        places.emplace(index, child);
      }
    }
    indices_.clear();
    std::vector<size_t> order;
    for (const auto& [index, child] : places) {
      indices_.push_back(index);
      order.push_back(child);
    }
    SetChildren({}, order);
    placed_ = false;
    RequestLayout();
    if (rows_->multiple()) {
      FollowRows(to);
      return;
    }
    // An item that was selected before it came is shown.
    const bool missing = !current_;
    current_ = rows_->Selected();
    if (missing && current_) {
      GoTo(*current_);
    }
  }

  // Moves the current row, the start of a range and the selection with their items. `to` has the
  // new place of each old one.
  void FollowRows(const std::vector<size_t>& to) {
    const auto follow = [this, &to](std::optional<size_t> place) -> std::optional<size_t> {
      if (!place || to[*place] != detail::kNewRow) {
        return place ? std::optional(to[*place]) : std::nullopt;
      }
      if (rows_->count() == 0) {
        return std::nullopt;
      }
      // The next one that stays takes its place, or else the last one.
      size_t next = *place;
      while (next < to.size() && to[next] == detail::kNewRow) {
        ++next;
      }
      return Nearest(next < to.size() ? to[next] : rows_->count() - 1, true);
    };
    current_ = follow(current_);
    range_start_ = follow(range_start_);
    std::vector<size_t> kept;
    for (const size_t index : selection_) {
      if (to[index] != detail::kNewRow) {
        kept.push_back(to[index]);
      }
    }
    std::ranges::sort(kept);
    selection_ = std::move(kept);
    // A selected item may have come, or the app may have selected it along with adding it.
    TakeSelection(rows_->Selection());
  }

  // Takes what is selected now. If that is not what the list has, the app selected it or its items
  // came: then the keys go on from the first one, unless their row is among them.
  void TakeSelection(std::vector<size_t> places) {
    if (places == selection_) {
      return;
    }
    selection_ = std::move(places);
    if (!selection_.empty() && !(current_ && IsSelected(*current_))) {
      current_ = selection_.front();
      range_start_ = current_;
      GoTo(*current_);
    }
    RequestPaint();
  }

  // Runs only when another key is selected. Sync may have found its row already.
  void FollowSelected() {
    current_ = rows_->Selected();
    if (!std::exchange(clicked_, false) && current_) {
      GoTo(*current_);
    }
    RequestPaint();
  }

  // Has the next layout show the row at `index`.
  void GoTo(size_t index) {
    if (Root* root = FindRoot()) {
      root->StopGlide(*this);
    }
    reveal_ = index;
    placed_ = false;
    RequestLayout();
  }

  // Returns the child whose row is shown at `y`.
  std::optional<size_t> ChildAt(float y) const {
    const float content = y + offset_;
    const auto row = std::ranges::find_if(children(), [content](const auto& child) {
      return content >= child->bounds().y && content < child->bounds().y + child->bounds().height;
    });
    return row != children().end() ? std::optional<size_t>(row - children().begin()) : std::nullopt;
  }

  // Returns the index of the row at `point` if the user can choose it.
  std::optional<size_t> RowToChoose(Point point) const {
    if ((!popup_ && !rows_->selectable()) || bar_.held() || bar_.Contains(point) ||
        !Contains(bounds(), point)) {
      return std::nullopt;
    }
    const std::optional<size_t> child = ChildAt(point.y);
    return child && rows_->enabled(indices_[*child]) ? std::optional(indices_[*child])
                                                     : std::nullopt;
  }

  // The edges of a row, in the coordinates of offset_.
  float Top(size_t child) const { return children()[child]->bounds().y - bounds().y; }
  float End(size_t child) const { return Top(child) + children()[child]->bounds().height; }

  // Returns `offset` within what can be scrolled to, as far as the rows that exist tell.
  float Limit(float offset) const {
    if (indices_[back_] + 1 == rows_->count()) {
      offset = std::min(offset, End(back_) - bounds().height);
    }
    return indices_[front_] == 0 ? std::max(offset, Top(front_)) : offset;
  }

  bool CanScrollBy(float delta) const {
    if (!placed_) {
      return can_scroll_;  // Before the layout that is due, no more is known.
    }
    return !indices_.empty() && std::abs(Limit(offset_ + delta) - offset_) > kLeastScroll;
  }

  // Returns whether there was anywhere to go.
  bool ScrollBy(float delta) {
    if (rows_->count() == 0 || delta == 0) {
      return false;
    }
    if (!placed_) {
      offset_ += delta;  // Limited by the layout that is due.
      bar_.OnMove();
      return true;
    }
    if (!CanScrollBy(delta)) {
      return false;
    }
    offset_ = Limit(offset_ + delta);
    bar_.OnMove();
    size_t child = front_;
    while (child < back_ && End(child) <= offset_) {
      ++child;
    }
    anchor_ = indices_[child];
    anchor_top_ = Top(child);
    const bool above = indices_[front_] == 0 || offset_ >= End(front_);
    const bool below =
      indices_[back_] + 1 == rows_->count() || offset_ + bounds().height <= Top(back_);
    if (above && below) {
      rows_->TellPosition(anchor_, offset_ - anchor_top_);
      RequestPaint();
    } else {
      placed_ = false;
      RequestLayout();
    }
    return true;
  }

  bool OnScrollKey(Key key) {
    if (key == Key::kHome || key == Key::kEnd) {
      if (!CanScrollBy(key == Key::kHome ? -1 : 1)) {
        return false;
      }
      GoTo(key == Key::kHome ? 0 : rows_->count() - 1);
      return true;
    }
    const std::optional<float> distance = KeyDistance(key, bounds().height);
    return distance && ScrollBy(*distance);
  }

  // Selects the row that what is typed leads to.
  void Type(const std::string& text, TypeAhead::TimePoint now) {
    // Nothing typed leads to an empty text.
    const auto text_of = [this](size_t index) {
      return rows_->enabled(index) ? rows_->Text(index) : std::string();
    };
    if (const auto found = type_ahead_.Type(text, now, rows_->count(), text_of, current_)) {
      Choose(*found);
      GoTo(*found);
    }
  }

  // Selects the row at `index` and no other.
  void Choose(size_t index) {
    if (rows_->multiple()) {
      SelectOnly(index);
    } else {
      rows_->Select(index);
    }
  }

  // The keys with Ctrl other than those that move, of a list that several can be selected in.
  bool OnSelectShortcut(const KeyEvent& event) {
    if (event.key == Key::kSpace) {
      if (current_ && rows_->enabled(*current_)) {
        Toggle(*current_);
        GoTo(*current_);
      }
      return current_.has_value();
    }
    if (event.key != Key::kA || event.modifiers.shift) {
      return false;
    }
    SelectAll();
    return true;
  }

  // Makes the row at `next` the current one, as a key that moves does: with Shift selecting from
  // the start of the range to it, with Ctrl selecting nothing, with both adding the range.
  void MoveTo(size_t next, const KeyModifiers& held) {
    if (held.shift && rows_->multiple()) {
      // None yet if only Ctrl has moved: then it is where the keys were.
      if (!range_start_) {
        range_start_ = current_.value_or(next);
      }
      current_ = next;
      SelectRange(*range_start_, next, held.control);
    } else if (held.control) {
      current_ = next;
    } else {
      Choose(next);
    }
  }

  bool OnSelectKey(const KeyEvent& event) {
    const auto now = Now();
    if (rows_->has_text() && type_ahead_.Takes(event.text, now)) {
      Type(event.text, now);
      return type_ahead_.typing();
    }
    const bool control = event.modifiers.control;
    if (control && (event.key == Key::kSpace || event.key == Key::kA)) {
      return OnSelectShortcut(event);
    }
    const size_t last = rows_->count() - 1;
    const auto page =
      static_cast<size_t>(std::max(std::floor(bounds().height / AverageHeight()) - 1, 1.0F));
    size_t wanted = 0;
    bool down = false;  // Where to go from a disabled one.
    switch (event.key) {
      case Key::kUp:
        wanted = current_ ? *current_ - std::min<size_t>(*current_, 1) : last;
        break;
      case Key::kDown:
        wanted = current_ ? std::min(*current_ + 1, last) : 0;
        down = true;
        break;
      case Key::kPageUp:
        wanted = current_ ? *current_ - std::min(*current_, page) : 0;
        break;
      case Key::kPageDown:
        wanted = current_ ? std::min(*current_ + page, last) : last;
        down = true;
        break;
      case Key::kHome:
        wanted = 0;
        down = true;
        break;
      case Key::kEnd:
        wanted = last;
        break;
      case Key::kEnter:
        if (control) {
          return false;
        }
        if (current_ && !event.repeated && rows_->enabled(*current_)) {
          rows_->Activate(*current_);
        }
        return current_.has_value();
      default:
        return false;
    }
    if (const std::optional<size_t> next = Nearest(wanted, down)) {
      MoveTo(*next, event.modifiers);
      // Also if it was selected, but out of view.
      GoTo(*next);
    }
    return true;
  }

  // Of the rows that exist.
  float AverageHeight() const {
    float sum = 0;
    for (const std::unique_ptr<Widget>& row : children()) {
      sum += row->bounds().height;
    }
    return std::max(sum / static_cast<float>(std::max<size_t>(children().size(), 1)), 1.0F);
  }

  // Whether the row of a child is filled with the accent color, as a selected one is. Not in the
  // pale styles, nor in a list that lies on the accent color itself.
  bool HasAccentFill(const Painter& painter, size_t child) const {
    return style_ != RowStyle::kSidebar && style_ != RowStyle::kPale && !painter.on_accent() &&
           IsSelected(indices_[child]);
  }

  // Returns where the row of a child is filled: a swipe takes the fill along, so that there is none
  // between the actions.
  Rect RowArea(const Painter& painter, size_t child) const {
    Rect area = children()[child]->bounds();
    // A Swipeable may be in something that adds nothing to it, such as a ContextMenu.
    const Widget* widget = children()[child].get();
    while (widget != nullptr && widget->bounds() == children()[child]->bounds()) {
      if (const float way = widget->SwipedBy(painter.now()); way != 0) {
        area.x += way;
        break;
      }
      widget = widget->children().empty() ? nullptr : widget->children()[0].get();
    }
    return area;
  }

  // Returns what is filled below `row` in the row style.
  RoundedRect RowShape(Rect row) const {
    if (style_ == RowStyle::kPlain) {
      return {.rect = row};
    }
    row.y += style::kRoundedRowGap / 2;
    row.height -= style::kRoundedRowGap;
    return {.rect = row, .radius = style::kRoundedRowRadius};
  }

  void PaintFill(Painter& painter, const Rect& row, Color fill) const {
    RoundedRect shape = RowShape(row);
    shape.fill = fill;
    painter.DrawRect(shape);
  }

  void PaintSelected(Painter& painter, size_t child) const {
    const Theme& theme = painter.theme();
    const Rect row = RowArea(painter, child);
    if (HasAccentFill(painter, child)) {
      PaintFill(painter, row, theme.accent);
      return;
    }
    PaintFill(painter, row, theme.selected_row);
    if (style_ == RowStyle::kPale) {
      return;
    }
    painter.DrawRect({.rect = {.x = row.x + style::kSidebarBarInset,
                               .y = row.y + ((row.height - style::kSidebarBarHeight) / 2),
                               .width = style::kSidebarBarWidth,
                               .height = style::kSidebarBarHeight},
                      .radius = style::kSidebarBarWidth / 2,
                      .fill = theme.ring});
  }

  void PaintRows(Painter& painter) const {
    const Color outer_text = painter.text_color();
    for (size_t child = 0; child < children().size(); ++child) {
      if (!HasAccentFill(painter, child)) {
        PaintChild(painter, *children()[child]);
        continue;
      }
      painter.set_on_accent(true);
      PaintChild(painter, *children()[child]);
      painter.set_on_accent(false);
      painter.set_text_color(outer_text);
    }
  }

  // The usual ring would not show on a fill in the accent color, so there it lies inside of it, in
  // the color of the text.
  void PaintRowRing(Painter& painter, size_t child) const {
    const Rect& row = children()[child]->bounds();
    if (!HasAccentFill(painter, child)) {
      PaintFocusRing(painter, row);
      return;
    }
    RoundedRect ring = RowShape(RowArea(painter, child));
    ring.rect = {.x = ring.rect.x + style::kRingWidth,
                 .y = ring.rect.y + style::kRingWidth,
                 .width = ring.rect.width - (2 * style::kRingWidth),
                 .height = ring.rect.height - (2 * style::kRingWidth)};
    ring.radius = std::max(ring.radius - style::kRingWidth, 0.0F);
    ring.border_width = style::kRingWidth;
    ring.border_color = painter.theme().on_accent;
    painter.DrawRect(ring);
  }

  // The rows that do not exist count as average ones. Exact at both ends.
  void PaintIndicator(Painter& painter) {
    if (indices_.empty()) {
      bar_.Paint(painter, 0, 0);
      return;
    }
    const float average = AverageHeight();
    const float before = (static_cast<float>(indices_[front_]) * average) + offset_ - Top(front_);
    bool on_accent = false;
    for (size_t child = 0; child < children().size() && !on_accent; ++child) {
      on_accent = HasAccentFill(painter, child);
    }
    bar_.Paint(painter, before + bounds().height + LeftBelow(average), before, on_accent);
  }

  // Returns the height of what is below the view, if the rows that do not exist are `average` high.
  // There must be rows.
  float LeftBelow(float average) const {
    return (static_cast<float>(rows_->count() - 1 - indices_[back_]) * average) +
           std::max(End(back_) - offset_ - bounds().height, 0.0F);
  }

  // Tells the app once when the end comes near. Called by Paint, which follows whatever moves the
  // view or changes the items.
  void TellNearEnd() {
    if (on_near_end_ == nullptr) {
      return;
    }
    const float left = indices_.empty() ? 0 : LeftBelow(AverageHeight());
    if (told_near_end_) {
      // Well away only: a text below the list that says it is loading takes some of its height, and
      // must not have the app asked again when it goes.
      told_near_end_ = left < 2 * bounds().height;
      return;
    }
    if (!indices_.empty() && left >= bounds().height) {
      return;
    }
    told_near_end_ = true;
    if (Root* root = FindRoot()) {
      // Later, as the app may change anything. The list may be gone by then.
      root->Post([told = std::weak_ptr(on_near_end_)] {
        if (const auto on_near_end = told.lock()) {
          (*on_near_end)();
        }
      });
    }
  }

  const std::unique_ptr<detail::ListRows> rows_;
  const bool popup_;  // See MakePopupList.
  const RowStyle style_;
  std::vector<size_t> indices_;  // Of the items that the children show, ascending.
  // The first and last child of those that follow each other; the others are kept for their focus.
  size_t front_ = 0;
  size_t back_ = 0;
  size_t anchor_ = 0;
  float anchor_top_ = 0;  // Of the anchor, in the same coordinates as offset_.
  float offset_ = 0;
  bool placed_ = false;           // front_, back_ and the places of the children are up to date.
  bool can_scroll_ = false;       // As last arranged.
  std::optional<size_t> reveal_;  // The next layout shows this row.
  // Where the keys go on from, if it is in the list. Unless several rows can be selected, this is
  // the selected row.
  std::optional<size_t> current_;
  // Only if several rows can be selected: where a range with Shift starts from, and the places of
  // the selected items that are in the list, ascending.
  std::optional<size_t> range_start_;
  std::vector<size_t> selection_;
  // Under the pointer, if the user can choose it. Found again before each Paint, so it need not
  // follow the items.
  std::optional<size_t> hovered_row_;
  std::optional<double> jump_;  // The next layout puts this row at the top, see MoveAnchorTo.
  Grabbed grab_;                // While the scrollbar is dragged.
  Scrollbar bar_;
  bool clicked_ = false;  // The selection is about to change because of a click.
  bool ring_ = false;
  // Null if the app does not ask. Shared only with the task that calls it.
  std::shared_ptr<const std::function<void()>> on_near_end_;
  bool told_near_end_ = false;  // Since the end came near, or another item became the last one.
  TypeAhead type_ahead_;
  AccessibleName name_;
  // Last, so that they stop before what they use is destroyed.
  std::optional<Effect> items_effect_;
  std::optional<Effect> request_effect_;
  std::optional<Effect> selected_effect_;
};

}  // namespace

namespace detail {

Element MakeListView(std::unique_ptr<ListRows> rows, RowStyle row_style, ScrollOptions scroll,
                     Prop<std::string> accessible_name, std::function<void()> on_near_end) {
  return Element(std::make_unique<ListWidget>(std::move(rows), false, Role::kList, row_style,
                                              std::move(scroll), std::move(accessible_name),
                                              std::move(on_near_end)));
}

}  // namespace detail

Element MakePopupList(std::unique_ptr<detail::ListRows> rows, Role role) {
  return Element(std::make_unique<ListWidget>(std::move(rows), true, role, RowStyle::kPlain,
                                              ScrollOptions{}, std::string(), nullptr));
}

}  // namespace mimikit
