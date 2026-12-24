#include "text/text_editor.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include <doctest/doctest.h>

#include "core/text_input.hpp"

namespace mimikit {
namespace {

// Types each code unit of ASCII `keys` on its own, as a keyboard does.
void Type(TextEditor& editor, std::string_view keys) {
  for (const char key : keys) {
    editor.Insert(std::string_view(&key, 1));
  }
}

TextEditor With(std::string_view text) {
  TextEditor editor;
  editor.SetText(text);
  return editor;
}

TEST_CASE("An editor that starts with a text has nothing to undo") {
  TextEditor editor("a\nb");
  CHECK(editor.text() == "a b");
  CHECK(editor.selection() == TextSelection{.cursor = 3, .anchor = 3});
  CHECK_FALSE(editor.Undo());
}

TEST_CASE("Typing goes in at the caret and replaces the selection") {
  TextEditor editor;
  Type(editor, "abc");
  editor.Move(CaretMotion::kPrevious, false);
  editor.Insert("ư");
  CHECK(editor.text() == "abưc");
  CHECK(editor.selection() == TextSelection{.cursor = 4, .anchor = 4});
  editor.SelectAll();
  editor.Insert("x");
  CHECK(editor.text() == "x");
}

TEST_CASE("What goes in is cleaned") {
  TextEditor editor;
  editor.Paste(
    "a\r\nb\nc\td\x01\x7F\xFF"
    "e");
  CHECK(editor.text() == "a b c d\uFFFDe");
  editor.SetText("x\ny");
  CHECK(editor.text() == "x y");
  // The same text, once cleaned.
  CHECK_FALSE(editor.SetText("x\ny"));
}

TEST_CASE("The caret moves and deletes by letters, however they are encoded") {
  const std::string letter = "e\u0323\u0302";  // Three code points.
  TextEditor editor = With("a" + letter + "b");
  editor.Move(CaretMotion::kPrevious, false);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == 1);
  editor.Move(CaretMotion::kNext, false);
  CHECK(editor.selection().cursor == 1 + letter.size());
  editor.Delete(CaretMotion::kPrevious);
  CHECK(editor.text() == "ab");
  editor.Delete(CaretMotion::kNext);
  CHECK(editor.text() == "a");
  editor.Delete(CaretMotion::kNext);
  CHECK(editor.text() == "a");
}

TEST_CASE("The caret moves by words") {
  TextEditor editor = With("xin chào, bạn");
  editor.Move(CaretMotion::kPreviousWord, false);
  CHECK(editor.selection().cursor == 11);
  editor.Move(CaretMotion::kPreviousWord, false);
  CHECK(editor.selection().cursor == 4);
  editor.Move(CaretMotion::kNextWord, false);
  CHECK(editor.selection().cursor == 9);
  editor.Delete(CaretMotion::kPreviousWord);
  CHECK(editor.text() == "xin , bạn");
  editor.Move(CaretMotion::kStart, false);
  editor.Move(CaretMotion::kNextWord, true);
  CHECK(editor.selected_text() == "xin");
}

TEST_CASE("Moving from a selection goes to its end") {
  TextEditor editor = With("abcd");
  editor.MoveTo(1, false);
  editor.MoveTo(3, true);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection() == TextSelection{.cursor = 1, .anchor = 1});
  editor.MoveTo(3, true);
  editor.Move(CaretMotion::kNext, false);
  CHECK(editor.selection() == TextSelection{.cursor = 3, .anchor = 3});
}

TEST_CASE("MoveTo never lands inside a letter, SelectWords takes a whole word") {
  TextEditor editor = With("xin chào");
  editor.MoveTo(7, false);  // The second byte of à.
  CHECK(editor.selection().cursor == 6);
  editor.MoveTo(100, false);
  CHECK(editor.selection().cursor == 9);
  editor.SelectWords(5, 5);
  CHECK(editor.selected_text() == "chào");
  editor.SelectWords(3, 3);
  CHECK(editor.selected_text() == " ");
  editor.SelectWords(9, 9);
  CHECK(editor.selected_text() == "chào");
}

