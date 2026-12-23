#include "ui/keyed_rows.hpp"

#include <bit>
#include <cstdint>

namespace mimikit {
namespace detail {
namespace {

// Returns the bucket of `hash` among `count`, a power of two. The hash of an integer is itself in
// libstdc++, so its bits are mixed first.
std::size_t BucketOf(std::size_t hash, std::size_t count) {
  const uint64_t mixed = uint64_t{hash} * 0x9E3779B97F4A7C15;
  return static_cast<std::size_t>(mixed ^ (mixed >> 32)) & (count - 1);
}

}  // namespace

PlaceIndex::PlaceIndex(std::size_t count) : buckets_(std::bit_ceil(count), kNewRow) {
  entries_.reserve(count);
}

void PlaceIndex::Add(std::size_t hash) {
  std::size_t& first = buckets_[BucketOf(hash, buckets_.size())];
  entries_.push_back({.hash = hash, .next = first});
  first = entries_.size() - 1;
}

std::size_t PlaceIndex::First(std::size_t hash) const {
  return Match(buckets_[BucketOf(hash, buckets_.size())], hash);
}

std::size_t PlaceIndex::Next(std::size_t place) const {
  return Match(entries_[place].next, entries_[place].hash);
}

std::size_t PlaceIndex::Match(std::size_t place, std::size_t hash) const {
  while (place != kNewRow && entries_[place].hash != hash) {
    place = entries_[place].next;
  }
  return place;
}

}  // namespace detail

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
