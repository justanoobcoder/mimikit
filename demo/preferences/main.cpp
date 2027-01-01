// The settings of an input method, as a whole app would have them: a sidebar, switches with
// descriptions, tables to edit in place, shortcuts to record, and changes that are checked, saved
// and taken back. Saving only keeps them in memory.

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

constexpr float kSidebarWidth = 200;
constexpr float kKeyWidth = 160;    // Of the first column of the replacements.
constexpr float kModeWidth = 200;   // Of the second column of the programs.
constexpr float kDelayWidth = 90;   // Of the third one.
constexpr float kRemoveWidth = 64;  // Of the button at the end of a row.
constexpr float kShortcutWidth = 180;
constexpr int kMaxDelay = 1000;  // In milliseconds.

// Of what went well.
constexpr ui::Color kGreen{.red = 0.19F, .green = 0.64F, .blue = 0.42F};

constexpr std::string_view kLogo =
  R"(<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64">
       <rect width="64" height="64" rx="14" fill="#1c7ed6"/>
       <g fill="none" stroke="#fff" stroke-width="6" stroke-linecap="round" stroke-linejoin="round">
         <circle cx="32" cy="40" r="12"/><path d="M22 20l10-8 10 8"/>
       </g>
     </svg>)";

enum class Page { kGeneral, kReplacements, kWords, kPrograms, kAdvanced, kAbout };

struct PageItem {
  Page page = Page::kGeneral;
  std::string title{};

  bool operator==(const PageItem&) const = default;
};

// The signals of a row live here and not in its widgets, which go when it is scrolled away.
struct Replacement {
  int id = 0;
  ui::Signal<std::string> key{std::string()};
  ui::Signal<std::string> text{std::string()};
  ui::FocusHandle focus{};  // Of the field for the key.
};

struct Word {
  int id = 0;
  ui::Signal<std::string> text{std::string()};
  ui::Signal<bool> editing{false};
  ui::Signal<std::string> draft{std::string()};
};

struct Program {
  int id = 0;
  std::string name{};
  ui::Signal<int> mode{0};
  ui::Signal<std::string> delay{std::string()};  // Empty for none.
};

// What is saved of the rows above.
struct SavedReplacement {
  std::string key{};
  std::string text{};

  bool operator==(const SavedReplacement&) const = default;
};

struct SavedProgram {
  std::string name{};
  int mode = 0;
  std::string delay{};

  bool operator==(const SavedProgram&) const = default;
};

using Shortcut = std::optional<ui::Shortcut>;

struct ShortcutEntry {
  std::string title{};
  std::string note{};
  ui::Shortcut standard{};
  ui::Signal<Shortcut> value{std::nullopt};
};

struct Preferences {
  ui::Signal<int> display{0};
  ui::Signal<bool> free_marks{true};
  ui::Signal<bool> new_style{true};
  ui::Signal<bool> backspace_removes_tone{false};
  ui::Signal<bool> w_as_u{false};
  ui::Signal<bool> w_at_start{false};
  ui::Signal<bool> brackets{false};
  ui::Signal<bool> brackets_at_start{false};
  ui::Signal<bool> spelling{true};
  ui::Signal<bool> restore_with_digits{true};
  ui::Signal<bool> raw_after_slash{true};
  ui::Signal<bool> edit_words{true};
  ui::Signal<bool> capitalize{false};
  ui::Signal<bool> new_program_english{false};
  ui::Signal<bool> replace{true};
  ui::Signal<bool> replace_case{true};
  ui::Signal<bool> replace_on_punctuation{true};
  ui::Signal<bool> replace_not_in_paths{true};
  ui::Signal<int> backend{0};
  ui::Signal<bool> log{false};
  ui::Signal<bool> log_sensitive{false};
  ui::Signal<std::vector<Replacement>> replacements{std::vector<Replacement>()};
  ui::Signal<std::vector<Word>> words{std::vector<Word>()};
  ui::Signal<std::vector<Program>> programs{std::vector<Program>()};
  std::array<ShortcutEntry, 3> shortcuts{
    ShortcutEntry{.title = "Mở menu chế độ",
                  .note = "Chọn chế độ gõ cho ứng dụng đang dùng.",
                  .standard = {.control = true, .key = "`"}},
    ShortcutEntry{.title = "Tăng delay +1 ms",
                  .note = "Dùng khi ứng dụng đang dùng bị nuốt chữ.",
                  .standard = {.control = true, .alt = true, .key = "="}},
    ShortcutEntry{.title = "Bật/tắt tiếng Việt",
                  .note = "Chuyển VI ⟷ EN cho ứng dụng đang dùng.",
                  .standard = {.control = true, .key = " "}}};
  // What is searched for, or typed to add it.
  ui::Signal<std::string> word_search{std::string()};
  ui::Signal<std::string> program_search{std::string()};
  // Why something was not done. Any change clears it, also of what was typed for it.
  ui::Signal<std::string> error{std::string()};
  ui::Signal<int> next_id{0};

  int NextId() const {
    const int id = next_id.Peek();
    next_id.set(id + 1);
    return id;
  }
};

// Compares settings with what was saved of them.
class Changes {
 public:
  template <typename T>
  void Track(const ui::Signal<T>& signal) {
    Track<T>([signal] { return signal.get(); },
             [signal](T value) { signal.set(std::move(value)); });
  }

  // For what is more than one signal: `read` returns the value to save, `write` puts it back.
  template <typename T>
  void Track(const std::function<T()>& read, std::function<void(T)> write) {
    const ui::Signal<T> saved(ui::Untracked(read));
    settings_.push_back({.read = [read] { read(); },
                         .changed = [read, saved] { return read() != saved.get(); },
                         .save = [read, saved] { saved.set(ui::Untracked(read)); },
                         .revert = [write = std::move(write), saved] { write(saved.Peek()); }});
  }

