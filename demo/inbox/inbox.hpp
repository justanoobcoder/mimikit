#ifndef MIMIKIT_DEMO_INBOX_HPP_
#define MIMIKIT_DEMO_INBOX_HPP_

#include <mimikit/mimikit.hpp>

// The demo inbox, apart from its main, so that a test can open its window too.

// `zoom` is set by keys of the window.
mimikit::AppOptions InboxOptions(const mimikit::Signal<float>& zoom);
void OpenInbox(mimikit::App& app, const mimikit::Signal<float>& zoom);

#endif  // MIMIKIT_DEMO_INBOX_HPP_
