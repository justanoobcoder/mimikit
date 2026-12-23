#ifndef MIMIKIT_UI_KEYED_ROWS_HPP_
#define MIMIKIT_UI_KEYED_ROWS_HPP_

#include <cstddef>
#include <memory>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// What Widget::SetChildren takes.
struct RowOrder {
  std::vector<std::unique_ptr<Widget>> added{};
  std::vector<std::size_t> order{};
};

// Builds the new rows among those that `from`, the result of KeyedRows::Update, tells of. For a
// widget whose children are the `old_count` rows of before, in their order. An effect that calls
// this does so untracked.
RowOrder BuildRows(detail::KeyedRows& rows, const std::vector<std::size_t>& from,
                   std::size_t old_count);

}  // namespace mimikit

#endif  // MIMIKIT_UI_KEYED_ROWS_HPP_
