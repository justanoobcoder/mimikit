#include "ui/accessible_tree.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "ui/widget_text.hpp"

namespace mimikit {
namespace {

// Whether what has this role is named by the texts in it, which then are no nodes of their own.
bool NamedByText(Role role) {
  switch (role) {
    case Role::kButton:
    case Role::kListItem:
    case Role::kCheckbox:
    case Role::kSwitch:
    case Role::kSelect:
    case Role::kRadioButton:
    case Role::kMenuItem:
    case Role::kLink:
    case Role::kNotification:
      return true;
    default:
      return false;
  }
}

// Whether what has this role has nothing to tell without a name.
bool NeedsName(Role role) {
  return role == Role::kGroup || role == Role::kText || role == Role::kImage;
}

// Returns the text of `widget`, the name of a picture, or for a group all of these in it. Empty for
// a control, which has them for itself.
std::string TextOf(const Widget& widget);

// Returns the texts of the children of `widget`.
std::string TextIn(const Widget& widget) {
  std::string all;
  for (const std::unique_ptr<Widget>& child : widget.children()) {
    const std::string text = TextOf(*child);
    if (!all.empty() && !text.empty()) {
      all += ' ';
    }
    all += text;
  }
  return all;
}

std::string TextOf(const Widget& widget) {
  // Not the role() of the widget: a Link is a group that may describe itself as a link.
  AccessibleNode node = DescribeWidget(widget);
  if (!NeedsName(node.role)) {
    return {};
  }
  return node.role == Role::kGroup ? TextIn(widget) : std::move(node.name);
}

void SetTooltip(AccessibleNode& node, const std::string* tooltip) {
  if (tooltip == nullptr) {
    return;
  }
  if (node.name.empty()) {
    node.name = *tooltip;
  } else if (node.description.empty() && node.name != *tooltip) {
    node.description = *tooltip;
  }
}

struct Inner {
  const Widget* widget = nullptr;
  const std::string* tooltip = nullptr;  // The innermost one around it.
};

// Goes down through what only holds one other widget.
Inner Unwrap(const Widget& widget) {
  Inner inner{.widget = &widget, .tooltip = widget.tooltip()};
  while (inner.widget->role() == Role::kGroup && !inner.widget->focusable() &&
         inner.widget->children().size() == 1) {
    inner.widget = inner.widget->children()[0].get();
    if (const std::string* tooltip = inner.widget->tooltip()) {
      inner.tooltip = tooltip;
    }
  }
  return inner;
}

}  // namespace

AccessibleNode DescribeWidget(const Widget& widget) {
  AccessibleNode node{.id = {.widget = widget.id()},
                      .role = widget.role(),
                      .states = {.focusable = widget.focusable()},
                      .bounds = widget.bounds()};
  if (const WidgetText* text = widget.accessible_text()) {
    node.has_text = true;
    node.text_revision = text->text_revision();
  }
  widget.Describe(node);
  return node;
}

const Widget& Unwrapped(const Widget& widget) { return *Unwrap(widget).widget; }

void AccessibleTreeBuilder::AddWidget(const Widget& widget, size_t parent, bool named_by_text) {
  const Inner inner = Unwrap(widget);
  AddInner(*inner.widget, inner.tooltip, parent, named_by_text);
}

void AccessibleTreeBuilder::AddInner(const Widget& widget, const std::string* tooltip,
                                     size_t parent, bool named_by_text) {
  AccessibleNode node = DescribeWidget(widget);
  // As TextOf found it.
  const bool told = named_by_text && NeedsName(node.role) && !node.name.empty();
  if (NamedByText(node.role)) {
    std::string text = TextIn(widget);
    if (node.name.empty()) {
      node.name = std::move(text);
    } else if (node.role == Role::kSelect) {
      node.description = std::move(text);  // The chosen item, which a name of its own hides.
    }
  }
  if (!widget.transparent()) {
    SetTooltip(node, tooltip);
  }
  const bool tells = told ? !node.description.empty() : !NeedsName(node.role) || !node.name.empty();
  // What can have the focus is always there to have it.
  if (tells || node.states.focusable) {
    if (node.role != Role::kGroup) {
      named_by_text = NamedByText(node.role);
    }
    parent = Keep(std::move(node), widget, parent);
  }
  uint32_t part = kFirstPart;
  for (AccessibleNode& described : widget.DescribeParts()) {
    described.id = {.widget = widget.id(), .part = part++};
    if (described.states.focused && &widget == focused_) {
      tree_.nodes[parent].states.focused = false;  // Only one node has the focus.
    }
    Keep(std::move(described), widget, parent);
  }
  for (size_t child = 0; child < widget.children().size(); ++child) {
    AddChild(widget, child, parent, named_by_text);
  }
}

void AccessibleTreeBuilder::AddChild(const Widget& widget, size_t child, size_t parent,
                                     bool named_by_text) {
  const Widget& held = *widget.children()[child];
  AccessibleNode item{.id = {.widget = held.id(), .part = kItemPart}, .bounds = held.bounds()};
  if (!widget.DescribeItem(child, item)) {
    AddWidget(held, parent, named_by_text);
    return;
  }
  Inner inner = Unwrap(held);
  item.name = TextOf(held);
  // A tooltip on a control that is all there is in the item belongs to the control.
  if (NeedsName(DescribeWidget(*inner.widget).role)) {
    SetTooltip(item, std::exchange(inner.tooltip, nullptr));
  }
  parent = Keep(std::move(item), held, parent);
  AddInner(*inner.widget, inner.tooltip, parent, true);
}

size_t AccessibleTreeBuilder::Keep(AccessibleNode node, const Widget& widget, size_t parent) {
  node.parent = parent;
  node.bounds = widget.PlaceInWindow(node.bounds);
  node.states.visible = !IsEmpty(widget.ClipInWindow(Intersect(node.bounds, window_)));
  // A part says for itself whether it is the one.
  node.states.focused = &widget == focused_ &&
                        (node.id.part == 0 || (node.id.part >= kFirstPart && node.states.focused));
  // The menu of an item may be on what it holds.
  const Widget* menu = node.id.part == kItemPart ? &Unwrapped(widget) : &widget;
  while (menu != nullptr && !menu->has_context_menu()) {
    menu = menu->parent();
  }
  node.has_menu = menu != nullptr;
  tree_.nodes.push_back(std::move(node));
  return tree_.nodes.size() - 1;
}

}  // namespace mimikit