  // Subscribes the running effect to all settings.
  void Read() const {
    for (const Setting& setting : settings_) {
      setting.read();
    }
  }

  bool Any() const {
    return std::ranges::any_of(settings_, [](const Setting& setting) { return setting.changed(); });
  }

  void Save() const {
    for (const Setting& setting : settings_) {
      setting.save();
    }
  }

  // Leaves what did not change alone, so that its rows stay as they are.
  void Revert() const {
    for (const Setting& setting : settings_) {
      if (ui::Untracked(setting.changed)) {
        setting.revert();
      }
    }
  }

 private:
  struct Setting {
    std::function<void()> read{};
    std::function<bool()> changed{};
    std::function<void()> save{};
    std::function<void()> revert{};
  };

  std::vector<Setting> settings_;
};

bool IsDelay(const std::string& text) {
  int delay = 0;
  const char* const end = text.data() + text.size();
  const auto [rest, error] = std::from_chars(text.data(), end, delay);
  return text.empty() || (error == std::errc() && rest == end && delay >= 0 && delay <= kMaxDelay);
}

// Returns why the settings cannot be saved, or nothing.
std::string FindProblem(const Preferences& preferences) {
  std::vector<std::string> keys;
  for (const Replacement& item : preferences.replacements.Peek()) {
    const std::string key = item.key.Peek();
    if (key.empty()) {
      if (!item.text.Peek().empty()) {
        return "\"" + item.text.Peek() + "\" chưa có từ gõ tắt";
      }
    } else if (std::ranges::contains(keys, key)) {
      return "Từ gõ tắt \"" + key + "\" bị trùng";
    }
    keys.push_back(key);
  }
  for (const Program& program : preferences.programs.Peek()) {
    if (!IsDelay(program.delay.Peek())) {
      return "Delay của " + program.name + " phải là số từ 0 đến " + std::to_string(kMaxDelay) +
             " (ms), hoặc để trống";
    }
  }
  return "";
}

// Returns why `wanted` cannot be the shortcut at `place`, or nothing.
std::string FindProblem(const Preferences& preferences, std::size_t place,
                        const ui::Shortcut& wanted) {
  // An input method that only knows the function keys and what ASCII has.
  const bool function_key = wanted.key.size() > 1 && wanted.key[0] == 'F';
  if (!function_key && wanted.key.size() != 1) {
    return "Phím này không dùng làm phím tắt được";
  }
  for (std::size_t i = 0; i < preferences.shortcuts.size(); ++i) {
    const ShortcutEntry& other = preferences.shortcuts[i];
    if (i != place && other.value.Peek() == wanted) {
      return ui::ShortcutLabel(wanted) + " đang dùng cho \"" + other.title + "\"";
    }
  }
  return "";
}

ui::Element Card(ui::Element content) {
  return ui::Box({.fill = ui::ThemeColor::kCard, .border = ui::ThemeColor::kBorder, .radius = 10},
                 std::move(content));
}

ui::Element Note(ui::Prop<std::string> text) {
  return ui::Text(std::move(text), {.size = 12, .color = ui::ThemeColor::kSecondaryText});
}

ui::Element PageTitle(std::string title, std::string note) {
  return ui::Column({.gap = 4}, ui::Text(std::move(title), {.size = 22, .weight = 700}),
                    ui::Text(std::move(note), {.color = ui::ThemeColor::kSecondaryText}));
}

struct SettingOptions {
  std::string title{};
  std::string note{};
  // A setting that depends on another one is further in, and grey while that is off.
  std::optional<ui::Signal<bool>> needs{};
};

// One part of a card: a title and a note at the left, and a control at the right.
ui::Element Setting(SettingOptions options, ui::Element control) {
  const auto color = [needs = options.needs](ui::ThemeColor on) {
    return [needs, on] { return !needs || needs->get() ? on : ui::ThemeColor::kDisabledText; };
  };
  const bool noted = !options.note.empty();
  return ui::Box(
    {.padding = {.left = options.needs ? 40.0F : 16.0F, .top = 10, .right = 16, .bottom = 10}},
    ui::Row(
      {.gap = 16, .align = ui::Align::kCenter},
      ui::Grow(ui::Column(
        {.gap = 2}, ui::Text(std::move(options.title), {.color = color(ui::ThemeColor::kText)}),
        ui::If(noted,
               [note = std::move(options.note), color] {
                 return ui::Text(note,
                                 {.size = 12, .color = color(ui::ThemeColor::kSecondaryText)});
               }))),
      std::move(control)));
}

ui::Element SwitchSetting(SettingOptions options, const ui::Signal<bool>& on) {
  ui::Prop<bool> disabled{false};
  if (options.needs) {
    disabled = [needs = *options.needs] { return !needs.get(); };
  }
  ui::Element control =
    ui::Switch({.on = on, .disabled = std::move(disabled), .accessible_name = options.title});
  return Setting(std::move(options), std::move(control));
}

// A part of a card that only tells something, which can be copied.
ui::Element Fact(std::string title, std::string text) {
  return ui::Box({.padding = {.left = 16, .top = 10, .right = 16, .bottom = 10}},
                 ui::Column({.gap = 2}, ui::Text(std::move(title)),
                            ui::Text(std::move(text), {.size = 12,
                                                       .color = ui::ThemeColor::kSecondaryText,
                                                       .selectable = true})));
}

ui::Element SelectSetting(SettingOptions options, std::vector<std::string> items,
                          const ui::Signal<int>& selected) {
  ui::Element control = ui::Box({.width = 180}, ui::Select({.items = std::move(items),
                                                            .selected = selected,
                                                            .accessible_name = options.title}));
  return Setting(std::move(options), std::move(control));
}

