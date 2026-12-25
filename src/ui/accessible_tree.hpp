#ifndef MIMIKIT_UI_ACCESSIBLE_TREE_HPP_
#define MIMIKIT_UI_ACCESSIBLE_TREE_HPP_

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/accessibility.hpp"
#include "mimikit/geometry.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// The part of the id of an item, see Widget::DescribeItem. The rest is the id of its child: unlike
// the place in the list, that stays the same when other items come and go.
inline constexpr uint32_t kItemPart = 1;
// The part of the id of the first of Widget::DescribeParts. The next ones count on from it.
inline constexpr uint32_t kFirstPart = 2;

// Returns what `widget` says of itself, with its id, but without its place in the window.
AccessibleNode DescribeWidget(const Widget& widget);

// Goes down from `widget` through what only holds one other widget, and returns where that ends.
const Widget& Unwrapped(const Widget& widget);

// Adds the nodes of a tree of widgets to an AccessibleTree. UI thread only.
class AccessibleTreeBuilder {
 public:
  // `focused` may be null, and `tree` must outlive the builder.
  AccessibleTreeBuilder(const Rect& window, const Widget* focused, AccessibleTree& tree)
      : window_(window), focused_(focused), tree_(tree) {}

  // Adds `top` and all below it that has something to tell, below the node at `parent`.
  void Add(const Widget& top, size_t parent) { AddWidget(top, parent, false); }

 private:
  // With `named_by_text`, the texts in `widget` are already the name of a node above.
  void AddWidget(const Widget& widget, size_t parent, bool named_by_text);
  // `widget` is what is left of one without what only holds it, whose `tooltip`, which may be null,
  // is that of `widget`.
  void AddInner(const Widget& widget, const std::string* tooltip, size_t parent,
                bool named_by_text);
  // Adds `child`, one of the children of `widget`, and the item that it is.
  void AddChild(const Widget& widget, size_t child, size_t parent, bool named_by_text);
  // Adds `node`, whose bounds are still in the coordinates of `widget`. Returns its place.
  size_t Keep(AccessibleNode node, const Widget& widget, size_t parent);

  const Rect window_;
  const Widget* const focused_;
  AccessibleTree& tree_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ACCESSIBLE_TREE_HPP_
