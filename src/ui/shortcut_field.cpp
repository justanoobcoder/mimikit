#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr int kTextWeight = 600;

// The name of a key on a label: "K", "F5", "Space".
std::string KeyName(const std::string& key) {
  if (key == " ") {
    return "Space";
  }
  if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') {
    return {static_cast<char>(key[0] - 'a' + 'A')};
  }
  return key;
}

std::string Label(const Shortcut& shortcut) {
  std::string label;
  for (const auto& [held, name] :
       {std::pair{shortcut.control, "Ctrl + "}, std::pair{shortcut.alt, "Alt + "},
        std::pair{shortcut.shift, "Shift + "}, std::pair{shortcut.super, "Super + "}}) {
    if (held) {
      label += name;
    }
  }
  return label + KeyName(shortcut.key);
}

class ShortcutFieldWidget : public Pressable {
 public:
  explicit ShortcutFieldWidget(ShortcutFieldOptions options)
      : Pressable(Role::kButton, std::move(options.disabled)), value_(std::move(options.value)) {
    FollowName(std::move(options.accessible_name));
    Append(Text(
             [value = value_, recording = recording_, prompt = std::move(options.prompt),
              placeholder = std::move(options.placeholder)] {
               if (recording.get()) {
                 return prompt.get();
               }
               const std::optional<Shortcut> shortcut = value.get();
               return shortcut ? Label(*shortcut) : placeholder.get();
             },
             {.weight = kTextWeight, .max_lines = 1})
             .Take());
  }

  bool OnKey(const KeyEvent& event) override {
    if (!recording_.Peek()) {
      return Pressable::OnKey(event);
    }
    // Every key is for the recording, so that Escape does not also close a dialog.
    if (!event.pressed) {
      return true;
    }
    if (event.key == Key::kEscape) {
      SetRecording(false);
      return true;
    }
    const bool function_key = event.symbol.size() > 1 && event.symbol[0] == 'F';
    if (!event.symbol.empty() && (function_key || HasCommandModifier(event.modifiers))) {
      value_.set(Shortcut{.control = event.modifiers.control,
                          .alt = event.modifiers.alt,
                          .shift = event.modifiers.shift,
                          .super = event.modifiers.super,
                          .key = event.symbol});
      SetRecording(false);
    }
    return true;
  }

  void OnFocusChange(bool focused, bool ring) override {
    Pressable::OnFocusChange(focused, ring);
    if (!focused) {
      SetRecording(false);
    }
  }

  // Tab came back to the only widget that can have the focus.
  void OnTabFocus() override { SetRecording(false); }

  // A name from the app hides what is shown, which else is the name.
  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    if (!node.name.empty()) {
      node.description = children()[0]->accessible_text()->text();
    }
  }

  // Only a field with the focus records.
  bool OnAction(const AccessibleAction& action) override {
    if (action.kind == AccessibleAction::Kind::kClick) {
      TakeFocus();
    }
    return Pressable::OnAction(action);
  }

  // For Shift+F10.
  bool takes_menu_keys() const override { return recording_.Peek(); }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const bool marked = look().ring || recording_.Peek();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kFieldRadius,
                      .fill = Fill(theme),
                      .border_width = marked ? style::kRingWidth : style::kFieldBorderWidth,
                      .border_color = marked ? theme.ring : theme.field_border});
    const Color outer = painter.text_color();
    if (look().state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    } else if (recording_.Peek() || !value_.Peek()) {
      painter.set_text_color(theme.placeholder);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

 protected:
  void OnClick() override {
    // Tab may have moved the focus while the pointer was held down, and then no key comes here.
    if (HasFocusWithin()) {
      SetRecording(true);
    }
  }
  bool clicks_on_enter() const override { return true; }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    return {
      .width = style::kFieldWidth,
      .height = MeasureText(style::kFieldWidth, context).height + (2 * style::kFieldPaddingY)};
  }

  float OnMinWidth(LayoutContext& /*context*/) override { return style::kFieldMinWidth; }

  void OnArrange(LayoutContext& context) override {
    const Size text = MeasureText(bounds().width, context);
    children()[0]->Arrange({.x = bounds().x + ((bounds().width - text.width) / 2),
                            .y = bounds().y + ((bounds().height - text.height) / 2),
                            .width = text.width,
                            .height = text.height},
                           context);
  }

 private:
  void SetRecording(bool recording) {
    if (recording != recording_.Peek()) {
      recording_.set(recording);
      RequestPaint();
    }
  }

  // One line, within the padding of a field of `width`.
  Size MeasureText(float width, LayoutContext& context) const {
    return children()[0]->Measure(
      {.max = {.width = std::max(width - (2 * style::kFieldPaddingX), 0.0F), .height = kUnbounded}},
      context);
  }

  Color Fill(const Theme& theme) const {
    switch (look().state) {
      case State::kNormal:
        break;
      case State::kHovered:
        return theme.button_hovered;
      case State::kPressed:
        return theme.button_pressed;
      case State::kDisabled:
        return theme.button_disabled;
    }
    return theme.field;
  }

  const Signal<std::optional<Shortcut>> value_;
  // Only set by SetRecording.
  const Signal<bool> recording_{false};
};

}  // namespace

Element ShortcutField(ShortcutFieldOptions options) {
  return Element(std::make_unique<ShortcutFieldWidget>(std::move(options)));
}

}  // namespace mimikit