ui::Element General(const Preferences& preferences) {
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28}, PageTitle("Chung", "Cách hiển thị và quy tắc bỏ dấu khi gõ."),
    Card(SelectSetting({.title = "Chế độ gõ",
                        .note = "Không gạch chân: chữ hiện thẳng trong văn bản. Có gạch chân: chữ "
                                "tạm, xác nhận khi kết thúc từ."},
                       {"Không gạch chân", "Có gạch chân"}, preferences.display)),
    Card(ui::Column(
      {},
      SwitchSetting({.title = "Bỏ dấu tự do",
                     .note = "Gõ phím dấu ở bất kỳ đâu trong từ, ví dụ hoangf → hoàng."},
                    preferences.free_marks),
      ui::Separator(),
      SwitchSetting({.title = "Đặt dấu oà, uý (thay vì òa, úy)",
                     .note = "Bật: hoà, khoẻ, thuý. Tắt: hòa, khỏe, thúy."},
                    preferences.new_style),
      ui::Separator(),
      SwitchSetting({.title = "Backspace xoá dấu thanh",
                     .note = "Backspace khi đang gõ một từ có dấu thanh thì xoá dấu thanh trước, "
                             "vd: tiếng → tiêng. Từ không có dấu thanh thì xoá như thường."},
                    preferences.backspace_removes_tone),
      ui::Separator(),
      SwitchSetting({.title = "Gõ w thành ư",
                     .note = "Phím w không bỏ dấu cho nguyên âm nào thì thành ư, vd: nhw → như."},
                    preferences.w_as_u),
      SwitchSetting({.title = "Cả ở đầu từ",
                     .note = "w đứng đầu từ cũng thành ư. Tắt thì gõ web, wow vẫn giữ nguyên w.",
                     .needs = preferences.w_as_u},
                    preferences.w_at_start),
      ui::Separator(),
      SwitchSetting({.title = "Gõ [ ] { } thành ơ ư Ơ Ư",
                     .note = "Vd: t[ → tơ, nh] → như. Gõ lại dấu ngoặc lần nữa để lấy lại dấu "
                             "ngoặc ([[ → [)."},
                    preferences.brackets),
      SwitchSetting({.title = "Cả ở đầu từ",
                     .note = "Dấu ngoặc đứng đầu từ cũng thành ơ, ư ([n → ơn). Tắt thì dấu ngoặc "
                             "đầu từ giữ nguyên.",
                     .needs = preferences.brackets},
                    preferences.brackets_at_start),
      ui::Separator(),
      SwitchSetting({.title = "Kiểm tra chính tả",
                     .note = "Chữ có dấu mà không phải tiếng Việt được trả về các phím đã gõ, vd: "
                             "core gõ ra cỏe → core. Từ muốn giữ thì thêm vào trang Từ điển."},
                    preferences.spelling),
      ui::Separator(),
      SwitchSetting({.title = "Trả lại phím khi chữ dính với số",
                     .note = "Chữ gõ liền với số được trả về các phím đã gõ, vd: má20 → mas20, "
                             "17hí → 17his."},
                    preferences.restore_with_digits),
      ui::Separator(),
      SwitchSetting({.title = "Gõ nguyên phím sau / đầu từ",
                     .note = "Từ bắt đầu bằng / ở đầu dòng hoặc sau dấu cách được gõ nguyên phím "
                             "tới dấu cách tiếp theo, cho lệnh và đường dẫn, vd: cd /usr/share."},
                    preferences.raw_after_slash),
      ui::Separator(),
      SwitchSetting({.title = "Sửa dấu từ đã gõ",
                     .note = "Đặt con trỏ ngay sau một từ rồi gõ dấu để sửa (vd: chao| + f → "
                             "chào). Cần ứng dụng hỗ trợ surrounding text."},
                    preferences.edit_words),
      ui::Separator(),
      SwitchSetting({.title = "Tự động viết hoa sau Enter . ! ?",
                     .note = "Chữ đầu tiên gõ sau Enter, hoặc sau . ! ? và dấu cách, được viết hoa "
                             "(vd: xin chào. bạn → xin chào. Bạn)."},
                    preferences.capitalize),
      ui::Separator(),
      SwitchSetting({.title = "Ứng dụng mới bắt đầu ở EN",
                     .note = "Ứng dụng chưa từng bật/tắt tiếng Việt thì gõ tiếng Anh."},
                    preferences.new_program_english)))));
}

template <typename T>
void Remove(const ui::Signal<std::vector<T>>& list, int id) {
  std::vector<T> left = list.Peek();
  std::erase_if(left, [id](const T& item) { return item.id == id; });
  list.set(std::move(left));
}

ui::Element RemoveButton(std::function<void()> remove) {
  return ui::Box({.width = kRemoveWidth},
                 ui::Button({.label = "Xoá", .on_click = std::move(remove)}));
}

ui::Element Heading(ui::Prop<std::string> text) {
  return ui::Text(std::move(text),
                  {.size = 12, .weight = 700, .color = ui::ThemeColor::kSecondaryText});
}

ui::Insets RowPadding() { return {.left = 14, .top = 4, .right = 14, .bottom = 4}; }

// A field to search in, and a button that adds something. Enter calls `submit`.
ui::Element SearchBar(const ui::Signal<std::string>& search, std::string placeholder,
                      std::function<void()> add, ui::Prop<bool> disabled = false,
                      std::function<void()> submit = {}) {
  return ui::Row(
    {.gap = 8},
    ui::Grow(ui::TextField(
      {.value = search, .placeholder = std::move(placeholder), .on_submit = std::move(submit)})),
    ui::Button({.label = "+ Thêm",
                .on_click = std::move(add),
                .disabled = std::move(disabled),
                .kind = ui::ButtonKind::kPrimary}));
}

