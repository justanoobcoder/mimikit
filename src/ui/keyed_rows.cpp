#include "ui/keyed_rows.hpp"

namespace mimikit {

RowOrder BuildRows(detail::KeyedRows& rows, const std::vector<std::size_t>& from,
                   std::size_t old_count) {
  RowOrder result;
  result.order.reserve(from.size());
  for (std::size_t i = 0; i < from.size(); ++i) {
    if (from[i] == detail::kNewRow) {
      result.order.push_back(old_count + result.added.size());
      result.added.push_back(rows.Build(i).Take());
    } else {
      result.order.push_back(from[i]);
    }
  }
  return result;
}

}  // namespace mimikit
