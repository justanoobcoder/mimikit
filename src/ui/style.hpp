#ifndef MIMIKIT_UI_STYLE_HPP_
#define MIMIKIT_UI_STYLE_HPP_

// The sizes of the widgets; their colors are in theme.hpp.
namespace mimikit::style {

inline constexpr float kTextSize = 14;  // Pixels per em.

inline constexpr float kButtonRadius = 6;
// Around the label.
inline constexpr float kButtonPaddingX = 14;
inline constexpr float kButtonPaddingY = 6;

inline constexpr float kFieldRadius = 6;
inline constexpr float kFieldBorderWidth = 1;
// Around the text.
inline constexpr float kFieldPaddingX = 8;
inline constexpr float kFieldPaddingY = 6;
inline constexpr float kFieldWidth = 200;    // Unless the layout says otherwise.
inline constexpr float kCaretWidth = 1;      // At least one physical pixel.
inline constexpr float kUnderlineWidth = 1;  // Of a preedit.

// Of the focus ring, which is inside the bounds of its widget.
inline constexpr float kRingWidth = 2;

// How far Up and Down scroll.
inline constexpr float kScrollLine = 40;
// The indicator of the position of a Scroll, at its right edge.
inline constexpr float kScrollbarWidth = 4;
inline constexpr float kScrollbarMargin = 2;  // Around it.
inline constexpr float kScrollbarMinLength = 24;

// The size of a ListView where the layout sets no limit.
inline constexpr float kListWidth = 200;
inline constexpr float kListHeight = 240;

inline constexpr float kDialogRadius = 10;
inline constexpr float kDialogBorderWidth = 1;
inline constexpr float kDialogPadding = 16;
inline constexpr float kDialogGap = 12;  // Between the title and the content.
// What is left of the window around a dialog that fills it.
inline constexpr float kDialogMargin = 16;
inline constexpr float kDialogMinWidth = 280;
inline constexpr float kDialogTitleSize = 16;

}  // namespace mimikit::style

#endif  // MIMIKIT_UI_STYLE_HPP_