// Such as "11", or "3/11" while a search hides some.
template <typename T>
std::function<std::string()> Count(const ui::Computed<std::vector<T>>& found,
                                   const ui::Signal<std::vector<T>>& all) {
  return [found, all] {
    const std::size_t shown = found.get().size();
    const std::size_t total = all.get().size();
    return (shown == total ? "" : std::to_string(shown) + "/") + std::to_string(total);
  };
}

// A card that fills the rest of a page: a heading, and a list or what to tell while it is empty.
template <typename T>
ui::Element Table(ui::Element heading, const ui::Computed<std::vector<T>>& found,
                  const ui::Signal<std::vector<T>>& all, std::string none_yet,
                  std::string none_found, const std::function<ui::Element()>& list) {
  const auto empty = [found] { return found.get().empty(); };
  return ui::Grow(Card(ui::Column(
    {.padding = 1},
    ui::Box({.padding = {.left = 14, .top = 8, .right = 14, .bottom = 8}}, std::move(heading)),
    ui::Separator(),
    ui::If(empty,
           [all, none_yet = std::move(none_yet), none_found = std::move(none_found)] {
             return ui::Grow(ui::Column(
               {.padding = 16, .justify = ui::Justify::kCenter},
               ui::Text(
                 [all, none_yet, none_found] { return all.get().empty() ? none_yet : none_found; },
                 {.color = ui::ThemeColor::kSecondaryText, .align = ui::TextAlign::kCenter})));
           }),
    ui::If([empty] { return !empty(); }, [list] { return ui::Grow(list()); }))));
}

ui::Element ReplacementRow(const Replacement& item,
                           const ui::Signal<std::vector<Replacement>>& list) {
  const auto duplicate = [list, item] {
    const std::string key = item.key.get();
    return !key.empty() && std::ranges::any_of(list.get(), [&](const Replacement& other) {
      return other.id != item.id && other.key.get() == key;
    });
  };
  return ui::Box(
    {.padding = RowPadding()},
    ui::Row({.gap = 8, .align = ui::Align::kCenter},
            ui::Box({.width = kKeyWidth}, ui::TextField({.value = item.key,
                                                         .placeholder = "vd: cty",
                                                         .invalid = duplicate,
                                                         .focus = item.focus,
                                                         .frame = ui::FieldFrame::kOnFocus,
                                                         .accessible_name = "Từ gõ tắt"})),
            ui::Grow(ui::TextField({.value = item.text,
                                    .placeholder = "vd: công ty",
                                    .frame = ui::FieldFrame::kOnFocus,
                                    .accessible_name = "Thay bằng"})),
            RemoveButton([list, id = item.id] { Remove(list, id); })));
}

ui::Element Replacements(const Preferences& preferences) {
  const ui::Signal<std::string> search{std::string()};
  const auto list = preferences.replacements;
  const ui::Computed<std::vector<Replacement>> found([list, search] {
    std::vector<Replacement> items = list.get();
    // What is typed into a row does not make it go: only a new search does.
    std::erase_if(items, [part = search.get()](const Replacement& item) {
      return !item.key.Peek().contains(part) && !item.text.Peek().contains(part);
    });
    return items;
  });
  const auto add = [preferences, list, search] {
    search.set("");
    const Replacement added{.id = preferences.NextId()};
    list.Update([&](std::vector<Replacement>& items) { items.insert(items.begin(), added); });
    added.focus.Focus();
  };
  const auto count = Count(found, list);
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Gõ tắt", "Từ gõ tắt được thay khi nhấn Space, Enter hoặc (nếu bật) dấu câu."),
    Card(ui::Column(
      {}, SwitchSetting({.title = "Bật gõ tắt"}, preferences.replace), ui::Separator(),
      SwitchSetting({.title = "Tự viết hoa theo từ gõ tắt",
                     .note = "cty → công ty, Cty → Công Ty, CTY → CÔNG TY.",
                     .needs = preferences.replace},
                    preferences.replace_case),
      ui::Separator(),
      SwitchSetting({.title = "Bung gõ tắt khi gõ dấu câu",
                     .note = "Ngoài Space và Enter, cả , . ? ! ; : ' \" ) ] } (vd: dc, → được,).",
                     .needs = preferences.replace},
                    preferences.replace_on_punctuation),
      ui::Separator(),
      SwitchSetting({.title = "Không bung gõ tắt trong tên miền, đường dẫn",
                     .note = "Từ gõ tắt dính ngay sau . : / @ _ - # \\ = $ ~ ` thì giữ nguyên "
                             "(vd: example.com.vn, user@vn, src/vn).",
                     .needs = preferences.replace},
                    preferences.replace_not_in_paths))),
    SearchBar(search, "Tìm theo từ gõ tắt hoặc nội dung…", add),
    Table(ui::Row({.gap = 8}, ui::Box({.width = kKeyWidth}, Heading("Từ gõ tắt")),
                  ui::Grow(Heading("Thay bằng")), Note([count] { return count() + " mục"; })),
          found, list, "Chưa có từ gõ tắt nào. Bấm \"+ Thêm\" để tạo.", "Không có mục nào khớp.",
          [found, list] {
            return ui::ListView(found, &Replacement::id,
                                [list](const ui::Signal<Replacement>& row) {
                                  return ReplacementRow(row.Peek(), list);
                                },
                                {.accessible_name = "Các từ gõ tắt"});
          })));
}

