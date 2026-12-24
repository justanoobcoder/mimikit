#include "platform/wayland/text_input_state.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"
#include "text/text_editor.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

using Log = std::vector<std::string>;

// A text field over a real editor.
class Field : public TextInputClient {
 public:
  explicit Field(std::string_view text = "", LineMode lines = LineMode::kOne)
      : editor(text, lines) {}

  const std::string& text() const override { return editor.text(); }
  TextSelection selection() const override { return editor.selection(); }
  Rect GetCaretRect() const override { return caret; }
  bool password() const override { return secret; }
  bool multiline() const override { return tall; }

  TextEditor editor;
  Rect caret{.x = 1, .y = 2, .width = 1, .height = 16};
  bool secret = false;
  bool tall = false;
};

// A window with fields, and the compositor's end of the protocol. Records the requests, except for
// the cursor rectangle and the content type of ordinary text, which every report has.
class Session : public TextInputPeer {
 public:
  void Enable() override { log.emplace_back("enable"); }
  void Disable() override { log.emplace_back("disable"); }
  void SetSurroundingText(const SurroundingText& surrounding) override {
    log.push_back(surrounding.text + "|" + std::to_string(surrounding.cursor) + "|" +
                  std::to_string(surrounding.anchor));
  }
  void SetOtherCause() override { log.emplace_back("other"); }
  void SetContentType(bool password, bool multiline) override {
    if (password) {
      log.emplace_back("password");
    }
    if (multiline) {
      log.emplace_back("multiline");
    }
  }
  void SetCursorRectangle(const Rect& rect) override { cursor = rect; }
  void Commit() override {
    ++commits;
    log.emplace_back("commit");
  }

  void Edit(const TextInputEdit& edit) override {
    ++edits;
    if (field != nullptr) {
      field->editor.ApplyEdit(edit);
      state.Changed(TextChangeCause::kInputMethod);
    }
    if (on_edit) {
      on_edit();
    }
  }
  void EndComposition() override { field->editor.FinishPreedit(); }

  // Focuses `next` in the window.
  void Focus(Field* next) {
    if (field != nullptr) {
      field->editor.FinishPreedit();
    }
    field = next;
    state.SetClient(next);
  }
  void Enter(Field* first) {
    field = first;
    state.Enter(first);
    state.Flush();
    Take();
  }
  // What the user or the app did to the field, apart from the input method.
  void Change() {
    state.Changed(TextChangeCause::kOther);
    state.Flush();
  }
  void Done(uint32_t serial) {
    state.Done(serial);
    state.Flush();
  }
  void Done() { Done(commits); }

  Log Take() { return std::exchange(log, {}); }

  Log log;
  Rect cursor{};
  uint32_t commits = 0;
  int edits = 0;
  Field* field = nullptr;
  void (*on_edit)() = nullptr;
  TextInputState state{*this};
};

TEST_CASE("A focused field is enabled with its whole state, also when it is empty") {
  Session session;
  Field field;
  session.field = &field;
  session.state.SetClient(&field);
  session.state.Flush();
  CHECK(session.log.empty());  // Before the enter event, requests would be ignored.
  session.state.Enter(&field);
  session.state.Flush();
  CHECK(session.Take() == Log{"enable", "|0|0", "commit"});
  CHECK(session.cursor == field.caret);
  session.state.Flush();
  CHECK(session.log.empty());
}

TEST_CASE("Nothing is sent for a window without a focused field") {
  Session session;
  session.state.Enter(nullptr);
  session.state.Flush();
  CHECK(session.log.empty());
}

TEST_CASE("An edit is applied on done and reported at once") {
  Session session;
  Field field("chao");
  session.Enter(&field);
  // The compositor may send them in any order.
  session.state.CommitString("ào");
  session.state.DeleteSurroundingText(2, 0);
  CHECK(field.text() == "chao");
  session.Done();
  CHECK(field.text() == "chào");
  CHECK(session.edits == 1);
  CHECK(session.Take() == Log{"chào|5|5", "commit"});
  // Nothing of it is left for the next one.
  session.Done();
  CHECK(field.text() == "chào");
  CHECK(session.log.empty());
}

TEST_CASE("Two corrections in a row are not one step behind: lã + s becomes lá") {
  Session session;
  Field field("la");
  session.Enter(&field);
  for (const char* vowel : {"ã", "á"}) {
    const size_t old = field.text().size() - 1;
    session.state.DeleteSurroundingText(static_cast<uint32_t>(old), 0);
    session.state.CommitString(vowel);
    session.Done();
  }
  CHECK(field.text() == "lá");
  CHECK(session.Take() == Log{"lã|3|3", "commit", "lá|3|3", "commit"});
}

