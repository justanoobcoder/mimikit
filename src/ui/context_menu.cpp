#include "ui/context_menu.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/list_view.hpp"
#include "ui/one_child.hpp"
#include "ui/popup_panel.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// A row of a menu: an item, or the line above one.
struct MenuRow {
  size_t item = 0;  // In the MenuItems.
  std::string label{};
  ImageSource icon{};
  std::string shortcut{};  // As it is shown.
  std::optional<bool> checked{};
  bool icon_room = false;   // Whether an item of the menu has an icon.
  bool check_room = false;  // Likewise for a check mark.
  bool destructive = false;
  bool disabled = false;
  bool separator = false;
};

class SeparatorLine : public Widget {
 public:
  SeparatorLine() : Widget(Role::kSeparator) {}

  void Paint(Painter& painter) override {
    painter.DrawSeparator({.x = bounds().x + style::kOptionPadding,
                           .y = bounds().y + ((bounds().height - style::kSeparatorWidth) / 2)},
                          std::max(bounds().width - (2 * style::kOptionPadding), 0.0F),
                          painter.theme().surface_border);
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.height = style::kSeparatorHeight};
  }
};

// Gives what is in an item another color: the mark, the icon and the label.
class Tinted : public OneChild<Widget> {
 public:
  Tinted(ThemeColor color, Element child)
      : OneChild(std::move(child), Role::kGroup), color_(color) {}

  void Paint(Painter& painter) override {
    const Color outer = painter.text_color();
    painter.set_text_color(Resolve(painter.theme(), color_));
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

 private:
  const ThemeColor color_;
};

// The room for the check mark of an item, with the mark if it is checked.
class CheckMark : public Widget {
 public:
  explicit CheckMark(bool checked) : Widget(Role::kGroup), checked_(checked) {}

  void Paint(Painter& painter) override {
    if (checked_) {
      painter.DrawTick(bounds(), painter.text_color());
    }
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = style::kIconSize, .height = style::kIconSize};
  }

 private:
  const bool checked_;
};

Element BuildRow(const MenuRow& row) {
  if (row.separator) {
    return Element(std::make_unique<SeparatorLine>());
  }
  Element content = Text(row.label);
  if (row.icon_room) {
    content = Row({.gap = style::kIconGap, .align = Align::kCenter},
                  Icon(row.icon, {.size = style::kIconSize}), std::move(content));
  }
  if (row.check_room) {
    content =
      Row({.gap = style::kIconGap, .align = Align::kCenter},
          Element(std::make_unique<CheckMark>(row.checked.value_or(false))), std::move(content));
  }
  if (!row.shortcut.empty()) {
    // In a disabled item it is as grey as the label.
    const TextOptions secondary =
      row.disabled ? TextOptions{} : TextOptions{.color = ThemeColor::kSecondaryText};
    content = Row({.gap = style::kMenuShortcutGap, .align = Align::kCenter},
                  Grow(std::move(content)), Text(row.shortcut, secondary));
  }
  content = Column({.padding = style::kOptionPadding}, std::move(content));
  if (row.disabled || row.destructive) {
    const ThemeColor color = row.disabled ? ThemeColor::kDisabledText : ThemeColor::kError;
    return Element(std::make_unique<Tinted>(color, std::move(content)));
  }
  return content;
}

// The rows of an open menu. A choice sets `chosen` and closes the menu by `open`.
class MenuRows final : public detail::ListRows {
 public:
  MenuRows(std::vector<MenuRow> rows, const Signal<std::optional<size_t>>& chosen,
           const Signal<bool>& open)
      : rows_(std::move(rows)), chosen_(chosen), open_(open) {}

  bool is_constant() const override { return true; }
  std::vector<std::size_t> Update() override { return {}; }
  std::size_t count() const override { return rows_.size(); }
  Element Build(std::size_t index) override { return BuildRow(rows_[index]); }
  void Forget(std::size_t /*index*/) override {}

  bool selectable() const override { return true; }
  std::optional<std::size_t> Selected() const override { return highlighted_.get(); }
  void Select(std::size_t index) override { highlighted_.set(index); }
  void Activate(std::size_t index) override {
    chosen_.set(rows_[index].item);
    open_.set(false);
  }
  bool enabled(std::size_t index) const override {
    return !rows_[index].disabled && !rows_[index].separator;
  }
  std::optional<bool> checked(std::size_t index) const override { return rows_[index].checked; }

  bool has_text() const override { return true; }
  std::string Text(std::size_t index) const override { return rows_[index].label; }

