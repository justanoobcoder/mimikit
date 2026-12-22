#ifndef MIMIKIT_WIDGETS_HPP_
#define MIMIKIT_WIDGETS_HPP_

// The widgets of mimikit. Each function returns an Element, which goes into a container or is the
// content of a window. Lengths are logical pixels.

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/element.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"

namespace mimikit {

struct TextOptions {
  // Pixels per em. Without it, the size of the style.
  std::optional<float> size{};
  // 100 (thin) to 900 (black), as in OpenType and CSS.
  int weight = 400;
  // A color, or a signal, computed or function that gives one. Without it, the color of the style.
  std::optional<Prop<Color>> color{};
};

// Shows text, broken into lines at the width it gets. Every newline starts a new line. `text` is a
// string, or a signal, computed or function that the widget follows.
Element Text(Prop<std::string> text, TextOptions options = {});

struct ButtonOptions {
  // The text on the button: a string, or a signal, computed or function that gives one.
  Prop<std::string> label{};
  // Called for each click, on the UI thread.
  std::function<void()> on_click{};
  // A disabled button is greyed out, ignores input and cannot have the focus.
  Prop<bool> disabled{};
};

// A button with its label in the middle. It is clicked by a press and release of the primary
// pointer button on it, by Enter when the key goes down, or by Space when the key comes up, as
// in web browsers and most desktops. A press is given up, without a click, if the button is
// disabled or removed, or the window or (for Space) the button loses the focus, or the pointer
// leaves the window.
Element Button(ButtonOptions options);

struct TextFieldOptions {
  // The text, shown and written: every edit of the user sets it, and setting it changes the text.
  // Line breaks, tabs and control characters are not shown, and the signal keeps them until the
  // user edits.
  Signal<std::string> value{std::string()};
  // Shown while the field is empty.
  Prop<std::string> placeholder{};
  // Shows a dot for each letter. The text cannot be copied, and input methods are not told it.
  bool password = false;
  // A disabled field is greyed out, ignores input and cannot have the focus. It still follows
  // `value`.
  Prop<bool> disabled{};
  // Called for Enter, once for each press, on the UI thread.
  std::function<void()> on_submit{};
};

// A field for one line of text, that input methods can compose in. It is edited with the usual keys
// (Left, Right, Home, End, with Shift to select and Ctrl to go by word; Backspace, Delete; Ctrl+A,
// C, X, V, Z, and Ctrl+Y or Ctrl+Shift+Z to redo) and with the pointer (a click, a drag, a double
// click for a word, a triple one for everything). Tab moves the focus to it and selects all.
//
//   const ui::Signal<std::string> name{std::string()};
//   ui::TextField({.value = name, .placeholder = "Your name"})
Element TextField(TextFieldOptions options);

// Where the children of a Column or a Row go across it: horizontally in a Column, vertically in a
// Row.
enum class Align : uint8_t {
  kStart,  // Left or top.
  kCenter,
  kEnd,      // Right or bottom.
  kStretch,  // As wide as the Column, or as high as the Row.
};

// Where the children of a Column or a Row go along it, when they do not fill it: top to bottom in a
// Column, left to right in a Row.
enum class Justify : uint8_t { kStart, kCenter, kEnd };

struct FlexOptions {
  // The space between two children.
  float gap = 0;
  // The space around all children, on each side.
  float padding = 0;
  // Stretching is the default, as in CSS: the text of a Column then wraps at its width, and the
  // controls of a form line up on both sides.
  Align align = Align::kStretch;
  Justify justify = Justify::kStart;
};

namespace detail {

Element MakeColumn(FlexOptions options, std::vector<Element> children);
Element MakeRow(FlexOptions options, std::vector<Element> children);

template <typename... Children>
std::vector<Element> Collect(Children&&... children) {
  std::vector<Element> list;
  list.reserve(sizeof...(children));
  (list.push_back(std::forward<Children>(children)), ...);
  return list;
}

// The items of a For and their rows, whatever the types.
class KeyedRows {
 public:
  static constexpr std::size_t kNewRow = static_cast<std::size_t>(-1);

  KeyedRows() = default;
  KeyedRows(const KeyedRows&) = delete;
  KeyedRows& operator=(const KeyedRows&) = delete;
  virtual ~KeyedRows() = default;

  virtual bool is_constant() const = 0;
  // Reads the items, which subscribes the running effect to them, and matches them by key with the
  // rows of the last call. A row that stays gets its new item. Returns for each row of the new list
  // where it was in the old one, or kNewRow.
  virtual std::vector<std::size_t> Update() = 0;
  // Returns the element of the new row at `index`.
  virtual Element Build(std::size_t index) = 0;
};

Element MakeFor(std::unique_ptr<KeyedRows> rows);

template <typename T, typename KeyFunction, typename Builder>
class Rows final : public KeyedRows {
 public:
  Rows(Prop<std::vector<T>> items, KeyFunction key, Builder builder)
      : items_(std::move(items)), key_(std::move(key)), builder_(std::move(builder)) {}

  bool is_constant() const override { return items_.is_constant(); }

