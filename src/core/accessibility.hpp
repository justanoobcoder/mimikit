#ifndef MIMIKIT_CORE_ACCESSIBILITY_HPP_
#define MIMIKIT_CORE_ACCESSIBILITY_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// What a window tells assistive technology, such as a screen reader, on every platform. The backend
// asks for the whole tree after a change and compares it with the one before. It asks for nothing
// while no assistive technology runs.

// What a widget is to assistive technology.
enum class Role : uint8_t {
  kGroup,  // Only holds others. Left out of the tree, unless it has a name.
  kText,
  kButton,
  kTextField,
  kList,
  kListItem,
  kDialog,
  kNotification,  // Told when it appears.
  kCheckbox,
  kSwitch,
  kSelect,
  kRadioGroup,
  kRadioButton,
  kSlider,
  kProgressBar,
  kImage,
  kMenu,
  kMenuItem,
  kSeparator,
  kScrollView,
  kLink,    // In a text, whose child it is, or a widget.
  kWindow,  // The top of each tree.
};

// Names a node for as long as it exists, among all windows of the process.
struct AccessibleId {
  uint64_t widget = 0;  // 0 for the window itself.
  // 0 for the widget, or 1 and up for something in it that is no widget, such as an item of a
  // Segmented or a link.
  uint32_t part = 0;

  bool operator==(const AccessibleId&) const = default;
};

// A number that the user reads or sets.
struct AccessibleValue {
  double now = 0;
  double min = 0;
  double max = 0;
  double step = 0;  // 0 for any value.

  bool operator==(const AccessibleValue&) const = default;
};

// Where a link is in the text of its parent, at 0 if that is no text, and where it goes.
struct AccessibleLink {
  TextRange range{};
  std::string target{};

  bool operator==(const AccessibleLink&) const = default;
};

// States that a node either has or does not have.
struct AccessibleStates {
  bool disabled = false;
  bool focusable = false;
  bool focused = false;  // Also while the window does not have the focus.
  bool checkable = false;
  bool checked = false;
  bool mixed = false;  // Neither checked nor not, as some of what it stands for is.
  bool selectable = false;
  bool selected = false;
  bool multiselectable = false;  // Several of its items can be selected.
  // The item where the keys of such a widget are, selected or not.
  bool current = false;
  bool expandable = false;  // It opens a popup.
  bool expanded = false;
  bool modal = false;
  bool editable = false;
  bool invalid = false;  // The app says that its text is wrong.
  bool multiline = false;
  bool password = false;  // Its text is secret, and nothing here holds it.
  bool visible = false;   // A part of it is seen in the window.

  bool operator==(const AccessibleStates&) const = default;
};

struct AccessibleNode {
  static constexpr size_t kNoParent = static_cast<size_t>(-1);

  AccessibleId id{};
  size_t parent = kNoParent;  // Its place in AccessibleTree::nodes, before that of this one.
  Role role = Role::kGroup;
  std::string name{};
  std::string description{};
  AccessibleStates states{};
  // Of a slider or a progress bar; none while the progress is unknown.
  std::optional<AccessibleValue> value{};
  Rect bounds{};               // In window coordinates, also where it is scrolled out of view.
  bool clickable = false;      // It takes AccessibleAction::kClick.
  bool has_menu = false;       // It takes AccessibleAction::kShowMenu.
  bool movable = false;        // It takes AccessibleAction::kMoveUp and kMoveDown.
  bool has_text = false;       // AccessibleSource::GetText answers for it.
  uint64_t text_revision = 0;  // Changes with the text, its selection or its cursor.
  std::optional<AccessibleLink> link{};  // Of a kLink.
  // For a row of a list, of which only some may be in the tree: its place among all, and how many
  // there are. -1 where that means nothing.
  int64_t index = -1;
  int64_t count = -1;

  bool operator==(const AccessibleNode&) const = default;
};

struct AccessibleTree {
  // Each after its parent, and siblings in reading order. The first is the window.
  std::vector<AccessibleNode> nodes{};
  bool active = false;  // The window has the keyboard focus.
};

// The text of a node, without a preedit. Offsets are bytes of UTF-8, as for an input method.
struct AccessibleText {
  std::string text{};
  TextSelection selection{};
};

// What assistive technology asks of a node.
struct AccessibleAction {
  enum class Kind : uint8_t {
    kClick,
    kFocus,
    kScrollTo,   // Shows the node in the views around it.
    kSetValue,   // To `value`.
    kSelect,     // Chooses an item of a list or a radio group. Where several can be selected,
                 // it is one more.
    kDeselect,   // Takes an item out of such a selection.
    kSelectAll,  // Of the items of such a widget.
    kClearSelection,
    kSetSelection,  // Of the text, to `selection`.
    kReplaceText,   // Puts `text` in the place of `range`, as an edit by the user.
    kSetText,       // Likewise, in the place of the whole text.
    kShowMenu,      // Opens the context menu, which may turn out to be empty.
    kMoveUp,        // Moves the row of a list that the node is for by one place.
    kMoveDown,
    kCopyText,   // Puts `range` of the text on the clipboard.
    kCutText,    // Likewise, and removes it from the text.
    kPasteText,  // Focuses the text and puts the clipboard in at the start of `range`, a bit later.
  };

  Kind kind = Kind::kClick;
  double value = 0;
  TextSelection selection{};
  TextRange range{};
  std::string text{};
};

// The content of a window, as assistive technology reads and uses it. UI thread only. A node may be
// gone by the time it is asked for, so every call copes with an id that names none.
class AccessibleSource {
 public:
  AccessibleSource() = default;
  AccessibleSource(const AccessibleSource&) = delete;
  AccessibleSource& operator=(const AccessibleSource&) = delete;
  virtual ~AccessibleSource() = default;

  // Costs time for each widget, so ask only while somebody reads it.
  virtual AccessibleTree GetAccessibleTree() const = 0;
  // Empty for a node without text, and for a password.
  virtual std::optional<AccessibleText> GetAccessibleText(AccessibleId id) const = 0;
  // Returns where the letters of `range` are, in window coordinates, or an empty rectangle.
  virtual Rect GetAccessibleTextBounds(AccessibleId id, TextRange range) const = 0;
  // Returns the line on the screen that holds `offset`, with the newline that ends it, or an empty
  // range. A text that wraps has more of them than paragraphs.
  virtual TextRange GetAccessibleLine(AccessibleId id, size_t offset) const = 0;
  // Returns the offset of the letter at `point`, in window coordinates; none beside the text.
  virtual std::optional<size_t> GetAccessibleOffsetAt(AccessibleId id, Point point) const = 0;
  // Does what the user could do now: nothing to a disabled node or one behind a dialog. Returns
  // whether it was done.
  virtual bool Perform(AccessibleId id, const AccessibleAction& action) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_ACCESSIBILITY_HPP_