TEST_CASE("SelectWords selects on by whole words, to both sides of the first one") {
  TextEditor editor = With("một hai  ba bốn");
  const size_t hai = editor.text().find("hai");
  editor.SelectWords(hai + 1, hai + 2);
  CHECK(editor.selected_text() == "hai");
  // The end of the word is not yet the space after it.
  editor.SelectWords(hai + 1, hai + 3);
  CHECK(editor.selected_text() == "hai");
  editor.SelectWords(hai + 1, editor.text().find("ba") + 1);
  CHECK(editor.selected_text() == "hai  ba");
  CHECK(editor.selection().anchor == hai);
  editor.SelectWords(hai + 1, 1);
  CHECK(editor.selected_text() == "một hai");
  CHECK(editor.selection() == TextSelection{.cursor = 0, .anchor = hai + 3});
  editor.SelectWords(hai + 1, 1000);
  CHECK(editor.selected_text() == "hai  ba bốn");
  // The text may have become shorter during a drag.
  editor.SelectWords(1000, 1000);
  CHECK(editor.selected_text() == "bốn");
}

TEST_CASE("SelectWords and SelectParagraphs go on over line breaks") {
  TextEditor editor("one two\n\nthree four\nfive", LineMode::kSeveral);
  const size_t three = editor.text().find("three");
  editor.SelectWords(5, three + 1);
  CHECK(editor.selected_text() == "two\n\nthree");
  editor.SelectWords(three, 5);
  CHECK(editor.selected_text() == "two\n\nthree");
  editor.SelectParagraphs(5, 8);  // The empty one.
  CHECK(editor.selected_text() == "one two\n");
  // The start of a paragraph is on it.
  editor.SelectParagraphs(5, three);
  CHECK(editor.selected_text() == "one two\n\nthree four");
  editor.SelectParagraphs(three, 1);
  CHECK(editor.selected_text() == "one two\n\nthree four");
  CHECK(editor.selection().cursor == 0);
  editor.SelectParagraphs(5, 5);
  CHECK(editor.selected_text() == "one two");
}

TEST_CASE("SetText keeps the caret where it can") {
  TextEditor editor = With("abc");
  CHECK(editor.selection().cursor == 3);
  CHECK(editor.SetText("abcdef"));
  CHECK(editor.selection().cursor == 6);
  editor.MoveTo(2, false);
  editor.SetText("xàyz");
  CHECK(editor.selection().cursor == 1);
  editor.SetText("");
  CHECK(editor.selection().cursor == 0);
}

// Undo.

TEST_CASE("Typing is undone word by word") {
  TextEditor editor;
  Type(editor, "one two");
  CHECK(editor.Undo());
  CHECK(editor.text() == "one ");
  CHECK(editor.Undo());
  CHECK(editor.text().empty());
  CHECK_FALSE(editor.Undo());
  CHECK(editor.Redo());
  CHECK(editor.Redo());
  CHECK(editor.text() == "one two");
  CHECK(editor.selection().cursor == 7);
  CHECK_FALSE(editor.Redo());
}

TEST_CASE("A word corrected while it is typed is one undo step") {
  TextEditor editor;
  Type(editor, "xin ");
  SUBCASE("by an input method that deletes the surrounding text") {
    for (const char* letter : {"c", "h", "a", "o"}) {
      editor.ApplyEdit({.commit = letter});
    }
    editor.ApplyEdit({.delete_before = 2, .commit = "ào"});
  }
  SUBCASE("by an input method that forwards Backspace") {
    Type(editor, "chao");
    editor.Delete(CaretMotion::kPrevious);
    editor.Delete(CaretMotion::kPrevious);
    editor.ApplyEdit({.commit = "ào"});
  }
  SUBCASE("by a composition") {
    editor.ApplyEdit({.preedit = "chao"});
    editor.ApplyEdit({.preedit = "chào"});
    editor.ApplyEdit({.commit = "chào"});
  }
  CHECK(editor.text() == "xin chào");
  editor.Undo();
  CHECK(editor.text() == "xin ");
  editor.Redo();
  CHECK(editor.text() == "xin chào");
}