// Returns why `text` cannot be a word of the list, apart from the one with `id`, or nothing.
std::string FindProblem(const std::vector<Word>& words, const std::string& text, int id) {
  if (text.empty() || text.contains(' ')) {
    return "Mỗi mục là một từ";
  }
  if (text.starts_with('#')) {
    return "Từ không được bắt đầu bằng #";
  }
  if (std::ranges::any_of(
        words, [&](const Word& word) { return word.id != id && word.text.Peek() == text; })) {
    return "\"" + text + "\" đã có trong danh sách";
  }
  return "";
}

// A word with a button that turns it into a field.
ui::Element WordRow(const Word& word, const Preferences& preferences) {
  const auto list = preferences.words;
  const ui::FocusHandle focus;
  const auto edit = [word, focus] {
    word.draft.set(word.text.Peek());
    word.editing.set(true);
    focus.Focus();
  };
  const auto finish = [word, list, error = preferences.error] {
    std::string problem = FindProblem(list.Peek(), word.draft.Peek(), word.id);
    if (!problem.empty()) {
      error.set(std::move(problem));
      return;
    }
    error.set("");
    word.text.set(word.draft.Peek());
    word.editing.set(false);
  };
  return ui::Box(
    {.padding = RowPadding()},
    ui::Row({.gap = 8, .align = ui::Align::kCenter},
            ui::If([word] { return !word.editing.get(); },
                   [word] { return ui::Grow(ui::Text(word.text, {.max_lines = 1})); }),
            ui::If([word] { return !word.editing.get(); },
                   [edit] { return ui::Button({.label = "Sửa", .on_click = edit}); }),
            ui::If([word] { return !word.editing.get(); },
                   [list, id = word.id] { return RemoveButton([list, id] { Remove(list, id); }); }),
            ui::If(word.editing,
                   [word, focus, finish] {
                     return ui::Grow(ui::TextField({.value = word.draft,
                                                    .on_submit = finish,
                                                    .focus = focus,
                                                    .accessible_name = "Từ"}));
                   }),
            ui::If(word.editing,
                   [finish] {
                     return ui::Button(
                       {.label = "Xong", .on_click = finish, .kind = ui::ButtonKind::kPrimary});
                   }),
            ui::If(word.editing, [word] {
              return ui::Button({.label = "Huỷ", .on_click = [word] { word.editing.set(false); }});
            })));
}

ui::Element Words(const Preferences& preferences) {
  const auto search = preferences.word_search;
  const auto list = preferences.words;
  const ui::Computed<std::vector<Word>> found([list, search] {
    std::vector<Word> items = list.get();
    std::erase_if(
      items, [part = search.get()](const Word& word) { return !word.text.Peek().contains(part); });
    return items;
  });
  const auto add = [preferences, list, search] {
    const std::string text = search.Peek();
    std::string problem = FindProblem(list.Peek(), text, -1);
    if (!problem.empty()) {
      preferences.error.set(std::move(problem));
      return;
    }
    search.set("");
    list.Update([&](std::vector<Word>& items) {
      items.insert(items.begin(),
                   {.id = preferences.NextId(), .text = ui::Signal<std::string>(text)});
    });
  };
  const auto count = Count(found, list);
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Từ điển",
              "Từ trong danh sách luôn được coi là tiếng Việt, không bị trả về các phím đã gõ (vd: "
              "thêm fải thì gõ fair ra fải). Dấu đặt ở chữ nào cũng được."),
    SearchBar(
      search, "Tìm, hoặc nhập từ rồi nhấn Enter để thêm (vd: moẹ)…", add,
      [search] { return search.get().empty(); }, add),
    Table(Heading([count] { return "Từ · " + count(); }), found, list,
          "Chưa có từ nào. Nhập từ vào ô phía trên rồi nhấn Enter để thêm.",
          "Không có từ nào khớp. Nhấn Enter để thêm.", [found, preferences] {
            return ui::ListView(found, &Word::id,
                                [preferences](const ui::Signal<Word>& row) {
                                  return WordRow(row.Peek(), preferences);
                                },
                                {.accessible_name = "Các từ"});
          })));
}

// The first letter of the program, for one without an icon.
ui::Element Badge(const std::string& name) {
  // With the bytes that continue it in UTF-8.
  std::size_t end = 1;
  while (end < name.size() && (static_cast<unsigned char>(name[end]) & 0xC0U) == 0x80U) {
    ++end;
  }
  std::string letter = name.substr(0, end);
  if (end == 1) {
    letter[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(letter[0])));
  }
  return ui::Box(
    {.fill = ui::ThemeColor::kAccent, .radius = 6, .width = 28, .height = 28},
    ui::Row({.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
            ui::Text(std::move(letter), {.weight = 700, .color = ui::ThemeColor::kOnAccent})));
}

// Records the shortcut at `place`, unless something else has it.
ui::Element ShortcutSetting(const Preferences& preferences, std::size_t place) {
  const ShortcutEntry& entry = preferences.shortcuts[place];
  const auto accept = [preferences, place](const ui::Shortcut& wanted) {
    preferences.error.set(FindProblem(preferences, place, wanted));
    return preferences.error.Peek().empty();
  };
  const auto reset = [accept, value = entry.value, standard = entry.standard] {
    if (accept(standard)) {
      value.set(standard);
    }
  };
  const auto explain = [error = preferences.error] {
    error.set("Phím tắt cần kèm Ctrl, Alt hoặc Super (trừ F1–F12)");
  };
  return Setting(
    {.title = entry.title, .note = entry.note},
    ui::Row({.gap = 8},
            ui::Box({.width = kShortcutWidth}, ui::ShortcutField({.value = entry.value,
                                                                  .accept = accept,
                                                                  .on_missing_modifier = explain,
                                                                  .prompt = "Nhấn tổ hợp phím…",
                                                                  .accessible_name = entry.title})),
            ui::Button({.label = "Mặc định", .on_click = reset})));
}

