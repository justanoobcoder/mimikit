#ifndef MIMIKIT_UI_WIDGET_HPP_
#define MIMIKIT_UI_WIDGET_HPP_

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace mimikit {

class Root;

inline constexpr float kUnbounded = std::numeric_limits<float>::infinity();

// The sizes a widget may take. `min` is finite and not above `max`.
struct Constraints {
  Size min{};
  Size max{.width = kUnbounded, .height = kUnbounded};

  bool operator==(const Constraints&) const = default;
};

// What layout needs from the window. Building a tree needs none of it.
struct LayoutContext {
  Shaper& shaper;
  std::optional<Error> error{};  // What went wrong in a widget, for the Root to report.
};

// What a widget is to assistive technology.
enum class Role : uint8_t { kGroup, kText };

// A node of the UI tree. A widget owns its children and its effects. UI thread only.
//
// A change asks for what it needs: RequestLayout when a size may change, RequestPaint when only the
// look does. Both do no harm in a tree that no Root shows.
class Widget {
 public:
  Widget(const Widget&) = delete;
  Widget& operator=(const Widget&) = delete;
  virtual ~Widget() = default;

  // Unique among all widgets of the process, and the same for the life of the widget.
  uint64_t id() const { return id_; }
  Role role() const { return role_; }
  Widget* parent() const { return parent_; }
  std::span<const std::unique_ptr<Widget>> children() const { return children_; }
  // The share of the free space that a Column or Row gives the widget; 0 to not grow.
  float grow() const { return grow_; }
  void set_grow(float grow) { grow_ = grow; }
  // Where Arrange put the widget, in window coordinates.
  const Rect& bounds() const { return bounds_; }
  // Makes this the top of the tree that `root` shows, which must outlive the widget.
  void set_root(Root* root) { root_ = root; }

  // Returns the size the widget takes within `constraints`. Kept until the next RequestLayout.
  Size Measure(const Constraints& constraints, LayoutContext& context);
  // Gives the widget its place, and arranges its children in it. Does nothing if neither the place
  // nor anything in the widget changed. A widget must arrange all of its children.
  void Arrange(const Rect& rect, LayoutContext& context);
  // Draws the widget and its children, after Arrange.
  virtual void Paint(Painter& painter);

  // Forgets the measurements of this widget and of those above it, and asks for a new frame.
  void RequestLayout();
  // Asks for a new frame.
  void RequestPaint();

 protected:
  explicit Widget(Role role);

  // Adds a child after the others.
  void Append(std::unique_ptr<Widget> child);

  // Returns the size the widget would like. Measure limits it to the constraints.
  virtual Size OnMeasure(const Constraints& constraints, LayoutContext& context) = 0;
  // Arranges the children within bounds().
  virtual void OnArrange(LayoutContext& /*context*/) {}

 private:
  struct Measurement {
    Constraints constraints{};
    Size size{};
  };

  const uint64_t id_;
  const Role role_;
  Widget* parent_ = nullptr;
  Root* root_ = nullptr;  // Only set on the top of a tree.
  float grow_ = 0;
  Rect bounds_{};
  bool needs_layout_ = true;
  std::vector<Measurement> measurements_;  // The latest ones, the oldest first.
  std::vector<std::unique_ptr<Widget>> children_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_WIDGET_HPP_