TEST_CASE("Correcting text older than the step joins it, and is undone with it") {
  TextEditor editor = With("cha");
  editor.ApplyEdit({.commit = "o"});
  editor.ApplyEdit({.delete_before = 2, .commit = "ào"});
  CHECK(editor.text() == "chào");
  editor.Undo();
  CHECK(editor.text() == "cha");
  CHECK(editor.selection().cursor == 3);
  editor.Redo();
  CHECK(editor.text() == "chào");
}

TEST_CASE("Moving the caret, pasting and the app start a new undo step") {
  TextEditor editor;
  Type(editor, "ab");
  SUBCASE("moving") {
    editor.Move(CaretMotion::kPrevious, false);
    editor.Move(CaretMotion::kNext, false);
    Type(editor, "c");
  }
  SUBCASE("pasting") { editor.Paste("c"); }
  SUBCASE("the app") { editor.SetText("abc"); }
  CHECK(editor.text() == "abc");
  editor.Undo();
  CHECK(editor.text() == "ab");
  editor.Undo();
  CHECK(editor.text().empty());
}

TEST_CASE("Text that the app amends goes with the step that made it") {
  TextEditor editor;
  // As with an app that wants capitals.
  Type(editor, "a");
  CHECK(editor.AmendText("A"));
  Type(editor, "b");
  CHECK(editor.AmendText("AB"));
  Type(editor, " ");
  Type(editor, "c");
  CHECK(editor.AmendText("AB C"));
  CHECK(editor.selection() == TextSelection{.cursor = 4, .anchor = 4});
  editor.Undo();
  CHECK(editor.text() == "AB ");
  editor.Undo();
  CHECK(editor.text().empty());
  editor.Redo();
  editor.Redo();
  CHECK(editor.text() == "AB C");
  CHECK_FALSE(editor.Redo());
}

TEST_CASE("Text that the app amends after an undo stays between its steps") {
  TextEditor editor("1");
  editor.Paste("2");
  editor.Paste("ế");
  editor.Undo();
  CHECK(editor.text() == "12");
  CHECK(editor.AmendText("1ề"));
  editor.Redo();
  CHECK(editor.text() == "12ế");
  editor.Undo();
  CHECK(editor.text() == "1ề");
  editor.Undo();
  CHECK(editor.text() == "1");
  CHECK_FALSE(editor.Undo());
}

TEST_CASE("An edit that the app takes back leaves nothing to undo") {
  TextEditor editor("1");
  Type(editor, "a");
  CHECK(editor.AmendText("1"));
  CHECK_FALSE(editor.Undo());
  CHECK(editor.text() == "1");
}

TEST_CASE("A forgotten history can be neither undone nor redone") {
  TextEditor editor;
  Type(editor, "a b");
  editor.Paste("c");
  editor.Undo();
  editor.ForgetHistory();
  CHECK_FALSE(editor.Undo());
  CHECK_FALSE(editor.Redo());
}

TEST_CASE("Erasing is one step, apart from the typing before what it erases") {
  TextEditor editor = With("abcd");
  editor.MoveTo(3, false);
  editor.Delete(CaretMotion::kPrevious);
  editor.Delete(CaretMotion::kPrevious);
  editor.Delete(CaretMotion::kNext);
  CHECK(editor.text() == "a");
  editor.Undo();
  CHECK(editor.text() == "abcd");
  CHECK(editor.selection().cursor == 3);
}

TEST_CASE("Typing over a selection is undone with the selection") {
  TextEditor editor = With("abc");
  editor.SelectAll();
  Type(editor, "xy");
  editor.Undo();
  CHECK(editor.text() == "abc");
  CHECK(editor.selected_text() == "abc");
}

TEST_CASE("A change after an undo forgets what could be redone") {
  TextEditor editor;
  Type(editor, "a");
  editor.Undo();
  Type(editor, "b");
  CHECK_FALSE(editor.Redo());
  CHECK(editor.text() == "b");
}

