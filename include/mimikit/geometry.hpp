#ifndef MIMIKIT_GEOMETRY_HPP_
#define MIMIKIT_GEOMETRY_HPP_

namespace mimikit {

// Lengths and positions are logical pixels, with y growing downwards. Only the renderer converts
// them to physical pixels.

struct Point {
  float x = 0;
  float y = 0;

  bool operator==(const Point&) const = default;
};

struct Size {
  float width = 0;
  float height = 0;

  bool operator==(const Size&) const = default;
};

struct Rect {
  float x = 0;
  float y = 0;
  float width = 0;
  float height = 0;

  bool operator==(const Rect&) const = default;
};

// Returns whether `rect` covers no area.
bool IsEmpty(const Rect& rect);

// Returns whether `point` is inside `rect`. The right and bottom edges are outside, so rectangles
// that share an edge never both contain a point.
bool Contains(const Rect& rect, Point point);

// Returns the area covered by both rectangles, or an empty `Rect` if they do not overlap.
Rect Intersect(const Rect& a, const Rect& b);

// Returns the smallest rectangle that covers both. Empty rectangles are ignored.
Rect Unite(const Rect& a, const Rect& b);

}  // namespace mimikit

#endif  // MIMIKIT_GEOMETRY_HPP_
