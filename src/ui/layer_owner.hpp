#ifndef MIMIKIT_UI_LAYER_OWNER_HPP_
#define MIMIKIT_UI_LAYER_OWNER_HPP_

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/signal.hpp"
#include "ui/root.hpp"
#include "ui/widget.hpp"

namespace mimikit {

enum class LayerKind : uint8_t {
  kModal,  // Takes all input, see Root::OpenLayer.
  kCard,   // Takes only the pointer, see Root::OpenCard.
};

// A `Base` that has a tree of its own shown over the others while a signal is true. The tree is
// made each time that it opens, and destroyed when it closes.
template <std::derived_from<Widget> Base>
class LayerOwner : public Base {
 protected:
  // `args` are those of the constructor of Base.
  template <typename... Args>
  explicit LayerOwner(Args&&... args) : Base(std::forward<Args>(args)...) {}

  // For the end of the constructor. `make` returns the top of the tree, and what it reads is not
  // followed.
  void Start(const Signal<bool>& open, LayerKind kind,
             std::function<std::unique_ptr<Widget>()> make) {
    kind_ = kind;
    effect_.emplace([this, open, make = std::move(make)] {
      const bool shown = open.get();
      const detail::UntrackedScope untracked;
      Show(shown, make);
    });
  }

  void OnAttach(Root& root) override {
    if (layer_ != nullptr) {
      Open(root);
    }
  }

  // The top of the tree, or null while it is closed.
  Widget* layer() const { return layer_.get(); }

 private:
  void Show(bool shown, const std::function<std::unique_ptr<Widget>()>& make) {
    if (shown == (layer_ != nullptr)) {
      return;
    }
    Root* const root = this->FindRoot();
    if (!shown) {
      if (root != nullptr) {
        root->Detach(*layer_);
      }
      layer_.reset();
      return;
    }
    layer_ = make();
    if (root != nullptr) {
      Open(*root);
    }
  }

  void Open(Root& root) {
    if (kind_ == LayerKind::kModal) {
      root.OpenLayer(*layer_, *this);
    } else {
      root.OpenCard(*layer_, *this);
    }
  }

  LayerKind kind_ = LayerKind::kModal;
  std::unique_ptr<Widget> layer_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_LAYER_OWNER_HPP_