// Input methods. The names say which app showed the bug; see docs/design.md.

TEST_CASE("An edit deletes before it commits: chào never becomes chaoào") {
  TextEditor editor = With("chao");
  editor.ApplyEdit({.delete_before = 2, .commit = "ào"});
  CHECK(editor.text() == "chào");
  CHECK(editor.selection().cursor == 5);
}

TEST_CASE("Delete lengths are bytes of the document: lã + s becomes lá") {
  TextEditor editor = With("lã");
  editor.ApplyEdit({.delete_before = std::string("ã").size(), .commit = "á"});
  CHECK(editor.text() == "lá");
}

TEST_CASE("Deleting counts from the ends of the selection") {
  TextEditor editor = With("abcdef");
  editor.MoveTo(4, false);
  editor.MoveTo(2, true);
  SUBCASE("which stays without new text") {
    editor.ApplyEdit({.delete_before = 1, .delete_after = 1});
    CHECK(editor.text() == "acdf");
    CHECK(editor.selection() == TextSelection{.cursor = 1, .anchor = 3});
    editor.Undo();
    CHECK(editor.text() == "abcdef");
  }
  SUBCASE("which the commit replaces") {
    editor.ApplyEdit({.delete_before = 1, .delete_after = 1, .commit = "X"});
    CHECK(editor.text() == "aXf");
    CHECK(editor.selection() == TextSelection{.cursor = 2, .anchor = 2});
  }
}

TEST_CASE("Delete lengths stay in the document and between code points") {
  TextEditor editor = With("àbà");
  editor.MoveTo(2, false);
  editor.ApplyEdit({.delete_before = 1, .delete_after = 2});
  // Neither half an à before the cursor, nor half of the one after it.
  CHECK(editor.text() == "àà");
  editor.ApplyEdit({.delete_before = 4000000000, .delete_after = 4000000000});
  CHECK(editor.text().empty());
}

TEST_CASE("The preedit is shown at the cursor and is not in the document") {
  TextEditor editor = With("ab");
  editor.MoveTo(1, false);
  editor.ApplyEdit({.preedit = "chào", .preedit_cursor = TextRange{.begin = 5, .end = 5}});
  CHECK(editor.text() == "ab");
  CHECK(editor.preedit() == "chào");
  CHECK(editor.preedit_cursor() == TextRange{.begin = 5, .end = 5});
  // The next one replaces it, and an edit without one removes it.
  editor.ApplyEdit({.commit = "x", .preedit = "y"});
  CHECK(editor.text() == "axb");
  CHECK(editor.preedit() == "y");
  CHECK_FALSE(editor.preedit_cursor());
  editor.ApplyEdit({});
  CHECK(editor.preedit().empty());
  CHECK(editor.text() == "axb");
}

TEST_CASE("A preedit takes the place of the selection") {
  TextEditor editor = With("abc");
  editor.SelectAll();
  editor.ApplyEdit({.preedit = "x"});
  CHECK(editor.text().empty());
  editor.ApplyEdit({});
  CHECK(editor.Undo());
  CHECK(editor.text() == "abc");
}

TEST_CASE("A preedit cursor that makes no sense does no harm") {
  TextEditor editor;
  editor.ApplyEdit({.preedit = "à", .preedit_cursor = TextRange{.begin = 9, .end = 1}});
  CHECK(editor.preedit_cursor() == TextRange{.begin = 0, .end = 2});
  editor.ApplyEdit({.preedit = "a\nb", .preedit_cursor = TextRange{.begin = 1, .end = 1}});
  CHECK(editor.preedit() == "a b");
}

TEST_CASE("A click ends the composition where it was") {
  TextEditor editor = With("ab");
  editor.MoveTo(1, false);
  editor.ApplyEdit({.preedit = "chào"});
  editor.MoveTo(0, false);
  CHECK(editor.text() == "achàob");
  CHECK(editor.selection().cursor == 0);
  // What the input method then does happens at the new place.
  editor.ApplyEdit({.commit = "x"});
  CHECK(editor.text() == "xachàob");
}

