// Tests of the demo `inbox`, as an example of how the windows of an app are tested. See
// docs/testing-apps.md.

#include "inbox.hpp"

#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/testing.hpp"

namespace {

using mimikit::Role;
using mimikit::testing::Failure;
using mimikit::testing::MouseButton;
using mimikit::testing::Query;
using mimikit::testing::TestApp;
using mimikit::testing::TestWindow;

struct Inbox {
  // A row of the list of messages.
  static Query Message(const std::string& subject) {
    return {.role = Role::kListItem, .name_contains = subject};
  }

  mimikit::Signal<float> zoom{1};
  TestApp test =
    *TestApp::Create({.app = InboxOptions(zoom),
                      .on_failure = [](const Failure& failure) { FAIL_CHECK(failure.message); }});
  TestWindow window = [this] {
    OpenInbox(test.app(), zoom);
    return test.window();
  }();
};

TEST_CASE("a message is opened, thrown away and brought back") {
  const Inbox inbox;
  const Query seedlings = Inbox::Message("tomato seedlings");
  CHECK(inbox.window.Get({.name = "Reply"}).disabled);
  inbox.window.Click(seedlings);
  CHECK(inbox.window.Get(seedlings).selected);
  CHECK_FALSE(inbox.window.Get({.name = "Reply"}).disabled);
  inbox.window.Click(seedlings, {.button = MouseButton::kRight});
  inbox.window.Click({.role = Role::kMenuItem, .name = "Trash"});
  CHECK_FALSE(inbox.window.Has(seedlings));
  inbox.window.Click({.role = Role::kButton, .name = "Undo"});
  CHECK(inbox.window.Has(seedlings));
}

TEST_CASE("only the unread messages are shown") {
  const Inbox inbox;
  inbox.window.Click({.role = Role::kButton, .name = "Unread"});
  CHECK(inbox.window.Has(Inbox::Message("Two books")));
  CHECK_FALSE(inbox.window.Has(Inbox::Message("Lịch leo núi")));
}

TEST_CASE("a message is written by keyboard, with a file") {
  Inbox inbox;
  inbox.window.Press({.control = true, .key = "n"});
  const TestWindow draft = inbox.window.Within({.role = Role::kDialog});
  CHECK(draft.Get({.role = Role::kTextField, .name = "To"}).focused);
  draft.Type("lan@example.org");
  draft.Click({.role = Role::kTextField, .name = "Message"});
  // As an input method for Vietnamese.
  draft.Compose("Chao");
  draft.Commit("Chào");
  draft.Type(" Lan");
  CHECK(draft.Get({.role = Role::kTextField, .name = "Message"}).text == "Chào Lan");
  draft.Click({.name = "Attach files"});
  REQUIRE(inbox.test.file_dialog());
  CHECK(inbox.test.file_dialog()->title == "Attach files");
  inbox.test.AnswerFileDialog(std::vector<std::string>{"/tmp/menu.pdf"});
  CHECK(draft.Has({.name_contains = "menu.pdf"}));
  inbox.window.Press({.control = true, .key = "Enter"});
  CHECK_FALSE(inbox.window.Has({.role = Role::kDialog}));
}

TEST_CASE("the window works at any zoom") {
  const Inbox inbox;
  inbox.window.Press({.control = true, .key = "="}, 3);
  CHECK(inbox.zoom.Peek() > 1.3F);
  inbox.window.Click(Inbox::Message("Two books"));
  CHECK(inbox.window.Get(Inbox::Message("Two books")).selected);
  inbox.window.Press({.control = true, .key = "0"});
  CHECK(inbox.zoom.Peek() == 1);
}

}  // namespace
