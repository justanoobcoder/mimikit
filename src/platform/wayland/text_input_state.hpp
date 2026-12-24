#ifndef MIMIKIT_PLATFORM_WAYLAND_TEXT_INPUT_STATE_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_TEXT_INPUT_STATE_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// The most text that set_surrounding_text may carry, in bytes.
inline constexpr size_t kMaxSurroundingText = 4000;

// The part of a document that an input method is told.
struct SurroundingText {
  std::string text{};
  size_t cursor = 0;  // In `text`.
  size_t anchor = 0;

  bool operator==(const SurroundingText&) const = default;
};

// Returns at most kMaxSurroundingText bytes of `text` around the cursor, with the whole selection
// if it fits, cut between grapheme clusters. The anchor of a longer selection is moved to the edge.
SurroundingText CutSurroundingText(const std::string& text, TextSelection selection);

// What a field is for.
struct ContentType {
  bool password = false;
  bool multiline = false;
  bool digits_only = false;

  bool operator==(const ContentType&) const = default;
};

// The two sides that a TextInputState talks to.
class TextInputPeer {
 public:
  TextInputPeer() = default;
  TextInputPeer(const TextInputPeer&) = delete;
  TextInputPeer& operator=(const TextInputPeer&) = delete;
  virtual ~TextInputPeer() = default;

  // Requests of zwp_text_input_v3.
  virtual void Enable() = 0;
  virtual void Disable() = 0;
  virtual void SetSurroundingText(const SurroundingText& surrounding) = 0;
  // Not requested for a change by the input method, which is what a commit means without it.
  virtual void SetOtherCause() = 0;
  virtual void SetContentType(const ContentType& type) = 0;
  virtual void SetCursorRectangle(const Rect& rect) = 0;
  virtual void Commit() = 0;

  // Has the focused text field of the window apply `edit`. May call back into Changed and
  // SetClient.
  virtual void Edit(const TextInputEdit& edit) = 0;
  // Has that field keep what is being composed as text, because the input method is gone.
  virtual void EndComposition() = 0;
};

// The client's side of one zwp_text_input_v3: what is sent when. Knows no Wayland, so that tests
// can replay the event sequences of real input methods; the rules it follows are in docs/design.md.
//
// Changes are only noted when they happen and sent by Flush, which the owner calls at the end of
// every event and task: then one key makes one commit, including what the app changed in response.
// A needless commit would do harm, because it makes the serial of the next done event stale.
class TextInputState {
 public:
  // `peer` must outlive the state.
  explicit TextInputState(TextInputPeer& peer) : peer_(peer) {}
  TextInputState(const TextInputState&) = delete;
  TextInputState& operator=(const TextInputState&) = delete;
  ~TextInputState() = default;

  // The focus came to a window whose focused text field is `client`, which may be null.
  void Enter(TextInputClient* client);
  void Leave();

  // The window now has this text field focused, or none. A client is not used after it was
  // replaced.
  void SetClient(TextInputClient* client);
  // The text, cursor or selection of the client may have changed.
  void Changed(TextChangeCause cause);
  // Sends what changed, also a moved cursor rectangle, of which nobody tells.
  void Flush();

  // Events, collected until `Done`.
  void PreeditString(const char* text, int32_t cursor_begin, int32_t cursor_end);
  void CommitString(const char* text);
  void DeleteSurroundingText(uint32_t before, uint32_t after);
  void Done(uint32_t serial);

 private:
  // All that a commit tells.
  struct Report {
    SurroundingText surrounding{};  // Empty for a password.
    Rect cursor{};
    ContentType type{};

    bool operator==(const Report&) const = default;
  };

  Report MakeReport() const;
  void Send(const Report& report);
  void Commit();

  TextInputPeer& peer_;
  TextInputClient* client_ = nullptr;
  bool entered_ = false;
  bool enabled_ = false;       // The last committed enable or disable, for `client_`.
  bool reset_ = false;         // The input method must forget the last enable before the next.
  bool left_enabled_ = false;  // The window was left while a client was enabled.
  bool composing_ = false;     // The last edit had a preedit, and nobody else has ended it since.
  bool changed_ = false;       // Since the last commit.
  bool stale_ = false;         // A done event had an old serial, and none a current one since.
  TextChangeCause cause_ = TextChangeCause::kInputMethod;  // Of all changes since the last commit.
  Report sent_{};
  uint32_t commits_ = 0;        // What the compositor counts for the serial.
  uint32_t enable_serial_ = 0;  // `commits_` after the client was enabled.
  TextInputEdit pending_{};
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_TEXT_INPUT_STATE_HPP_