TEST_CASE("Text set by the app drops the preedit") {
  TextEditor editor;
  editor.ApplyEdit({.preedit = "chào"});
  editor.SetText("new");
  CHECK(editor.preedit().empty());
  CHECK(editor.text() == "new");
}

// Several lines.

TextEditor Lines(std::string_view text) { return TextEditor(text, LineMode::kSeveral); }

TEST_CASE("With several lines every line break becomes one newline") {
  const std::string_view raw = "a\r\nb\rc\u2028d\ve\tf\x01\n\n";
  const std::string clean = "a\nb\nc\nd\ne f\n\n";
  CHECK(Lines(raw).text() == clean);
  TextEditor editor(LineMode::kSeveral);
  SUBCASE("set") {
    CHECK(editor.SetText(raw));
    CHECK_FALSE(editor.SetText(raw));
    CHECK_FALSE(editor.SetText(clean));
  }
  SUBCASE("amended") {
    CHECK(editor.AmendText(raw));
    CHECK_FALSE(editor.AmendText(raw));
  }
  SUBCASE("typed") { editor.Insert(raw); }
  SUBCASE("pasted") { editor.Paste(raw); }
  SUBCASE("committed") { editor.ApplyEdit({.commit = std::string(raw)}); }
  CHECK(editor.text() == clean);
  CHECK(editor.selection().cursor == clean.size());
}

TEST_CASE("A preedit stays on one line") {
  TextEditor editor(LineMode::kSeveral);
  editor.ApplyEdit({.preedit = "chào\r\nbạn\n"});
  CHECK(editor.preedit() == "chào bạn ");
  CHECK(editor.FinishPreedit());
  CHECK(editor.text() == "chào bạn ");
}

TEST_CASE("A line break is one cluster to step over and to delete") {
  TextEditor editor = Lines("ề\n\ne\u0302\u0300");
  const size_t first = std::string("ề").size();
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == first + 2);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == first + 1);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == first);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == 0);
  editor.Move(CaretMotion::kPrevious, false);
  CHECK(editor.selection().cursor == 0);
  for (const size_t expected : {first, first + 1, first + 2, editor.text().size()}) {
    editor.Move(CaretMotion::kNext, false);
    CHECK(editor.selection().cursor == expected);
  }
  editor.Move(CaretMotion::kNext, false);
  CHECK(editor.selection().cursor == editor.text().size());
  editor.MoveTo(first + 1, false);
  editor.Delete(CaretMotion::kPrevious);
  CHECK(editor.text() == "ề\ne\u0302\u0300");
  editor.Delete(CaretMotion::kNext);
  CHECK(editor.text() ==
        "ề"
        "e\u0302\u0300");
  editor.Delete(CaretMotion::kNext);
  CHECK(editor.text() == "ề");
}

TEST_CASE("The caret never lands inside a letter of a later paragraph") {
  TextEditor editor = Lines("a\n\nbe\u0302\u0300");
  editor.MoveTo(5, false);  // Between the e and its first mark.
  CHECK(editor.selection().cursor == 4);
  editor.MoveTo(2, false);  // The empty paragraph.
  CHECK(editor.selection().cursor == 2);
  editor.MoveTo(1, false);
  CHECK(editor.selection().cursor == 1);
  // SetText keeps the caret at a boundary of its paragraph.
  editor.MoveTo(3, false);
  editor.SetText("a\ne\u0302");
  CHECK(editor.selection().cursor == 2);
}