ui::Element ProgramRow(const Program& item, const ui::Signal<std::vector<Program>>& list) {
  return ui::Box(
    {.padding = RowPadding()},
    ui::Row(
      {.gap = 12, .align = ui::Align::kCenter}, Badge(item.name),
      ui::Grow(ui::Text(item.name, {.max_lines = 1})),
      ui::Box({.width = kModeWidth},
              ui::Select({.items = std::vector<std::string>{"Theo cấu hình chung", "Preedit",
                                                            "Forward", "Virtkey", "Surrounding",
                                                            "Direct (tắt tiếng Việt)"},
                          .selected = item.mode,
                          .accessible_name = "Chế độ"})),
      ui::Box({.width = kDelayWidth},
              ui::TextField({.value = item.delay,
                             .placeholder = "0",
                             .digits_only = true,
                             .invalid = [delay = item.delay] { return !IsDelay(delay.get()); },
                             .accessible_name = "Delay (ms)"})),
      RemoveButton([list, id = item.id] { Remove(list, id); })));
}

ui::Element Programs(const Preferences& preferences) {
  const auto search = preferences.program_search;
  const auto list = preferences.programs;
  const ui::Computed<std::vector<Program>> found([list, search] {
    std::vector<Program> items = list.get();
    std::erase_if(items,
                  [part = search.get()](const Program& item) { return !item.name.contains(part); });
    return items;
  });
  const auto add = [preferences, list, search] {
    const std::string name = search.Peek();
    if (std::ranges::contains(list.Peek(), name, &Program::name)) {
      preferences.error.set("\"" + name + "\" đã có trong danh sách");
      return;
    }
    search.set("");
    list.Update([&](std::vector<Program>& items) {
      items.insert(items.begin(), {.id = preferences.NextId(), .name = name});
    });
  };
  // Enter in a search that found something is no wish to add.
  const auto submit = [found, search, add] {
    if (found.Peek().empty() && !search.Peek().empty()) {
      add();
    }
  };
  const auto count = Count(found, list);
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Ứng dụng",
              "Chế độ và delay riêng cho từng ứng dụng. Để đổi phím tắt, bấm vào ô "
              "rồi nhấn tổ hợp mới (Esc để huỷ)."),
    Card(ui::Column({}, ShortcutSetting(preferences, 0), ui::Separator(),
                    ShortcutSetting(preferences, 1), ui::Separator(),
                    ShortcutSetting(preferences, 2))),
    SearchBar(
      search, "Tìm, hoặc nhập tên chương trình để thêm…", add,
      [search] { return search.get().empty(); }, submit),
    Table(ui::Row({.gap = 12}, ui::Grow(Heading([count] { return "Ứng dụng · " + count(); })),
                  ui::Box({.width = kModeWidth}, Heading("Chế độ")),
                  ui::Box({.width = kDelayWidth}, Heading("Delay (ms)")),
                  ui::Box({.width = kRemoveWidth}, ui::Text(""))),
          found, list, "Chưa có ứng dụng nào. Nhập tên chương trình vào ô phía trên để thêm.",
          "Không có ứng dụng nào khớp. Nhấn Enter để thêm.", [found, list] {
            return ui::ListView(
              found, &Program::id,
              [list](const ui::Signal<Program>& row) { return ProgramRow(row.Peek(), list); },
              {.accessible_name = "Các ứng dụng"});
          })));
}

ui::Element Advanced(const Preferences& preferences) {
  const std::string directory = "~/.config/example/";
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Nâng cao", "Cách thay chữ ở chế độ không gạch chân và chẩn đoán lỗi."),
    Card(SelectSetting(
      {.title = "Backend",
       .note = "Forward chuyển phím xoá cho ứng dụng, không cần quyền gì. Virtkey bấm phím qua "
               "virtual keyboard của compositor. Surrounding chỉ đúng với ứng dụng hỗ trợ."},
      {"Tự động", "Forward", "Virtkey", "Surrounding"}, preferences.backend)),
    Card(ui::Column({},
                    SwitchSetting({.title = "Nhật ký gỡ lỗi",
                                   .note = "Ghi chi tiết từng phím ra stderr / journalctl."},
                                  preferences.log),
                    SwitchSetting({.title = "Ghi cả ô nhạy cảm",
                                   .note = "Ghi cả chữ gõ trong ô nhạy cảm, như của cửa sổ ẩn "
                                           "danh. Ô mật khẩu không bao giờ được ghi.",
                                   .needs = preferences.log},
                                  preferences.log_sensitive))),
    Card(ui::Column({}, Fact("File cấu hình", directory + "settings.conf"), ui::Separator(),
                    Fact("Bảng gõ tắt", directory + "replacements.conf"), ui::Separator(),
                    Fact("Từ điển", directory + "words.conf"), ui::Separator(),
                    Fact("Chế độ theo ứng dụng", directory + "programs.conf")))));
}

ui::Element About(const ui::ImageSource& logo, ui::App& app) {
  const std::string source = "https://github.com/justanoobcoder/mimikit";
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28},
    Card(ui::Box(
      {.padding = {.left = 16, .top = 28, .right = 16, .bottom = 24}},
      ui::Column(
        {.gap = 8, .align = ui::Align::kCenter},
        ui::Image(logo, {.size = ui::Size{.width = 88, .height = 88}}),
        ui::Text("Tuỳ chọn", {.size = 26, .weight = 700}),
        ui::Text("Bộ gõ tiếng Việt Telex", {.color = ui::ThemeColor::kSecondaryText}),
        ui::Box(
          {.fill = ui::ThemeColor::kAccent,
           .radius = 10,
           .padding = {.left = 10, .top = 3, .right = 10, .bottom = 3}},
          ui::Text("Bản demo", {.size = 12, .weight = 600, .color = ui::ThemeColor::kOnAccent}))))),
    Card(ui::Column(
      {},
      Setting(
        {.title = "Mã nguồn", .note = source},
        ui::Button({.label = "Mở trang web", .on_click = [&app, source] { app.OpenUrl(source); }})),
      ui::Separator(), Fact("Giấy phép", "MIT"), ui::Separator(), Fact("Giao diện", "mimikit")))));
}

