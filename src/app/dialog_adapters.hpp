#ifndef MIMIKIT_APP_DIALOG_ADAPTERS_HPP_
#define MIMIKIT_APP_DIALOG_ADAPTERS_HPP_

// What App puts between its file dialogs and those of the platform.

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

#include "mimikit/app.hpp"
#include "mimikit/signal.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// Returns the place that `filter` has at the start, if it is one in `filters`.
std::optional<size_t> PlaceOf(const std::optional<Signal<int>>& filter,
                              const std::vector<FileFilter>& filters);

// Has `filter` set to the one the user left the dialog at, and then `done` called.
FileDialogDone Telling(std::optional<Signal<int>> filter,
                       std::move_only_function<void(FilesResult)> done);

// Has `done` called with the only file of a result.
std::move_only_function<void(FilesResult)> ForOne(std::move_only_function<void(FileResult)> done);

}  // namespace mimikit

#endif  // MIMIKIT_APP_DIALOG_ADAPTERS_HPP_
