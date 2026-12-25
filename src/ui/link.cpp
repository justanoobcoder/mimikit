#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/context_menu.hpp"
#include "ui/follow.hpp"
#include "ui/one_child.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/tooltip.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its one child as a link. Not a Pressable, as Space does not open a link and a press does not
// show.
class LinkWidget final : public OneChild<MenuOwner> {
 public:
  LinkWidget(LinkOptions options, Element child)
      : OneChild(std::move(child), Role::kGroup),
        on_link_(std::move(options.on_link)),
        link_tooltip_(std::move(options.link_tooltip)) {
    name_.Start(*this, std::move(options.accessible_name));
    Follow(target_effect_, std::move(options.link), [this](std::string value) {
      if (value != target_) {
        SetTarget(std::move(value));
      }
    });
  }

  bool only_places() const override { return !leads(); }
  bool focusable() const override { return leads(); }
  bool has_context_menu() const override { return leads(); }
  CursorShape cursor(Point /*point*/) const override {
    return leads() ? CursorShape::kPointer : CursorShape::kDefault;
  }
  Widget* HitTest(Point point) override {
    if (!leads()) {
      return OneChild::HitTest(point);
    }
    return Contains(bounds(), point) ? this : nullptr;
  }

  std::optional<LinkSpot> LinkSpotAt(Point /*point*/) const override {
    return leads() ? std::optional(LinkSpot{.target = target_, .area = bounds()}) : std::nullopt;
  }
  std::unique_ptr<Widget> TooltipOfLink(const std::string& target) const override {
    return MakeLinkTooltip(link_tooltip_, target);
  }

  void OnPointer(const PointerEvent& event) override {
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary) {
      armed_ = leads();
    } else if (event.action == PointerAction::kLeave) {
      armed_ = false;
    } else if (event.action == PointerAction::kRelease && primary && std::exchange(armed_, false) &&
               hovered_) {
      Open();
    }
  }

  void OnHover(bool hovered) override { hovered_ = hovered; }

  bool OnKey(const KeyEvent& event) override {
    if (!leads() || !event.pressed || event.key != Key::kEnter || event.modifiers.shift ||
        HasCommandModifier(event.modifiers)) {
      return false;
    }
    if (!event.repeated) {
      Open();
    }
    return true;
  }

  void OnFocusChange(bool /*focused*/, bool ring) override {
    if (ring != ring_) {
      ring_ = ring;
      RequestPaint();
    }
  }

  // The menu of the link comes before that of a ContextMenu around it, as for a text.
  bool OnContextMenu(ContextRequest& request) override {
    if (!leads()) {
      return false;
    }
    OpenMenu(
      {{.label = FindRoot()->text_menu().copy_link,
        .on_click = [this, link = target_] { SetClipboard(ClipboardKind::kClipboard, link); }}},
      request.anchor);
    return true;
  }

  void Paint(Painter& painter) override {
    OneChild::Paint(painter);
    if (ring_) {
      painter.DrawRingAround(bounds(), style::kLinkRingRadius);
    }
  }

  void Describe(AccessibleNode& node) const override {
    if (!leads()) {
      return;
    }
    node.role = Role::kLink;
    node.name = name_.text();
    node.clickable = true;
    node.link = AccessibleLink{.target = target_};
  }

  bool OnAction(const AccessibleAction& action) override {
    if (!leads() || action.kind != AccessibleAction::Kind::kClick) {
      return false;
    }
    Open();
    return true;
  }

 private:
  // Whether it is a link now, and not only its child.
  bool leads() const { return on_link_ != nullptr && !target_.empty(); }

  void SetTarget(std::string target) {
    target_ = std::move(target);
    armed_ = false;  // The press was for another one.
    if (!leads()) {
      DropInput();
    }
    RequestPaint();  // The cursor and the tooltip may be others.
  }

  void Open() const {
    // The handler may change the link.
    const std::string target = target_;
    on_link_(target);
  }

  const std::function<void(const std::string&)> on_link_;
  const LinkTooltip link_tooltip_;
  std::string target_;
  bool hovered_ = false;
  bool armed_ = false;  // The primary pointer button went down on it.
  bool ring_ = false;
  AccessibleName name_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> target_effect_;
};

}  // namespace

Element Link(LinkOptions options, Element child) {
  return Element(std::make_unique<LinkWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