// Pale blue text is only readable on the dark sidebar.
ui::Element Sidebar(const ui::Signal<std::optional<Page>>& page, const ui::Computed<bool>& dark,
                    const ui::ImageSource& logo) {
  return ui::Box(
    {.fill = ui::ThemeColor::kSidebar, .padding = ui::Insets::All(16), .width = kSidebarWidth},
    ui::
      Column({.gap = 16},
             ui::Row({.gap = 10, .align = ui::Align::kCenter},
                     ui::Image(logo, {.size = ui::Size{.width = 28, .height = 28}}),
                     ui::Column({}, ui::Text("Tuỳ chọn", {.size = 16, .weight = 700}),
                                Note("Bộ gõ Telex"))),
             ui::Grow(ui::ListView(
               std::vector<PageItem>{{.page = Page::kGeneral, .title = "Chung"},
                                     {.page = Page::kReplacements, .title = "Gõ tắt"},
                                     {.page = Page::kWords, .title = "Từ điển"},
                                     {.page = Page::kPrograms, .title = "Ứng dụng"},
                                     {.page = Page::kAdvanced, .title = "Nâng cao"},
                                     {.page = Page::kAbout, .title = "Giới thiệu"}},
               &PageItem::page,
               [page, dark](const ui::Signal<PageItem>& row) {
                 const PageItem item = row.Peek();
                 return ui::Box({.padding = {.left = 24, .top = 11, .right = 8, .bottom = 11}},
                                ui::Text(item.title, {.color = [page, dark, wanted = item.page] {
                                           return page.get() == wanted && dark.get()
                                                    ? ui::ThemeColor::kAccent
                                                    : ui::ThemeColor::kText;
                                         }}));
               },
               {.selected = page,
                .row_style = ui::RowStyle::kSidebar,
                .accessible_name = "Trang"}))));
}

// What was done or went wrong, and the buttons for all pages.
ui::Element BottomBar(const Preferences& preferences, const Changes& changes,
                      std::function<void()> close) {
  const ui::Computed<bool> dirty([changes] { return changes.Any(); });
  const ui::Signal<std::string> done{std::string()};
  const auto save = [preferences, changes, done] {
    std::string problem = FindProblem(preferences);
    if (problem.empty()) {
      changes.Save();
      done.set("Đã lưu và áp dụng");
    }
    preferences.error.set(std::move(problem));
  };
  const auto revert = [changes, done] {
    changes.Revert();
    done.set("Đã hoàn tác về nội dung đã lưu");
  };
  const auto clean = [dirty] { return !dirty.get(); };
  const auto text = [error = preferences.error, dirty, done] {
    std::string problem = error.get();
    if (!problem.empty()) {
      return problem;
    }
    return dirty.get() ? "Có thay đổi chưa lưu" : done.get();
  };
  const auto color = [error = preferences.error, dirty] -> ui::ThemedColor {
    if (!error.get().empty()) {
      return ui::ThemeColor::kError;
    }
    return dirty.get() ? ui::ThemedColor(ui::ThemeColor::kSecondaryText) : kGreen;
  };
  return ui::Box({.padding = {.left = 28, .top = 12, .right = 20, .bottom = 12}},
                 ui::Row({.gap = 8, .align = ui::Align::kCenter},
                         ui::Grow(ui::Text(text, {.color = color, .max_lines = 1})),
                         ui::Button({.label = "Hoàn tác", .on_click = revert, .disabled = clean}),
                         ui::Button({.label = "Lưu & áp dụng",
                                     .on_click = save,
                                     .disabled = clean,
                                     .kind = ui::ButtonKind::kPrimary}),
                         ui::Button({.label = "Đóng", .on_click = std::move(close)})));
}

// Closes the window, unless there is something to save: then a dialog asks first.
struct Closing {
  ui::Signal<bool> open{true};
  ui::Signal<bool> asking{false};
};

ui::Element AskToDiscard(const Closing& closing) {
  return ui::Dialog({.open = closing.asking, .title = "Bỏ thay đổi chưa lưu?"}, [closing] {
    return ui::Row(
      {.gap = 8, .justify = ui::Justify::kEnd},
      ui::Button({.label = "Sửa tiếp", .on_click = [closing] { closing.asking.set(false); }}),
      ui::Button({.label = "Bỏ thay đổi",
                  .on_click = [closing] { closing.open.set(false); },
                  .kind = ui::ButtonKind::kPrimary}));
  });
}

ui::Element Content(const Preferences& preferences, const Changes& changes, const Closing& closing,
                    const std::function<bool()>& may_close, ui::App& app) {
  const auto close = [closing, may_close] {
    if (may_close()) {
      closing.open.set(false);
    }
  };
  const ui::Signal<std::optional<Page>> page{Page::kGeneral};
  const ui::ImageSource logo = ui::ImageSource::Bytes(kLogo);
  const auto show = [page](Page wanted, std::function<ui::Element()> build) {
    return ui::If([page, wanted] { return page.get() == wanted; },
                  [build = std::move(build)] { return ui::Grow(build()); });
  };
  return ui::Row({}, Sidebar(page, app.dark(), logo),
                 ui::Grow(ui::Column(
                   {}, show(Page::kGeneral, [preferences] { return General(preferences); }),
                   show(Page::kReplacements, [preferences] { return Replacements(preferences); }),
                   show(Page::kWords, [preferences] { return Words(preferences); }),
                   show(Page::kPrograms, [preferences] { return Programs(preferences); }),
                   show(Page::kAdvanced, [preferences] { return Advanced(preferences); }),
                   show(Page::kAbout, [logo, &app] { return About(logo, app); }), ui::Separator(),
                   BottomBar(preferences, changes, close), AskToDiscard(closing))));
}