TEST_CASE("A forwarded Backspace and the commit after it keep their order") {
  Session session;
  Field field("chao");
  session.Enter(&field);
  for (int i = 0; i < 2; ++i) {
    field.editor.Delete(CaretMotion::kPrevious);
    session.Change();
  }
  session.state.CommitString("ào");
  session.Done();
  CHECK(field.text() == "chào");
  CHECK(session.Take() ==
        Log{"other", "cha|3|3", "commit", "other", "ch|2|2", "commit", "chào|5|5", "commit"});
}

TEST_CASE("Changes by others are reported with their cause") {
  Session session;
  Field field("abc");
  session.Enter(&field);
  field.editor.Move(CaretMotion::kPrevious, true);
  session.Change();
  CHECK(session.Take() == Log{"other", "abc|2|3", "commit"});
  // One that changed nothing in the end is not, and its cause does not stick.
  session.Change();
  CHECK(session.log.empty());
  session.state.CommitString("x");
  session.Done();
  CHECK(session.Take() == Log{"abx|3|3", "commit"});
}

TEST_CASE("An edit that the app changes further is one report, of another cause") {
  static Session* current = nullptr;
  Session session;
  current = &session;
  Field field;
  session.Enter(&field);
  session.on_edit = [] {
    current->field->editor.SetText("X");
    current->state.Changed(TextChangeCause::kOther);
  };
  session.state.CommitString("x");
  session.Done();
  CHECK(session.Take() == Log{"other", "X|1|1", "commit"});
}

TEST_CASE("After a done with an old serial the state waits for a current one") {
  Session session;
  Field field;
  session.Enter(&field);
  const uint32_t old = session.commits;
  field.editor.Insert("a");
  session.Change();
  session.Take();
  session.state.CommitString("b");
  session.Done(old);
  CHECK(field.text() == "ab");
  CHECK(session.log.empty());
  // Neither does a new place of the cursor go out.
  field.caret.x = 50;
  session.state.Flush();
  CHECK(session.log.empty());
  SUBCASE("which then sends all of it") {
    session.Done();
    CHECK(session.Take() == Log{"ab|2|2", "commit"});
    CHECK(session.cursor.x == 50);
  }
  SUBCASE("but not a change by the user") {
    field.editor.Insert("c");
    session.Change();
    CHECK(session.Take() == Log{"other", "abc|3|3", "commit"});
  }
}

TEST_CASE("The preedit is not in the surrounding text, but moves the cursor") {
  Session session;
  Field field("ab");
  session.Enter(&field);
  session.state.PreeditString("chào", 5, 5);
  field.caret.x = 40;
  session.Done();
  CHECK(field.editor.preedit() == "chào");
  CHECK(field.editor.preedit_cursor() == TextRange{.begin = 5, .end = 5});
  CHECK(session.Take() == Log{"ab|2|2", "commit"});
  CHECK(session.cursor.x == 40);
  // The next done without a preedit removes it.
  session.state.CommitString("chào");
  session.Done();
  CHECK(field.editor.preedit().empty());
  CHECK(field.text() == "abchào");
}

TEST_CASE("A preedit cursor of -1 is hidden, and null strings are empty ones") {
  Session session;
  Field field;
  session.Enter(&field);
  session.state.PreeditString("a", -1, -1);
  session.Done();
  CHECK_FALSE(field.editor.preedit_cursor());
  session.state.PreeditString(nullptr, 0, 0);
  session.state.CommitString(nullptr);
  session.Done();
  CHECK(field.editor.preedit().empty());
  CHECK(field.text().empty());
}

TEST_CASE("A click ends the composition in place, and the input method starts afresh") {
  Session session;
  Field field("ab");
  session.Enter(&field);
  session.state.PreeditString("chào", 5, 5);
  session.Done();
  session.Take();
  field.editor.MoveTo(0, false);
  session.Change();
  CHECK(field.text() == "abchào");
  const uint32_t old = session.commits - 2;
  CHECK(session.Take() == Log{"disable", "commit", "enable", "abchào|0|0", "commit"});
  // What it sends for the composition that is over comes too late.
  session.state.CommitString("chào");
  session.Done(old);
  CHECK(field.text() == "abchào");
  // Without a composition a click is only reported.
  field.editor.MoveTo(2, false);
  session.Change();
  CHECK(session.Take() == Log{"other", "abchào|2|2", "commit"});
}

TEST_CASE(
  "An app that rejects a composition resets the input method, though the text is as before") {
  static Session* current = nullptr;
  Session session;
  current = &session;
  Field field("1");
  session.Enter(&field);
  session.on_edit = [] {
    current->field->editor.FinishPreedit();
    current->field->editor.SetText("1");
    current->state.Changed(TextChangeCause::kOther);
  };
  session.state.PreeditString("a", 0, 0);
  session.Done();
  CHECK(session.Take() == Log{"disable", "commit", "enable", "1|1|1", "commit"});
}