TEST_CASE("The caret moves by words across paragraphs") {
  TextEditor editor = Lines("xin chào\n\n  bạn ơi\n");
  const size_t hello = std::string("xin ").size();
  const size_t hello_end = std::string("xin chào").size();
  const size_t friend_begin = std::string("xin chào\n\n  ").size();
  const size_t friend_end = friend_begin + std::string("bạn").size();
  editor.Move(CaretMotion::kPreviousWord, false);
  CHECK(editor.selection().cursor == friend_end + 1);
  editor.Move(CaretMotion::kPreviousWord, false);
  CHECK(editor.selection().cursor == friend_begin);
  editor.Move(CaretMotion::kPreviousWord, false);
  CHECK(editor.selection().cursor == hello);
  editor.Move(CaretMotion::kNextWord, false);
  CHECK(editor.selection().cursor == hello_end);
  editor.Move(CaretMotion::kNextWord, false);
  CHECK(editor.selection().cursor == friend_end);
  editor.Move(CaretMotion::kNextWord, false);
  editor.Move(CaretMotion::kNextWord, false);
  CHECK(editor.selection().cursor == editor.text().size());
  // Nothing but line breaks before the first word.
  TextEditor blank = Lines("\n\na");
  blank.MoveTo(2, false);
  blank.Move(CaretMotion::kPreviousWord, false);
  CHECK(blank.selection().cursor == 0);
}

TEST_CASE("Start and end are those of the document") {
  TextEditor editor = Lines("a\nb\nc");
  editor.MoveTo(2, false);
  editor.Move(CaretMotion::kStart, false);
  CHECK(editor.selection().cursor == 0);
  editor.Move(CaretMotion::kEnd, false);
  CHECK(editor.selection().cursor == 5);
}

TEST_CASE("A word or a paragraph is selected within its paragraph") {
  TextEditor editor = Lines("xin chào\n\ntạm biệt");
  const size_t end = std::string("xin chào").size();
  const size_t last = end + 2;
  editor.SelectParagraphs(2, 2);
  CHECK(editor.selected_text() == "xin chào");
  editor.SelectParagraphs(end, end);  // At the line break.
  CHECK(editor.selected_text() == "xin chào");
  editor.SelectParagraphs(end + 1, end + 1);
  CHECK(editor.selection() == TextSelection{.cursor = end + 1, .anchor = end + 1});
  editor.SelectParagraphs(last, last);
  CHECK(editor.selected_text() == "tạm biệt");
  editor.SelectParagraphs(1000, 1000);
  CHECK(editor.selected_text() == "tạm biệt");
  editor.SelectWords(end, end);
  CHECK(editor.selected_text() == "chào");
  editor.SelectWords(end + 1, end + 1);
  CHECK(editor.selection() == TextSelection{.cursor = end + 1, .anchor = end + 1});
  editor.SelectWords(last, last);
  CHECK(editor.selected_text() == "tạm");
}

TEST_CASE("A selection holds the offsets in it and at its ends") {
  TextEditor editor = With("abcd");
  editor.MoveTo(1, false);
  CHECK(!editor.SelectionHolds(1));
  editor.MoveTo(3, true);
  CHECK(!editor.SelectionHolds(0));
  CHECK(editor.SelectionHolds(1));
  CHECK(editor.SelectionHolds(3));
  CHECK(!editor.SelectionHolds(4));
}

TEST_CASE("Typing after a line break starts an undo step") {
  TextEditor editor(LineMode::kSeveral);
  Type(editor, "one");
  Type(editor, "\n\n");
  Type(editor, "two");
  CHECK(editor.Undo());
  CHECK(editor.text() == "one\n\n");
  CHECK(editor.Undo());
  CHECK(editor.text().empty());
  CHECK(editor.Redo());
  CHECK(editor.Redo());
  CHECK(editor.text() == "one\n\ntwo");
}

TEST_CASE("Delete lengths cross line breaks as bytes of the document") {
  const std::string text = "lã\n\ncha\u0300o";
  TextEditor editor = Lines(text);
  editor.MoveTo(std::string("lã\n\n").size(), false);
  SUBCASE("before and after the cursor") {
    editor.ApplyEdit({.delete_before = std::string("ã\n\n").size(),
                      .delete_after = std::string("cha\u0300").size(),
                      .commit = "á\n"});
    CHECK(editor.text() == "lá\no");
    CHECK(editor.selection().cursor == std::string("lá\n").size());
  }
  SUBCASE("only deleting") {
    editor.ApplyEdit({.delete_before = 1, .delete_after = 1});
    CHECK(editor.text() == "lã\nha\u0300o");
  }
  editor.Undo();
  CHECK(editor.text() == text);
}

