#include "platform/wayland/text_input_state.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>
#include <vector>

#include "text/unicode.hpp"

namespace mimikit {
namespace {

// The protocol has whole pixels. Covers all of `rect`, which is never empty.
Rect WholePixels(const Rect& rect) {
  const float left = std::floor(rect.x);
  const float top = std::floor(rect.y);
  return {.x = left,
          .y = top,
          .width = std::max(std::ceil(rect.x + rect.width) - left, 1.0F),
          .height = std::max(std::ceil(rect.y + rect.height) - top, 1.0F)};
}

}  // namespace

SurroundingText CutSurroundingText(const std::string& text, TextSelection selection) {
  if (text.size() <= kMaxSurroundingText) {
    return {.text = text, .cursor = selection.cursor, .anchor = selection.anchor};
  }
  const size_t first = std::min(selection.cursor, selection.anchor);
  const size_t last = std::max(selection.cursor, selection.anchor);
  size_t begin = 0;
  size_t end = 0;
  if (last - first <= kMaxSurroundingText) {
    // What the selection leaves goes half to each side, and more to one if the other needs less.
    const size_t spare = kMaxSurroundingText - (last - first);
    const size_t after = std::min(text.size() - last, spare - std::min(first, spare / 2));
    begin = first - std::min(first, spare - after);
    end = last + after;
  } else if (selection.anchor < selection.cursor) {
    begin = selection.cursor - kMaxSurroundingText;
    end = selection.cursor;
  } else {
    begin = selection.cursor;
    end = selection.cursor + kMaxSurroundingText;
  }
  // The clusters at the cuts may be incomplete, so they are left out, but nothing up to the cursor.
  while (!IsCodePointBoundary(text, begin)) {
    ++begin;
  }
  end = FloorCodePoint(text, end);
  const std::vector<size_t> boundaries =
    GraphemeBoundaries(std::string_view(text).substr(begin, end - begin));
  const size_t start = begin;
  if (begin > 0) {
    begin = std::min(start + boundaries[1], selection.cursor);
  }
  if (end < text.size()) {
    end = std::max(start + boundaries[boundaries.size() - 2], selection.cursor);
  }
  return {.text = text.substr(begin, end - begin),
          .cursor = selection.cursor - begin,
          .anchor = std::clamp(selection.anchor, begin, end) - begin};
}

void TextInputState::Enter(TextInputClient* client) {
  entered_ = true;
  // Compositors may not do so themselves on leave, and the input method would go on composing.
  reset_ = std::exchange(left_enabled_, false);
  client_ = client;
}

void TextInputState::Leave() {
  if (enabled_ && client_ != nullptr) {
    peer_.EndComposition();
  }
  // Nothing may be requested until the next enter.
  entered_ = false;
  // A second leave, as after the window was destroyed, must not forget what the first one saw.
  left_enabled_ = left_enabled_ || enabled_ || reset_;
  enabled_ = false;
  reset_ = false;
  composing_ = false;
  client_ = nullptr;
  pending_ = {};
}

void TextInputState::Reset() {
  Leave();
  // The new object was never enabled, and its serials count its own commits.
  left_enabled_ = false;
  commits_ = 0;
}

void TextInputState::SetClient(TextInputClient* client) {
  if (client != client_) {
    client_ = client;
    reset_ = reset_ || enabled_;
  }
}

void TextInputState::Changed(TextChangeCause cause) {
  changed_ = true;
  if (cause == TextChangeCause::kOther) {
    cause_ = cause;
    // That has ended the composition. Input methods ignore the cause, so only this tells them.
    reset_ = reset_ || (composing_ && enabled_);
    composing_ = false;
  }
}

void TextInputState::Flush() {
  if (!entered_) {
    return;
  }
  if (reset_) {
    // On its own, or the input method would take the new field for the old one.
    peer_.Disable();
    Commit();
    enabled_ = false;
    composing_ = false;
  }
  if (client_ == nullptr) {
    return;
  }
  if (!enabled_) {
    enabled_ = true;
    pending_ = {};
    peer_.Enable();
    Send(MakeReport());
    enable_serial_ = commits_;
    return;
  }
  // `kOther` is only there while there is a change.
  if (stale_ && cause_ != TextChangeCause::kOther) {
    return;
  }
  if (!changed_ && WholePixels(client_->GetCaretRect()) == sent_.cursor) {
    return;
  }
  const Report report = MakeReport();
  if (report == sent_) {
    changed_ = false;
    cause_ = TextChangeCause::kInputMethod;
    return;
  }
  if (cause_ == TextChangeCause::kOther) {
    peer_.SetOtherCause();
  }
  Send(report);
}

TextInputState::Report TextInputState::MakeReport() const {
  Report report{.cursor = WholePixels(client_->GetCaretRect()),
                .password = client_->password(),
                .multiline = client_->multiline()};
  if (!report.password) {
    report.surrounding = CutSurroundingText(client_->text(), client_->selection());
  }
  return report;
}

// Sends all of it every time: compositors differ in what they keep from one commit to the next.
void TextInputState::Send(const Report& report) {
  // For an empty field too: without it the field would count as unable to tell its text.
  if (!report.password) {
    peer_.SetSurroundingText(report.surrounding);
  }
  peer_.SetContentType(report.password, report.multiline);
  peer_.SetCursorRectangle(report.cursor);
  sent_ = report;
  Commit();
}

void TextInputState::Commit() {
  peer_.Commit();
  ++commits_;
  reset_ = false;
  changed_ = false;
  stale_ = false;
  cause_ = TextChangeCause::kInputMethod;
}

void TextInputState::PreeditString(const char* text, int32_t cursor_begin, int32_t cursor_end) {
  pending_.preedit = text != nullptr ? text : "";
  pending_.preedit_cursor.reset();
  if (cursor_begin >= 0 && cursor_end >= 0) {
    pending_.preedit_cursor = {.begin = static_cast<size_t>(cursor_begin),
                               .end = static_cast<size_t>(cursor_end)};
  }
}

void TextInputState::CommitString(const char* text) {
  pending_.commit = text != nullptr ? text : "";
}

void TextInputState::DeleteSurroundingText(uint32_t before, uint32_t after) {
  pending_.delete_before = before;
  pending_.delete_after = after;
}

void TextInputState::Done(uint32_t serial) {
  const TextInputEdit edit = std::exchange(pending_, {});
  // Meant for the field before this one, if it was sent before this one was enabled. The
  // difference is right across the wrap of the counters.
  if (!enabled_ || reset_ || static_cast<int32_t>(serial - enable_serial_) < 0) {
    return;
  }
  stale_ = serial != commits_;
  composing_ = !edit.preedit.empty();  // First, as the app may end it in response.
  peer_.Edit(edit);
}

}  // namespace mimikit