TEST_CASE("Another field is disabled and enabled in two commits") {
  Session session;
  Field first("one");
  Field second("two");
  session.Enter(&first);
  session.state.PreeditString("x", 0, 0);
  session.Done();
  session.Take();
  const uint32_t old = session.commits;
  session.Focus(&second);
  // Before the flush too, an edit meant for the first field must not reach the second.
  session.state.CommitString("lost");
  session.state.Done(old);
  session.state.Flush();
  CHECK(first.text() == "onex");
  CHECK(session.Take() == Log{"disable", "commit", "enable", "two|3|3", "commit"});
  session.state.CommitString("lost");
  session.Done(old);
  CHECK(second.text() == "two");
  session.state.CommitString("!");
  session.Done();
  CHECK(second.text() == "two!");
}

TEST_CASE("Losing the focused field only disables") {
  Session session;
  Field field;
  session.Enter(&field);
  session.Focus(nullptr);
  session.state.Flush();
  CHECK(session.Take() == Log{"disable", "commit"});
  session.state.CommitString("lost");
  session.Done();
  CHECK(session.log.empty());
  CHECK(session.edits == 0);
}

TEST_CASE("Leaving keeps the composition as text, and entering again sends everything") {
  Session session;
  Field field("a");
  session.Enter(&field);
  session.state.PreeditString("b", 1, 1);
  session.Done();
  session.Take();
  // Half an edit, whose done never comes.
  session.state.CommitString("lost");
  session.state.Leave();
  session.state.Flush();
  CHECK(field.text() == "ab");
  CHECK(session.log.empty());
  session.state.Enter(&field);
  session.state.Flush();
  CHECK(session.Take() == Log{"disable", "commit", "enable", "ab|2|2", "commit"});
  session.Done();
  CHECK(field.text() == "ab");
}

TEST_CASE("Going to a window without a text field disables what the last window enabled") {
  Session session;
  Field field;
  session.Enter(&field);
  session.state.Leave();
  session.field = nullptr;
  session.state.Enter(nullptr);
  session.state.Flush();
  CHECK(session.Take() == Log{"disable", "commit"});
  // Only once.
  session.state.Leave();
  session.state.Enter(nullptr);
  session.state.Flush();
  CHECK(session.log.empty());
}

TEST_CASE("Leaving twice keeps in mind that the input method is on") {
  // A focused window is destroyed, and then the compositor's leave arrives.
  Session session;
  Field field("a");
  session.Enter(&field);
  session.state.SetClient(nullptr);
  session.state.Leave();
  session.state.Leave();
  session.state.Enter(&field);
  session.state.Flush();
  CHECK(session.Take() == Log{"disable", "commit", "enable", "a|1|1", "commit"});
}

TEST_CASE("A password is never told, only what kind of field it is") {
  Session session;
  Field field("secret");
  field.secret = true;
  session.state.Enter(&field);
  session.field = &field;
  session.state.Flush();
  CHECK(session.Take() == Log{"enable", "password", "commit"});
  // Not even that it changed.
  field.editor.Insert("x");
  session.Change();
  CHECK(session.log.empty());
}

TEST_CASE("The cursor rectangle is whole pixels that cover it, and is sent when only it moved") {
  Session session;
  Field field;
  session.Enter(&field);
  field.caret = {.x = 10.6F, .y = 4.4F, .width = 0.8F, .height = 16};
  session.state.Flush();
  CHECK(session.Take() == Log{"|0|0", "commit"});
  CHECK(session.cursor == Rect{.x = 10, .y = 4, .width = 2, .height = 17});
  field.caret.x = 10.7F;
  session.state.Flush();
  CHECK(session.log.empty());
}