void SetReplacements(const Preferences& preferences, const std::vector<SavedReplacement>& saved) {
  std::vector<Replacement> items;
  items.reserve(saved.size());
  for (const SavedReplacement& item : saved) {
    items.push_back({.id = preferences.NextId(),
                     .key = ui::Signal<std::string>(item.key),
                     .text = ui::Signal<std::string>(item.text)});
  }
  preferences.replacements.set(std::move(items));
}

void SetWords(const Preferences& preferences, const std::vector<std::string>& saved) {
  std::vector<Word> items;
  items.reserve(saved.size());
  for (const std::string& text : saved) {
    items.push_back({.id = preferences.NextId(), .text = ui::Signal<std::string>(text)});
  }
  preferences.words.set(std::move(items));
}

void SetPrograms(const Preferences& preferences, const std::vector<SavedProgram>& saved) {
  std::vector<Program> items;
  items.reserve(saved.size());
  for (const SavedProgram& item : saved) {
    items.push_back({.id = preferences.NextId(),
                     .name = item.name,
                     .mode = ui::Signal<int>(item.mode),
                     .delay = ui::Signal<std::string>(item.delay)});
  }
  preferences.programs.set(std::move(items));
}

Preferences Examples() {
  Preferences preferences;
  for (const ShortcutEntry& entry : preferences.shortcuts) {
    entry.value.set(entry.standard);
  }
  SetReplacements(preferences, {{"kbt", "không biết"},
                                {"hnay", "hôm nay"},
                                {"ko", "không"},
                                {"trc", "trước"},
                                {"mn", "mọi người"},
                                {"vn", "việt nam"},
                                {"tv", "tiếng việt"},
                                {"cty", "công ty"},
                                {"htrc", "hôm trước"},
                                {"ng", "người"},
                                {"dc", "được"}});
  SetWords(preferences, {"fải", "moẹ", "đắk", "lắk", "wá"});
  std::vector<SavedProgram> programs;
  for (const char* name : {"browser", "calculator", "editor", "files", "image-viewer", "mail",
                           "music", "notes", "office-writer", "terminal", "video"}) {
    programs.push_back({.name = name, .mode = static_cast<int>(programs.size() % 6)});
  }
  programs.back().delay = "3";
  SetPrograms(preferences, programs);
  return preferences;
}

Changes TrackAll(const Preferences& preferences) {
  Changes changes;
  changes.Track(preferences.display);
  changes.Track(preferences.backend);
  for (const ui::Signal<bool>& on :
       {preferences.free_marks, preferences.new_style, preferences.backspace_removes_tone,
        preferences.w_as_u, preferences.w_at_start, preferences.brackets,
        preferences.brackets_at_start, preferences.spelling, preferences.restore_with_digits,
        preferences.raw_after_slash, preferences.edit_words, preferences.capitalize,
        preferences.new_program_english, preferences.replace, preferences.replace_case,
        preferences.replace_on_punctuation, preferences.replace_not_in_paths, preferences.log,
        preferences.log_sensitive}) {
    changes.Track(on);
  }
  for (const ShortcutEntry& entry : preferences.shortcuts) {
    changes.Track(entry.value);
  }
  changes.Track<std::vector<SavedReplacement>>(
    [list = preferences.replacements] {
      std::vector<SavedReplacement> saved;
      for (const Replacement& item : list.get()) {
        saved.push_back({.key = item.key.get(), .text = item.text.get()});
      }
      return saved;
    },
    [preferences](const std::vector<SavedReplacement>& saved) {
      SetReplacements(preferences, saved);
    });
  changes.Track<std::vector<std::string>>(
    [list = preferences.words] {
      std::vector<std::string> saved;
      for (const Word& word : list.get()) {
        saved.push_back(word.text.get());
      }
      return saved;
    },
    [preferences](const std::vector<std::string>& saved) { SetWords(preferences, saved); });
  changes.Track<std::vector<SavedProgram>>(
    [list = preferences.programs] {
      std::vector<SavedProgram> saved;
      for (const Program& item : list.get()) {
        saved.push_back({.name = item.name, .mode = item.mode.get(), .delay = item.delay.get()});
      }
      return saved;
    },
    [preferences](const std::vector<SavedProgram>& saved) { SetPrograms(preferences, saved); });
  return changes;
}

}  // namespace

int main() {
  auto app = ui::App::Create(
    {.id = "dev.mimikit.preferences", .accent = ui::Color{.red = 0.38F, .green = 0.8F, .blue = 1}});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const Preferences preferences = Examples();
  const Changes changes = TrackAll(preferences);
  const ui::Effect forget_error([&] {
    changes.Read();
    preferences.word_search.get();
    preferences.program_search.get();
    for (const Word& word : preferences.words.get()) {
      word.editing.get();
      word.draft.get();
    }
    preferences.error.set("");
  });
  const Closing closing;
  const auto may_close = [changes, closing] {
    const bool dirty = changes.Any();
    closing.asking.set(dirty);
    return !dirty;
  };
  app->OpenWindow({.open = closing.open,
                   .on_close = may_close,
                   .title = "Preferences",
                   .size = {1020, 900},
                   .min_size = {820, 460}},
                  [&] { return Content(preferences, changes, closing, may_close, *app); });
  return app->Run();
}