 private:
  const std::vector<MenuRow> rows_;
  const Signal<std::optional<size_t>> chosen_;
  const Signal<bool> open_;
  const Signal<std::optional<std::size_t>> highlighted_{std::nullopt};
};

// As wide as the widest row and as high as the rows, both within limits.
Size MenuSize(const std::vector<MenuRow>& rows, LayoutContext& context) {
  constexpr float kAround = 2 * style::kPopupPadding;
  float width = style::kMenuMinWidth - kAround;
  for (const MenuRow& row : rows) {
    width = std::max(width, BuildRow(row).Take()->Measure({}, context).width);
  }
  width = std::min(std::ceil(width), style::kMenuMaxWidth - kAround);
  const auto build = [&rows](size_t index) { return BuildRow(rows[index]); };
  return {.width = width + kAround, .height = PopupHeight(rows.size(), build, width, context)};
}

// Its one child, with a menu on it.
class ContextMenuWidget : public OneChild<MenuOwner> {
 public:
  ContextMenuWidget(Element child, std::function<std::vector<MenuItem>()> items)
      : OneChild(std::move(child), Role::kGroup), items_(std::move(items)) {}

  bool OnContextMenu(ContextRequest& request) override {
    std::vector<MenuItem> items = Untracked(items_);
    if (items.empty()) {
      return false;
    }
    OpenMenu(std::move(items), request.anchor);
    return true;
  }
  bool has_context_menu() const override { return true; }

 private:
  const std::function<std::vector<MenuItem>()> items_;
};

}  // namespace

void MenuOwner::OpenMenu(std::vector<MenuItem> items, const Rect& anchor) {
  const bool icon_room =
    std::ranges::any_of(items, [](const MenuItem& item) { return item.icon != ImageSource(); });
  const bool check_room =
    std::ranges::any_of(items, [](const MenuItem& item) { return item.checked.has_value(); });
  std::vector<MenuRow> rows;
  for (size_t i = 0; i < items.size(); ++i) {
    if (items[i].separator_before && i > 0) {
      rows.push_back({.item = i, .separator = true});
    }
    rows.push_back({.item = i,
                    .label = items[i].label,
                    .icon = items[i].icon,
                    .shortcut = items[i].shortcut ? ShortcutLabel(*items[i].shortcut) : "",
                    .checked = items[i].checked,
                    .icon_room = icon_room,
                    .check_room = check_room,
                    .destructive = items[i].destructive,
                    .disabled = items[i].disabled});
  }
  LayoutContext context{.shaper = *shaper()};  // There is one, as the request came through a Root.
  const Size size = MenuSize(rows, context);
  const Point at = FromWindow({.x = anchor.x, .y = anchor.y});

  // Signals of this opening only: what a popup that is about to go does then reaches nothing.
  const Signal<bool> open(true);
  const Signal<std::optional<size_t>> chosen(std::nullopt);
  menu_effect_.emplace([this, open, chosen, items = std::move(items)] mutable {
    if (open.get()) {
      return;
    }
    ClosePopup();
    MenuClosed();
    const std::optional<size_t> index = chosen.Peek();
    const std::function<void()> on_click =
      index ? std::move(items[*index].on_click) : std::function<void()>();
    // Has this function and the items, which may hold a lot, destroyed once it returns.
    menu_effect_.reset();
    if (on_click) {
      const detail::UntrackedScope untracked;
      on_click();  // Last, as it may destroy the widget.
    }
  });
  auto menu = MakePopupList(std::make_unique<MenuRows>(std::move(rows), chosen, open), Role::kMenu);
  menu_open_ = OpenPopup(size, Element(std::make_unique<PopupPanel>(std::move(menu), open)),
                         Rect{.x = at.x - bounds().x,
                              .y = at.y - bounds().y,
                              .width = anchor.width,
                              .height = anchor.height});
  if (!menu_open_) {
    menu_effect_.reset();
  }
  RequestPaint();
}

void MenuOwner::OnPopupClosed() {
  menu_effect_.reset();
  MenuClosed();
}

bool MenuOwner::CopySelection(const TextEditor& editor, ClipboardKind kind) {
  if (editor.selected_text().empty()) {
    return false;
  }
  SetClipboard(kind, std::string(editor.selected_text()));
  return true;
}

void MenuOwner::MenuClosed() {
  menu_open_ = false;
  RequestPaint();
}

Element ContextMenu(Element child, std::function<std::vector<MenuItem>()> items) {
  return Element(std::make_unique<ContextMenuWidget>(std::move(child), std::move(items)));
}

}  // namespace mimikit