TEST_CASE("Long text is cut around the cursor") {
  const std::string letter = "e\u0323\u0302";  // Five bytes, which a cut must not separate.
  std::string text;
  for (int i = 0; i < 4000; ++i) {
    text += letter;
  }
  const auto whole = [&](const SurroundingText& cut) {
    CHECK(cut.text.size() <= kMaxSurroundingText);
    CHECK(cut.text.size() % letter.size() == 0);
    CHECK(cut.text.starts_with(letter));
  };
  SUBCASE("in the middle, with text on both sides") {
    const SurroundingText cut = CutSurroundingText(text, {.cursor = 10000, .anchor = 10000});
    whole(cut);
    CHECK(cut.text.size() > 3900);
    CHECK(cut.cursor > 1900);
    CHECK(cut.cursor < 2100);
    CHECK(cut.anchor == cut.cursor);
  }
  SUBCASE("at the end, with more before it") {
    const SurroundingText cut =
      CutSurroundingText(text, {.cursor = text.size(), .anchor = text.size()});
    whole(cut);
    CHECK(cut.text.size() > 3900);
    CHECK(cut.cursor == cut.text.size());
  }
  SUBCASE("at the start") {
    const SurroundingText cut = CutSurroundingText(text, {.cursor = 0, .anchor = 0});
    whole(cut);
    CHECK(cut.text.size() > 3900);
    CHECK(cut.cursor == 0);
  }
  SUBCASE("with a selection that fits") {
    const SurroundingText cut = CutSurroundingText(text, {.cursor = 9000, .anchor = 12000});
    whole(cut);
    CHECK(cut.anchor - cut.cursor == 3000);
  }
  SUBCASE("with a selection that does not fit") {
    const SurroundingText cut = CutSurroundingText(text, {.cursor = 15000, .anchor = 5});
    whole(cut);
    CHECK(cut.cursor == cut.text.size());
    CHECK(cut.anchor == 0);
    const SurroundingText other = CutSurroundingText(text, {.cursor = 5, .anchor = 15000});
    whole(other);
    CHECK(other.cursor == 0);
    CHECK(other.anchor == other.text.size());
  }
}

TEST_CASE("A field of several lines is told as one") {
  Session session;
  Field field("a\nb", LineMode::kSeveral);
  field.tall = true;
  session.state.Enter(&field);
  session.state.Flush();
  CHECK(session.Take() == Log{"enable", "a\nb|3|3", "multiline", "commit"});
}

TEST_CASE("Lines are told as they are, and corrected across a line break") {
  Session session;
  Field field("một\nla", LineMode::kSeveral);
  session.Enter(&field);
  session.state.DeleteSurroundingText(1, 0);
  session.state.CommitString("ã");
  session.Done();
  CHECK(field.text() == "một\nlã");
  CHECK(session.Take() == Log{"một\nlã|9|9", "commit"});
  // The lengths are bytes of the document, in which a line break is one.
  session.state.DeleteSurroundingText(static_cast<uint32_t>(std::string_view("ột\nlã").size()), 0);
  session.state.CommitString("ạ");
  session.Done();
  CHECK(field.text() == "mạ");
  CHECK(session.Take() == Log{"mạ|4|4", "commit"});
}

TEST_CASE("A commit may bring line breaks, which a field of one line takes as spaces") {
  for (const LineMode lines : {LineMode::kOne, LineMode::kSeveral}) {
    Session session;
    Field field("", lines);
    session.Enter(&field);
    session.state.CommitString("xin\r\nchào");
    session.state.PreeditString("a\nb", 3, 3);
    session.Done();
    const std::string text = lines == LineMode::kOne ? "xin chào" : "xin\nchào";
    CHECK(field.text() == text);
    CHECK(field.editor.preedit() == "a b");
    CHECK(session.Take() == Log{text + "|9|9", "commit"});
  }
}

TEST_CASE("Enter during a composition keeps it before the new line, and starts afresh") {
  Session session;
  Field field("", LineMode::kSeveral);
  session.Enter(&field);
  session.state.PreeditString("chào", 5, 5);
  session.Done();
  session.Take();
  field.editor.Insert("\n");
  session.Change();
  CHECK(field.text() == "chào\n");
  CHECK(session.Take() == Log{"disable", "commit", "enable", "chào\n|6|6", "commit"});
}

TEST_CASE("Long text of several lines is cut around the cursor, and corrected at the right place") {
  std::string text;
  for (int i = 0; i < 1000; ++i) {
    text += "việt\n";
  }
  const size_t line = std::string_view("việt\n").size();
  Session session;
  Field field(text, LineMode::kSeveral);
  field.editor.MoveTo((500 * line) - 1, false);  // At the end of a line in the middle.
  session.Enter(&field);
  const SurroundingText cut = CutSurroundingText(text, field.selection());
  CHECK(cut.text.size() <= kMaxSurroundingText);
  CHECK(cut.text.size() > 3900);
  CHECK(cut.text.substr(0, cut.cursor).ends_with("\nviệt"));
  CHECK(cut.text.substr(cut.cursor).starts_with("\nviệt"));
  session.state.DeleteSurroundingText(static_cast<uint32_t>(std::string_view("ệt").size()), 0);
  session.state.CommitString("ết");
  session.Done();
  std::string corrected = text;
  corrected.replace((499 * line) + 2, std::string_view("ệt").size(), "ết");
  CHECK(field.text() == corrected);
}

}  // namespace
}  // namespace mimikit
