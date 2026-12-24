#include "image/svg_arcs.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <optional>
#include <utility>

#include "image/svg_styles.hpp"

namespace mimikit {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// Takes digits as plutovg does, with its rounding, and adds them to `value`.
float TakeDigits(std::string_view& text, float value, float* divisor = nullptr) {
  for (; !text.empty() && IsDigit(text.front()); text.remove_prefix(1)) {
    value = (10.0F * value) + static_cast<float>(text.front() - '0');
    if (divisor != nullptr) {
      *divisor *= 10.0F;
    }
  }
  return value;
}

// Takes a number as plutovg_parse_number does.
std::optional<float> TakeNumber(std::string_view& text) {
  const bool negative = text.starts_with('-');
  if (negative || text.starts_with('+')) {
    text.remove_prefix(1);
  }
  if (text.empty() || (text.front() != '.' && !IsDigit(text.front()))) {
    return std::nullopt;
  }
  float number = TakeDigits(text, 0);
  if (Skip(text, ".")) {
    if (text.empty() || !IsDigit(text.front())) {
      return std::nullopt;
    }
    float divisor = 1;
    const float fraction = TakeDigits(text, 0, &divisor);
    number += fraction / divisor;
  }
  if (Skip(text, "e") || Skip(text, "E")) {
    const bool small = text.starts_with('-');
    if (small || text.starts_with('+')) {
      text.remove_prefix(1);
    }
    if (text.empty() || !IsDigit(text.front())) {
      return std::nullopt;
    }
    const float exponent = TakeDigits(text, 0);
    if (exponent != 0) {
      number *= std::pow(10.0F, small ? -exponent : exponent);
    }
  }
  if (!(number <= FLT_MAX)) {
    return std::nullopt;
  }
  return negative ? -number : number;
}

// Takes a flag of an arc, which needs nothing between it and what follows.
std::optional<float> TakeFlag(std::string_view& text) {
  if (Skip(text, "0")) {
    return 0.0F;
  }
  return Skip(text, "1") ? std::optional(1.0F) : std::nullopt;
}

void SkipSeparator(std::string_view& text) {
  SkipSpaces(text);
  if (Skip(text, ",")) {
    SkipSpaces(text);
  }
}

// How many numbers follow a command, given as a capital letter, or -1 for an unknown one.
int NumbersOf(char command) {
  switch (command) {
    case 'Z':
      return 0;
    case 'H':
    case 'V':
      return 1;
    case 'M':
    case 'L':
    case 'T':
      return 2;
    case 'Q':
    case 'S':
      return 4;
    case 'C':
      return 6;
    case 'A':
      return 7;
    default:
      return -1;
  }
}

struct Point {
  float x = 0;
  float y = 0;
};

// Whether an arc between these points may have no length once plutovg has rounded them. It draws
// from where it calculated the end of the arc before, which is a few roundings away from `from`: of
// numbers as large as `before`, the size of that arc.
bool IsClosed(Point from, Point to, float radius, float before) {
  const float size = std::max({std::abs(from.x), std::abs(from.y), radius, FLT_MIN});
  const float near = 4 * FLT_EPSILON * (size + before);
  return std::abs(to.x - from.x) <= near && std::abs(to.y - from.y) <= near;
}

}  // namespace

// Follows plutovg_path_parse, which draws what it read before the first mistake.
std::vector<std::string_view> FindClosedSvgArcs(std::string_view path) {
  std::vector<std::string_view> found;
  Point start;
  Point current;
  float arc_before = 0;  // The size of the arc that ends at `current`, or 0.
  char command = 0;
  SkipSpaces(path);
  while (!path.empty()) {
    const char first = path.front();
    if ((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z')) {
      command = first;
      path.remove_prefix(1);
      SkipSpaces(path);
    } else if (command == 'Z' || command == 'z') {
      break;
    }
    const bool relative = command >= 'a';
    const char kind = static_cast<char>(relative ? command - 'a' + 'A' : command);
    const int count = NumbersOf(kind);
    if (count < 0) {
      break;
    }
    std::array<float, 7> numbers{};
    std::string_view radius;
    for (int i = 0; i < count; ++i) {
      const std::string_view before = path;
      const bool flag = kind == 'A' && (i == 3 || i == 4);
      const std::optional<float> number = flag ? TakeFlag(path) : TakeNumber(path);
      if (!number) {
        return found;
      }
      numbers[static_cast<size_t>(i)] = *number;
      if (i == 0) {
        radius = before.substr(0, before.size() - path.size());
      }
      SkipSeparator(path);
    }
    const float before = std::exchange(arc_before, 0.0F);
    if (kind == 'Z') {
      current = start;
      continue;
    }
    const Point origin = relative ? current : Point{};
    Point end = current;
    if (kind == 'V') {
      end.y = origin.y + numbers[0];
    } else {
      end.x = origin.x + numbers[kind == 'H' ? 0 : static_cast<size_t>(count) - 2];
      end.y = kind == 'H' ? end.y : origin.y + numbers[static_cast<size_t>(count) - 1];
    }
    if (kind == 'A') {
      const float rx = std::abs(numbers[0]);
      const float ry = std::abs(numbers[1]);
      const float size = std::max(rx, ry);
      if (IsClosed(current, end, size, before)) {
        found.push_back(radius);
      } else if (rx > 0 && ry > 0) {
        // Radii that are too small to reach the end grow, both by as much.
        const float distance = std::max(std::abs(end.x - current.x), std::abs(end.y - current.y));
        arc_before = std::max(size, distance * (size / std::min(rx, ry)));
      }
    }
    current = end;
    if (kind == 'M') {
      start = end;
      command = relative ? 'l' : 'L';
    }
  }
  return found;
}

}  // namespace mimikit
