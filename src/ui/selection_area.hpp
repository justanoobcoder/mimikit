#ifndef MIMIKIT_UI_SELECTION_AREA_HPP_
#define MIMIKIT_UI_SELECTION_AREA_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/text_input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_editor.hpp"
#include "ui/follow_color.hpp"
#include "ui/one_child.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// A text that can be selected, as the SelectionArea around it sees it. UI thread only.
class AreaText {
 public:
  AreaText() = default;
  AreaText(const AreaText&) = delete;
  AreaText& operator=(const AreaText&) = delete;
  virtual ~AreaText() = default;

  virtual const Widget& widget() const = 0;
  // Has the text and the part of the selection that is in it.
  virtual TextEditor& editor() = 0;
  // Returns the caret offset nearest to `point`, in the window.
  virtual size_t OffsetAtWindow(Point point) const = 0;
};

// What a selection grows by.
enum class SelectionUnit : uint8_t { kLetters, kWords, kParagraphs };

// The widget of a SelectionArea: one selection over the texts in it, in the order of the tree. The
// texts tell it what the user does. It only keeps where the selection starts and ends, by the ids
// of the texts, and gives each its part, which that paints and tells assistive technology of.
class SelectionAreaWidget final : public OneChild<Widget> {
 public:
  SelectionAreaWidget(SelectionAreaOptions options, Element child)
      : OneChild(std::move(child), Role::kGroup) {
    FollowColor(*this, color_effect_, std::move(options.color), color_);
  }

  // Selects from `offset` in `text`, with nothing selected yet but the word or paragraph there.
  void Start(AreaText& text, size_t offset, SelectionUnit unit);
  // Moves the end of the selection to `offset` in `text`, by letters from now on.
  void Extend(AreaText& text, size_t offset);
  // Moves the end to what is nearest to `point`, in the window. Until EndDrag it stays there while
  // the views around the texts scroll. `pressed` is the text that has the pointer. Does nothing
  // once the selection is gone, as when one of its texts has changed.
  void Drag(const AreaText& pressed, Point point);
  void EndDrag() { drag_.reset(); }
  // Moves the end as a key does, into the next text at the end of one. `focused` has the focus.
  void Move(AreaText& focused, CaretMotion motion);
  void SelectAll();
  // Selects this in `text`, and nothing in the others.
  void Select(AreaText& text, TextSelection selection);
  void Clear();
  // Whether the selection starts, ends or goes on in `text`.
  bool Holds(AreaText& text) const;
  // What is selected, with a line break after each text but the last. Empty if nothing is.
  std::string SelectedText();

  // Whether the selection is shown: while one of the texts has the focus of the window.
  bool shows() const { return shows_; }
  void set_shows(bool shows);
  // That of SelectionAreaOptions.
  const std::optional<ThemedColor>& color() const { return color_; }

  SelectionAreaWidget* selection_area() override { return this; }
  bool scrolls_at_edges() const override { return drag_ && anchor_; }
  bool scrolls_only_past_edges() const override { return true; }
  void Paint(Painter& painter) override;

 protected:
  void OnArrange(LayoutContext& context) override;

 private:
  struct Spot {
    uint64_t text = 0;  // The id of its widget.
    size_t offset = 0;
  };
  struct PointerDrag {
    uint64_t pressed = 0;
    Point point{};
  };

  // The texts in the area, but not in one inside of it.
  std::vector<AreaText*> Texts();
  // Makes the start of the selection that of the whole word or paragraph there, and goes on by
  // letters. For a selection that is there.
  void GoOnByLetters(const std::vector<AreaText*>& texts);
  // Moves the end to what is nearest to the pointer of the drag.
  void FollowDrag();
  // Gives each text its part. Clears all if the text of an end is gone, or if a ListView leaves out
  // rows between the ends: a copy would have a gap that nobody sees. Asks for no frame, as it is
  // also called for one.
  void Apply();

  // Both or neither.
  std::optional<Spot> anchor_;
  std::optional<Spot> cursor_;
  SelectionUnit unit_ = SelectionUnit::kLetters;
  std::optional<PointerDrag> drag_;
  bool shows_ = false;
  std::optional<ThemedColor> color_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> color_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_SELECTION_AREA_HPP_