TEST_CASE("Indenting at the caret goes to the next multiple of four letters") {
  TextEditor editor = Lines("một\nab");
  editor.MoveTo(std::string("mộ").size(), false);
  editor.Indent();
  CHECK(editor.text() == "mộ  t\nab");
  CHECK(editor.selection().cursor == std::string("mộ  ").size());
  editor.Indent();
  CHECK(editor.text() == "mộ      t\nab");
  CHECK(editor.Undo());
  CHECK(editor.text() == "mộ  t\nab");
  CHECK(editor.Undo());
  CHECK(editor.text() == "một\nab");
  // A selection within a line is typed over.
  editor.MoveTo(0, false);
  editor.MoveTo(1, true);
  editor.Indent();
  CHECK(editor.text() == "    ột\nab");
}

TEST_CASE("Indenting a selection of several lines indents each of them, and keeps it") {
  TextEditor editor = Lines("a\n\n  b\nc\nd");
  editor.MoveTo(1, false);
  SUBCASE("up to within a line") {
    editor.MoveTo(std::string("a\n\n  b\nc").size(), true);
    editor.Indent();
    CHECK(editor.text() == "    a\n\n    b\n    c\nd");
    CHECK(editor.selected_text() == "\n\n    b\n    c");
    editor.Outdent();
    CHECK(editor.text() == "a\n\nb\nc\nd");
    CHECK(editor.selected_text() == "\n\nb\nc");
    editor.Undo();
  }
  SUBCASE("up to the start of a line, which is left out") {
    editor.MoveTo(std::string("a\n\n  b\n").size(), true);
    editor.Indent();
    CHECK(editor.text() == "    a\n\n    b\nc\nd");
    CHECK(editor.selected_text() == "\n\n    b\n");
  }
  editor.Undo();
  CHECK(editor.text() == "a\n\n  b\nc\nd");
  CHECK_FALSE(editor.CanUndo());
}

TEST_CASE("Outdenting goes back to a multiple of four, wherever the caret is in the line") {
  TextEditor editor = Lines("x\n      ab");
  editor.Outdent();
  CHECK(editor.text() == "x\n    ab");
  CHECK(editor.selection().cursor == editor.text().size());
  editor.MoveTo(3, false);  // After the first space, so not to the line before.
  editor.Outdent();
  CHECK(editor.text() == "x\nab");
  CHECK(editor.selection() == TextSelection{.cursor = 2, .anchor = 2});
  // Nothing is left to take away, and that is no step.
  editor.Outdent();
  CHECK(editor.Undo());
  CHECK(editor.text() == "x\n    ab");
}

TEST_CASE("Indenting makes the preedit part of the text first") {
  TextEditor editor = Lines("");
  editor.ApplyEdit({.preedit = "chà"});
  editor.Indent();
  CHECK(editor.text() == "chà ");
  CHECK(editor.preedit().empty());
}

TEST_CASE("Replacing a range is a step of its own and moves the selection along") {
  TextEditor editor("một hai ba");
  const size_t hai = std::string("một ").size();
  editor.MoveTo(1, false);
  editor.MoveTo(editor.text().size(), true);
  editor.ReplaceRange({.begin = hai, .end = hai + 3}, "2\n2");
  CHECK(editor.text() == "một 2 2 ba");
  CHECK(editor.selection() == TextSelection{.cursor = editor.text().size(), .anchor = 1});
  editor.Insert("!");
  CHECK(editor.Undo());
  CHECK(editor.Undo());
  CHECK(editor.text() == "một hai ba");
  CHECK_FALSE(editor.CanUndo());
  // Cut to the text and to code points: "ộ" has the bytes 1 to 4.
  editor.ReplaceRange({.begin = 99, .end = 3}, "");
  CHECK(editor.text() == "m");
  editor.ReplaceRange({.begin = 0, .end = 1}, "m");
  CHECK(editor.Undo());
  CHECK_FALSE(editor.CanUndo());
}

