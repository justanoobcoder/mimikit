#include "image/svg_arcs.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <numbers>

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
  double x = 0;
  double y = 0;
};

void Append(std::string& out, char command, std::initializer_list<Point> points) {
  out += command;
  const auto append = [&out](double value) {
    // As a float, which is what plutovg reads, and shorter. 32 characters are enough for any.
    std::array<char, 32> text{};
    const auto number = static_cast<float>(std::clamp(value, -double{FLT_MAX}, double{FLT_MAX}));
    out.append(text.data(), std::to_chars(text.data(), text.data() + text.size(), number).ptr);
    out += ' ';
  };
  for (const Point& point : points) {
    append(point.x);
    append(point.y);
  }
}

// Appends the arc from `from` to `to`, whose other `numbers` are those of the path, as at most four
// curves. Follows "Conversion from endpoint to center parameterization" of the SVG specification.
void AppendArc(std::string& out, Point from, Point to, const std::array<float, 7>& numbers) {
  double rx = std::abs(double{numbers[0]});
  double ry = std::abs(double{numbers[1]});
  const double angle = std::fmod(double{numbers[2]}, 360.0) * std::numbers::pi / 180;
  const double cosine = std::cos(angle);
  const double sine = std::sin(angle);
  const bool sweep = numbers[4] != 0;
  // Half of the way back, in the axes of the ellipse, then in units of its radii.
  const double dx = (from.x - to.x) / 2;
  const double dy = (from.y - to.y) / 2;
  double x = ((cosine * dx) + (sine * dy)) / rx;
  double y = ((cosine * dy) - (sine * dx)) / ry;
  const double length = std::hypot(x, y);
  // Not for a radius of 0, ends that are the same, or what gets too large or small to calculate.
  if (!std::isfinite(length) || length < 1e-12 || length > 1e12) {
    Append(out, 'L', {to});
    return;
  }
  if (length > 1) {
    rx *= length;
    ry *= length;
    x /= length;
    y /= length;
  }
  double height = std::sqrt(std::max(1 - (x * x) - (y * y), 0.0)) / std::min(length, 1.0);
  if ((numbers[3] != 0) == sweep) {
    height = -height;
  }
  const Point center{.x = height * y, .y = -height * x};
  const double start = std::atan2(y - center.y, x - center.x);
  double turn = std::atan2(-y - center.y, -x - center.x) - start;
  if (sweep && turn < 0) {
    turn += 2 * std::numbers::pi;
  } else if (!sweep && turn > 0) {
    turn -= 2 * std::numbers::pi;
  }
  const Point middle{.x = (from.x + to.x) / 2, .y = (from.y + to.y) / 2};
  const auto map = [&](double unit_x, double unit_y) {
    const double u = (center.x + unit_x) * rx;
    const double v = (center.y + unit_y) * ry;
    return Point{.x = middle.x + (cosine * u) - (sine * v),
                 .y = middle.y + (sine * u) + (cosine * v)};
  };
  // Slightly more than a quarter, so that rounding does not add a curve to a half circle.
  const int curves =
    std::max(static_cast<int>(std::ceil(std::abs(turn) / ((std::numbers::pi / 2) + 1e-6))), 1);
  const double step = turn / curves;
  const double handle = 4.0 / 3 * std::tan(step / 4);
  for (int i = 0; i < curves; ++i) {
    const double first = start + (i * step);
    const double last = first + step;
    Append(
      out, 'C',
      {map(std::cos(first) - (handle * std::sin(first)),
           std::sin(first) + (handle * std::cos(first))),
       map(std::cos(last) + (handle * std::sin(last)), std::sin(last) - (handle * std::cos(last))),
       i == curves - 1 ? to : map(std::cos(last), std::sin(last))});
  }
}

}  // namespace

// Follows plutovg_path_parse.
std::optional<std::string> ReplaceSvgArcs(std::string_view path, size_t max_bytes) {
  if (!path.contains('A') && !path.contains('a')) {
    return std::nullopt;
  }
  std::string out;
  Point start;
  Point current;
  bool after_arc = false;
  bool after_curve = false;  // After an S that became a C.
  char command = 0;
  SkipSpaces(path);
  while (!path.empty()) {
    const std::string_view rest = path;
    const char first = path.front();
    const bool has_letter = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z');
    if (has_letter) {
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
    for (int i = 0; i < count; ++i) {
      const bool flag = kind == 'A' && (i == 3 || i == 4);
      const std::optional<float> number = flag ? TakeFlag(path) : TakeNumber(path);
      if (!number) {
        return out;
      }
      numbers[static_cast<size_t>(i)] = *number;
      SkipSeparator(path);
    }
    Point end = kind == 'Z' ? start : current;
    const Point origin = relative ? current : Point{};
    if (kind == 'V') {
      end.y = origin.y + numbers[0];
    } else if (kind == 'H') {
      end.x = origin.x + numbers[0];
    } else if (kind != 'Z') {
      end.x = origin.x + numbers[static_cast<size_t>(count) - 2];
      end.y = origin.y + numbers[static_cast<size_t>(count) - 1];
    }
    if (kind == 'A') {
      AppendArc(out, current, end, numbers);
    } else if (kind == 'S' && after_arc) {
      // An S reflects the last curve, but not an arc, so it must not follow what replaced one.
      Append(out, 'C', {current, {.x = origin.x + numbers[0], .y = origin.y + numbers[1]}, end});
      after_curve = true;
    } else {
      // Without a letter of its own, it would be read as another curve like the one before.
      if (after_curve && !has_letter) {
        out += command;
      }
      after_curve = false;
      out += rest.substr(0, rest.size() - path.size());
    }
    after_arc = kind == 'A';
    if (out.size() > max_bytes) {
      break;
    }
    current = end;
    if (kind == 'M') {
      start = end;
      command = relative ? 'l' : 'L';
    }
  }
  return out;
}

}  // namespace mimikit
