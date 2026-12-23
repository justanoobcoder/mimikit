#ifndef MIMIKIT_UI_TYPE_AHEAD_HPP_
#define MIMIKIT_UI_TYPE_AHEAD_HPP_

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace mimikit {

// What is typed to go to an item of a list that starts with it. It is forgotten a second after the
// last letter. Texts are compared as FoldForSearch leaves them.
//
// One letter, or the same one again and again, goes through the items that start with it, unless
// one starts with all that is typed. Anything longer stays at the current item for as long as it
// matches.
class TypeAhead {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  // Returns whether `text`, typed at `now`, belongs to what is typed, and is to be given to Type.
  // A space only does so after a letter, and otherwise keeps its usual meaning.
  bool Takes(std::string_view text, TimePoint now) const;

  // Adds `text` and returns the item to go to, if any matches, of `count` items whose texts
  // `text_of` gives. `current` is the item that the user is at. A first letter that matches none is
  // forgotten, for the key to have another use.
  std::optional<size_t> Type(std::string_view text, TimePoint now, size_t count,
                             const std::function<std::string(size_t)>& text_of,
                             std::optional<size_t> current);

  // Whether anything was typed that was not forgotten by Type.
  bool typing() const { return !typed_.empty(); }

 private:
  bool Expired(TimePoint now) const;

  std::string typed_;
  std::u32string letter_;  // The first one typed, folded.
  bool repeated_ = false;  // Nothing but that letter was typed.
  TimePoint last_{};       // When the latest letter was typed.
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_TYPE_AHEAD_HPP_
