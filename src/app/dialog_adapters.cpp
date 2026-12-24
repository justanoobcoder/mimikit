#include "app/dialog_adapters.hpp"

#include <string>
#include <utility>

namespace mimikit {

std::optional<size_t> PlaceOf(const std::optional<Signal<int>>& filter,
                              const std::vector<FileFilter>& filters) {
  const int place = filter ? filter->Peek() : -1;
  return place >= 0 && std::cmp_less(place, filters.size())
           ? std::optional(static_cast<size_t>(place))
           : std::nullopt;
}

FileDialogDone Telling(std::optional<Signal<int>> filter,
                       std::move_only_function<void(FilesResult)> done) {
  return [filter = std::move(filter), done = std::move(done)](FilesResult files,
                                                              std::optional<size_t> place) mutable {
    if (filter && place) {
      filter->set(static_cast<int>(*place));
    }
    done(std::move(files));
  };
}

std::move_only_function<void(FilesResult)> ForOne(std::move_only_function<void(FileResult)> done) {
  return [done = std::move(done)](FilesResult files) mutable {
    done(std::move(files).transform([](std::vector<std::string> paths) {
      return paths.empty() ? std::nullopt : std::optional(std::move(paths.front()));
    }));
  };
}

}  // namespace mimikit
