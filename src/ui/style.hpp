#ifndef MIMIKIT_UI_STYLE_HPP_
#define MIMIKIT_UI_STYLE_HPP_

// The sizes of the widgets; their colors are in theme.hpp.
namespace mimikit::style {

inline constexpr float kTextSize = 14;  // Pixels per em.

inline constexpr float kButtonRadius = 6;
// Around the label.
inline constexpr float kButtonPaddingX = 14;
inline constexpr float kButtonPaddingY = 6;
// The icon of a Button or a menu item, and the space between it and the label.
inline constexpr float kIconSize = 16;
inline constexpr float kIconGap = 6;

inline constexpr float kBoxBorderWidth = 1;

inline constexpr float kFieldRadius = 6;
inline constexpr float kFieldBorderWidth = 1;
// Around the text.
inline constexpr float kFieldPaddingX = 8;
inline constexpr float kFieldPaddingY = 6;
// The hint of a field: its text, and the space between that and its frame.
inline constexpr float kFieldHintSize = 11;
inline constexpr float kFieldHintPaddingX = 5;
inline constexpr float kFieldHintPaddingY = 1;
inline constexpr float kFieldHintRadius = 4;
inline constexpr float kFieldWidth = 200;    // Unless the layout says otherwise.
inline constexpr float kFieldMinWidth = 80;  // In a Row that is short of room, also of a Select,
                                             // a Slider and a ProgressBar.
inline constexpr float kCaretWidth = 1;      // At least one physical pixel.
inline constexpr float kUnderlineWidth = 1;  // Of a preedit.
// The lines of a RichText, in sizes of its letters: how thick they are, how far below the baseline
// one under the letters starts, and how far above it one across them does.
inline constexpr float kTextLineWidth = 1.0F / 14;
inline constexpr float kUnderlineDrop = 0.1F;
inline constexpr float kStrikethroughRise = 0.3F;
inline constexpr float kLinkRingRadius = 2;

// Of the focus ring, which is inside the bounds of its widget.
inline constexpr float kRingWidth = 2;

// The box of a Checkbox and the pill of a Switch. They and the space around them are multiples of
// 4, so that they are whole pixels at a scale of 1.25.
inline constexpr float kCheckboxSize = 16;
inline constexpr float kCheckboxRadius = 4;
inline constexpr float kTickWidth = 2;
inline constexpr float kSwitchWidth = 40;
inline constexpr float kSwitchHeight = 20;
inline constexpr float kSwitchKnobInset = 2;
inline constexpr float kToggleRingGap = 2;  // Between them and their focus ring.
inline constexpr float kToggleRingSpace = kToggleRingGap + kRingWidth;  // Around them, for it.
inline constexpr float kToggleLabelGap = 4;                             // After the focus ring.

// A Segmented: the space around the text of a segment, between two of them, and between them and
// the frame, in which the focus ring goes.
inline constexpr float kSegmentPaddingX = 12;
inline constexpr float kSegmentPaddingY = 4;
inline constexpr float kSegmentGap = 2;
inline constexpr float kSegmentInset = 3;
inline constexpr float kSegmentRadius = 6;

// An item of a ChoiceGrid: the line that marks it, between that and the content, and between the
// content and the name.
inline constexpr float kChoiceLineWidth = 2;
inline constexpr float kChoiceLineGap = 2;
inline constexpr float kChoiceInset = kChoiceLineWidth + kChoiceLineGap;
inline constexpr float kChoiceNameGap = 6;

// A Slider. The knob and the space around it are multiples of 4, as for a Switch.
inline constexpr float kSliderKnobSize = 16;
inline constexpr float kSliderWidth = 200;       // Unless the layout says otherwise.
inline constexpr float kProgressBarWidth = 200;  // Unless the layout says otherwise.
inline constexpr float kSliderMarkSize = 2;      // The dot of a step, on the track.
inline constexpr float kSliderMarkDistance = 8;  // At least, between the middles of two.
// Of a Slider and a ProgressBar.
inline constexpr float kTrackHeight = 4;

// How far Up and Down scroll.
inline constexpr float kScrollLine = 40;
// The indicator of the position of a Scroll, at its right edge.
inline constexpr float kScrollbarWidth = 4;
inline constexpr float kScrollbarMargin = 2;  // Around it.
inline constexpr float kScrollbarMinLength = 24;
inline constexpr float kScrollbarActiveWidth = 8;  // While the pointer is on it or drags it.
// Of the strip that takes the pointer: beside the indicator, and elsewhere. Only the indicator has
// the size that WCAG asks of a target, as dragging it does all that a press on the rest does, and
// the strip takes the pointer from the content.
inline constexpr float kScrollbarGrabWidth = 24;
inline constexpr float kScrollbarHitWidth = 12;

// Around the text of an item in a popup, and around all of them.
inline constexpr float kOptionPadding = 6;
inline constexpr float kPopupPadding = 4;
inline constexpr float kPopupMaxHeight = 300;
// Of a context menu, and of the line between its groups with the space around it. A Separator is as
// thick.
inline constexpr float kMenuMinWidth = 120;
inline constexpr float kMenuMaxWidth = 320;
inline constexpr float kSeparatorHeight = 9;
inline constexpr float kMenuShortcutGap = 24;  // At least, between a label and its shortcut.
inline constexpr float kSeparatorWidth = 1;
// Half of the width of the arrow of a Select or a MenuButton, and its height.
inline constexpr float kArrowSize = 4;
inline constexpr float kArrowWidth = 1.5F;
inline constexpr float kArrowGap = 6;  // After the label of a MenuButton.

// Of a Tooltip: the width it wraps at, the space around its text and between it and its widget.
inline constexpr float kTooltipMaxWidth = 280;
inline constexpr float kTooltipPaddingX = 8;
inline constexpr float kTooltipPaddingY = 4;
inline constexpr float kTooltipGap = 4;
// Of that of a link, which may come from anybody: the most lines, and the bytes of the link that
// are shown, which fill more lines than that.
inline constexpr int kLinkTooltipLines = 8;
inline constexpr size_t kLinkTooltipBytes = 2000;

// How much of the text color lies on the row of a ListView under the pointer. Not
// Theme::hovered_row, which is opaque and does not show on every background that a list may have,
// such as that of a sidebar. With more, secondary text on a light sidebar gets hard to read.
inline constexpr float kHoveredRowPart = 0.05F;
// Of the selected row of a ListView with RowStyle::kRounded or kSidebar, and the one under the
// pointer: its corners and the space between two such rows, and for kSidebar the bar at the left of
// the selected one.
inline constexpr float kRoundedRowRadius = 8;
inline constexpr float kRoundedRowGap = 4;
inline constexpr float kSidebarBarInset = 8;
inline constexpr float kSidebarBarWidth = 3;
inline constexpr float kSidebarBarHeight = 16;

// Of a row that is dragged out of a Reorderable, and its shadow, which is a little below it.
inline constexpr float kLiftedRadius = 8;
inline constexpr float kLiftedShadowBlur = 16;
inline constexpr float kLiftedShadowDrop = 4;

// Of a SidePanel that floats: the space around it, its corners and its shadow.
inline constexpr float kFloatingPanelMargin = 6;
inline constexpr float kFloatingPanelRadius = 10;
inline constexpr float kFloatingShadowBlur = 16;

// Of the actions beside a Swipeable: each one, the space around its label, between the icon and the
// label, and before each action.
inline constexpr float kSwipeActionMinWidth = 72;
inline constexpr float kSwipeActionPadding = 8;
inline constexpr float kSwipeActionLabelSize = 11;
inline constexpr float kSwipeActionLabelGap = 4;
inline constexpr float kSwipeActionGap = 6;
inline constexpr float kSwipeActionRadius = 10;

// The size of a ListView where the layout sets no limit.
inline constexpr float kListWidth = 200;
inline constexpr float kListHeight = 240;

inline constexpr float kDialogRadius = 10;
inline constexpr float kDialogBorderWidth = 1;
inline constexpr float kDialogGap = 12;  // Between the title and the content.
// What is left of the window around a dialog that fills it.
inline constexpr float kDialogMargin = 16;
inline constexpr float kDialogMinWidth = 280;
inline constexpr float kDialogTitleSize = 16;

// Of a Popover: what is left of the window around it, the space to its anchor, its shadow, and how
// long it stays beside an anchor that leaves less room than that, which it then covers.
inline constexpr float kPopoverMargin = 8;
inline constexpr float kPopoverGap = 4;
inline constexpr float kPopoverShadowBlur = 12;
inline constexpr float kPopoverLeastRoom = 96;

// Of a toast: the space around it, that inside of it and before its button, its corners, its shadow
// and how wide it is at most.
inline constexpr float kToastMargin = 16;
inline constexpr float kToastPadding = 12;
inline constexpr float kToastGap = 16;
inline constexpr float kToastRadius = 10;
inline constexpr float kToastShadowBlur = 16;
inline constexpr float kToastMaxWidth = 480;

// How far the pointer moves before a press is a drag.
inline constexpr float kDragThreshold = 3;

// The title bar of a window: its buttons and the space between them, which is also left at the
// right, their icons, and the least space beside the title.
inline constexpr float kTitleBarHeight = 36;
inline constexpr float kTitleButtonSize = 28;
inline constexpr float kTitleButtonGap = 4;
inline constexpr float kTitleIconSize = 10;
inline constexpr float kTitleIconWidth = 1.5F;
inline constexpr float kTitlePaddingX = 8;
// All that its three buttons take.
inline constexpr float kTitleBarMinWidth =
  (3 * (kTitleButtonSize + kTitleButtonGap)) + kTitleButtonGap;
// How far from an edge of a window with a title bar a press resizes it, and how far along the
// edges from a corner it resizes both.
inline constexpr float kResizeZone = 5;
inline constexpr float kResizeCornerZone = 16;

// How much longer than the room what is placed side by side may be before something gives way, such
// as the children of a Row, which then shrink, so that rounding changes nothing that fits.
inline constexpr float kFitTolerance = 1.0F / 64;

}  // namespace mimikit::style

#endif  // MIMIKIT_UI_STYLE_HPP_