  std::vector<std::size_t> Update() override {
    std::vector<T> items = items_.get();
    const UntrackedScope untracked;
    // Where the row of a key is; kNewRow once an item has taken the key.
    std::unordered_map<Key, std::size_t> places;
    places.reserve(rows_.size() + items.size());
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      places.emplace(rows_[i].key, i);
    }
    std::vector<Row> next;
    std::vector<std::size_t> from;
    next.reserve(items.size());
    from.reserve(items.size());
    for (auto&& item : items) {
      Key key = std::invoke(key_, std::as_const(item));
      const auto [place, added] = places.try_emplace(key, kNewRow);
      if (added) {
        next.push_back({.key = std::move(key), .item = Signal<T>(std::move(item))});
      } else if (place->second != kNewRow) {
        next.push_back(rows_[place->second]);
        next.back().item.set(std::move(item));
      } else {
        continue;  // A second item with this key.
      }
      from.push_back(std::exchange(place->second, kNewRow));
    }
    rows_ = std::move(next);
    return from;
  }

  Element Build(std::size_t index) override { return std::invoke(builder_, rows_[index].item); }

 private:
  using Key = std::remove_cvref_t<std::invoke_result_t<KeyFunction&, const T&>>;

  struct Row {
    Key key;
    Signal<T> item;
  };

  Prop<std::vector<T>> items_;
  KeyFunction key_;
  Builder builder_;
  std::vector<Row> rows_;
};

// The std::vector that `items` of a For gives: that of a signal, a computed, a Prop or a function,
// or the vector itself.
template <typename Items>
auto ListOf(const Items& items) {
  if constexpr (requires { items.get(); }) {
    return std::type_identity<std::remove_cvref_t<decltype(items.get())>>{};
  } else if constexpr (std::invocable<const Items&>) {
    return std::type_identity<std::remove_cvref_t<std::invoke_result_t<const Items&>>>{};
  } else {
    return std::type_identity<Items>{};
  }
}

}  // namespace detail

// Shows what `builder` returns while `condition` is true: the content is built each time it becomes
// true, and destroyed, with its state, when it becomes false. `condition` is a bool, or a signal,
// computed or function that the widget follows. What `builder` reads is not followed.
//
// A Column or Row places the content as its own child, so a hidden If leaves no gap, and Grow works
// on the content; Grow on the If itself does nothing there. Elsewhere it is a Column without a gap.
//
//   ui::If([name] { return name.get().empty(); }, [] { return ui::Text("Type a name"); })
Element If(Prop<bool> condition, std::function<Element()> builder);

// Shows a row for each item of a list. `items` is a std::vector<T>, or a signal, computed, Prop or
// function that gives one and that the widget follows. `key(const T&)` returns what tells an item
// apart from the others: a value, not a reference into the item, that has == and std::hash.
// `builder(Signal<T>)` returns the Element of one row.
//
// A row lives as long as its key is in the list. It moves with its key, keeping its state and the
// focus, and when its item changes its signal is set, without building it again. (If T has no ==,
// the signal of every row is set whenever the list is read.) Of items with the same key only the
// first has a row. What `key` and `builder` read is not followed.
//
// Like those of an If, the rows are placed by the Column or Row around the For.
//
//   ui::For(files, [](const File& file) { return file.path; },
//           [](ui::Signal<File> file) {
//             return ui::Text([file] { return file.get().name; });
//           })
template <typename Items, typename KeyFunction, typename Builder,
          typename T = typename decltype(detail::ListOf(
            std::declval<const std::remove_cvref_t<Items>&>()))::type::value_type>
  requires std::constructible_from<Prop<std::vector<T>>, Items> &&
           std::invocable<KeyFunction&, const T&> &&
           std::is_invocable_r_v<Element, Builder&, Signal<T>>
Element For(Items&& items, KeyFunction key, Builder builder) {
  return detail::MakeFor(std::make_unique<detail::Rows<T, KeyFunction, Builder>>(
    std::forward<Items>(items), std::move(key), std::move(builder)));
}

// Places its children below each other. A child gets the height it needs, unless it was made to
// grow, see Grow. Children that do not fit reach past the bottom edge.
template <std::same_as<Element>... Children>
Element Column(FlexOptions options, Children... children) {
  return detail::MakeColumn(options, detail::Collect(std::move(children)...));
}

// Places its children beside each other, from left to right. A child gets the width it needs, but
// at most what the children before it left, unless it was made to grow, see Grow.
template <std::same_as<Element>... Children>
Element Row(FlexOptions options, Children... children) {
  return detail::MakeRow(options, detail::Collect(std::move(children)...));
}

// Lets `element` take the space that its siblings in a Column or a Row leave. Several growing
// children share it in proportion to their factors, whatever their contents need. A factor of 0 or
// less does not grow. Returns the same element.
Element Grow(Element element, float factor = 1);

// Shows `child` through a window that scrolls vertically, with the wheel, a touchpad, and while the
// focus is in it with Up, Down, Page Up, Page Down, Home and End. `child` gets the width of the
// Scroll and any height. Widgets that get the focus by Tab are scrolled into view. A thin indicator
// at the right shows the position when the child does not fit. A Scroll that does not fit and has
// nothing focusable in it can have the focus itself.
//
// A Scroll wants the size of its child. A Column lets its children be as high as they like, so
// there a Scroll must be wrapped in Grow to get only the height that is left.
Element Scroll(Element child);

}  // namespace mimikit

#endif  // MIMIKIT_WIDGETS_HPP_
