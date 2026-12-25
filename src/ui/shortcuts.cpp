#include "mimikit/shortcut.hpp"

#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/widgets.hpp"
#include "ui/one_child.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its one child, with shortcuts that the Root runs.
class ShortcutsWidget final : public OneChild<Widget> {
 public:
  ShortcutsWidget(ShortcutsOptions options, Element child)
      : OneChild(std::move(child), Role::kGroup),
        shortcuts_(std::move(options.shortcuts)),
        keep_plain_keys_(options.keep_plain_keys) {}

  bool only_places() const override { return true; }
  std::span<const WindowShortcut> shortcuts() const override { return shortcuts_; }
  bool OnKey(const KeyEvent& event) override {
    return keep_plain_keys_ && event.pressed && !HasCommandModifier(event.modifiers);
  }

 private:
  const std::vector<WindowShortcut> shortcuts_;
  const bool keep_plain_keys_;
};

}  // namespace

Element Shortcuts(ShortcutsOptions options, Element child) {
  return Element(std::make_unique<ShortcutsWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