TEST_CASE("A range to replace is one of the document before the preedit became part of it") {
  TextEditor editor("ab cd");
  editor.MoveTo(3, false);
  editor.ApplyEdit({.preedit = "chà"});
  SUBCASE("before it") {
    editor.ReplaceRange({.begin = 0, .end = 2}, "x");
    CHECK(editor.text() == "x chàcd");
    CHECK(editor.selection() == TextSelection{.cursor = 6, .anchor = 6});
    CHECK(editor.Undo());
    CHECK(editor.text() == "ab chàcd");
  }
  SUBCASE("after it") {
    editor.ReplaceRange({.begin = 3, .end = 5}, "x");
    CHECK(editor.text() == "ab chàx");
  }
  SUBCASE("at the cursor") {
    editor.ReplaceRange({.begin = 3, .end = 3}, "x");
    CHECK(editor.text() == "ab chàxcd");
    CHECK(editor.selection() == TextSelection{.cursor = 8, .anchor = 8});
  }
  SUBCASE("around it, which takes it away") {
    editor.ReplaceRange({.begin = 1, .end = 4}, "x");
    CHECK(editor.text() == "axd");
  }
  SUBCASE("all, also with the preedit at an end") {
    editor.ApplyEdit({});
    editor.MoveTo(5, false);
    editor.ApplyEdit({.preedit = "chà"});
    editor.ReplaceRange({.begin = 0, .end = 5}, "x");
    CHECK(editor.text() == "x");
  }
  CHECK(editor.preedit().empty());
}

TEST_CASE("A selection is set as offsets of the document before the preedit became part of it") {
  TextEditor editor("ab cd");
  editor.MoveTo(3, false);
  editor.ApplyEdit({.preedit = "chà"});
  editor.Select({.cursor = 99, .anchor = 1});
  CHECK(editor.text() == "ab chàcd");
  CHECK(editor.selection() == TextSelection{.cursor = 9, .anchor = 1});
  editor.ApplyEdit({});
  editor.Select({.cursor = 2, .anchor = 6});  // 6 is inside "à".
  CHECK(editor.selection() == TextSelection{.cursor = 2, .anchor = 5});
}

TEST_CASE("A document of digits leaves out all else") {
  TextEditor editor("a1b2\n", LineMode::kOne, true);
  CHECK(editor.text() == "12");
  editor.Insert("3");
  editor.Paste(" 4,5\u0665");
  CHECK(editor.text() == "12345");
  editor.SetText("-67");
  CHECK(editor.text() == "67");
  editor.ApplyEdit({.preedit = "x8"});
  CHECK(editor.preedit() == "8");
  editor.ApplyEdit({.commit = "8a"});
  CHECK(editor.text() == "678");
}

TEST_CASE("Text without a digit replaces and deletes nothing in a document of digits") {
  TextEditor editor("12", LineMode::kOne, true);
  // An input method without a preedit types "as" for an a with an accent.
  editor.ApplyEdit({.commit = "a"});
  editor.ApplyEdit({.delete_before = 1, .commit = "á"});
  CHECK(editor.text() == "12");
  editor.SelectAll();
  editor.Insert("a");
  editor.Paste("b c");
  editor.ApplyEdit({.commit = "d"});
  editor.ApplyEdit({.preedit = "e"});
  editor.ReplaceRange({.begin = 0, .end = 2}, "f");
  CHECK(editor.text() == "12");
  CHECK(editor.preedit().empty());
  CHECK(editor.selected_text() == "12");
  CHECK_FALSE(editor.CanUndo());
  // To delete is still possible.
  editor.ApplyEdit({.delete_before = 1});
  editor.ReplaceRange({.begin = 0, .end = 1}, "");
  CHECK(editor.text() == "2");
}

}  // namespace
}  // namespace mimikit
