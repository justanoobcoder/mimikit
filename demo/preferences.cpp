// A settings window in cards: a sidebar, switches with descriptions, tables to edit in place and
// shortcuts to record. Nothing is saved.

#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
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

enum class Page { kGeneral, kReplacements, kPrograms };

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
};

struct Program {
  int id = 0;
  std::string name{};
  ui::Signal<int> mode{0};
  ui::Signal<std::string> delay{std::string("0")};
};

using Shortcut = std::optional<ui::Shortcut>;

struct Preferences {
  ui::Signal<int> display{0};
  ui::Signal<bool> free_marks{true};
  ui::Signal<bool> new_style{true};
  ui::Signal<bool> w_as_u{false};
  ui::Signal<bool> w_at_start{false};
  ui::Signal<bool> spelling{true};
  ui::Signal<bool> replace{true};
  ui::Signal<bool> replace_case{true};
  ui::Signal<std::vector<Replacement>> replacements{std::vector<Replacement>()};
  ui::Signal<std::vector<Program>> programs{std::vector<Program>()};
  ui::Signal<Shortcut> menu{std::nullopt};
  ui::Signal<Shortcut> toggle{std::nullopt};
  ui::Signal<int> next_id{1000};
};

ui::Shortcut MenuDefault() { return {.control = true, .key = "`"}; }
ui::Shortcut ToggleDefault() { return {.super = true, .key = " "}; }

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

// One part of a card: a title and a note at the left, and a control.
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

ui::Element General(const Preferences& preferences) {
  return ui::Scroll(ui::Column(
    {.gap = 16, .padding = 28}, PageTitle("Chung", "Cách hiển thị và quy tắc bỏ dấu khi gõ."),
    Card(Setting(
      {.title = "Chế độ gõ",
       .note = "Không gạch chân: chữ hiện thẳng trong văn bản. Có gạch chân: chữ tạm, xác nhận "
               "khi kết thúc từ."},
      ui::Box({.width = 180},
              ui::Select({.items = std::vector<std::string>{"Không gạch chân", "Có gạch chân"},
                          .selected = preferences.display,
                          .accessible_name = "Chế độ gõ"})))),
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
      SwitchSetting({.title = "Gõ w thành ư",
                     .note = "Phím w không bỏ dấu cho nguyên âm nào thì thành ư, vd: nhw → như."},
                    preferences.w_as_u),
      SwitchSetting({.title = "Cả ở đầu từ",
                     .note = "w đứng đầu từ cũng thành ư. Tắt thì gõ web, wow vẫn giữ nguyên w.",
                     .needs = preferences.w_as_u},
                    preferences.w_at_start),
      ui::Separator(),
      SwitchSetting({.title = "Kiểm tra chính tả",
                     .note = "Chữ có dấu mà không phải tiếng Việt được trả về các phím đã gõ, vd: "
                             "core gõ ra cỏe → core."},
                    preferences.spelling)))));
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

// A field to search in, and a button that adds what is in it.
ui::Element SearchBar(const ui::Signal<std::string>& search, std::string placeholder,
                      std::function<void()> add) {
  return ui::Row(
    {.gap = 8}, ui::Grow(ui::TextField({.value = search, .placeholder = std::move(placeholder)})),
    ui::Button({.label = "+ Thêm", .on_click = std::move(add), .kind = ui::ButtonKind::kPrimary}));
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
  const auto add = [list, search, next = preferences.next_id] {
    std::vector<Replacement> items = list.Peek();
    items.insert(items.begin(), {.id = next.Peek(), .key = ui::Signal<std::string>(search.Peek())});
    next.set(next.Peek() + 1);
    list.set(std::move(items));
  };
  return ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Gõ tắt", "Từ gõ tắt được thay khi nhấn Space hoặc Enter."),
    Card(ui::Column({}, SwitchSetting({.title = "Bật gõ tắt"}, preferences.replace),
                    ui::Separator(),
                    SwitchSetting({.title = "Tự viết hoa theo từ gõ tắt",
                                   .note = "cty → công ty, Cty → Công Ty, CTY → CÔNG TY.",
                                   .needs = preferences.replace},
                                  preferences.replace_case))),
    SearchBar(search, "Tìm theo từ gõ tắt hoặc nội dung…", add),
    ui::Grow(Card(ui::Column(
      {.padding = 1},
      ui::Box({.padding = {.left = 14, .top = 8, .right = 14, .bottom = 8}},
              ui::Row({.gap = 8}, ui::Box({.width = kKeyWidth}, Heading("Từ gõ tắt")),
                      ui::Grow(Heading("Thay bằng")),
                      Note([found] { return std::to_string(found.get().size()) + " mục"; }))),
      ui::Separator(),
      ui::Grow(ui::ListView(found, &Replacement::id,
                            [list](const ui::Signal<Replacement>& row) {
                              const Replacement item = row.Peek();
                              return ui::Box(
                                {.padding = RowPadding()},
                                ui::Row({.gap = 8},
                                        ui::Box({.width = kKeyWidth},
                                                ui::TextField({.value = item.key,
                                                               .accessible_name = "Từ gõ tắt"})),
                                        ui::Grow(ui::TextField(
                                          {.value = item.text, .accessible_name = "Thay bằng"})),
                                        RemoveButton([list, id = item.id] { Remove(list, id); })));
                            },
                            {.accessible_name = "Các từ gõ tắt"}))))));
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

ui::Element ShortcutSetting(std::string title, std::string note, const ui::Signal<Shortcut>& value,
                            const ui::Shortcut& standard) {
  ui::Element field =
    ui::ShortcutField({.value = value, .prompt = "Nhấn tổ hợp phím…", .accessible_name = title});
  return Setting({.title = std::move(title), .note = std::move(note)},
                 ui::Row({.gap = 8}, ui::Box({.width = kShortcutWidth}, std::move(field)),
                         ui::Button({.label = "Mặc định",
                                     .on_click = [value, standard] { value.set(standard); }})));
}

ui::Element Programs(const Preferences& preferences) {
  const ui::Signal<std::string> search{std::string()};
  const auto list = preferences.programs;
  const ui::Computed<std::vector<Program>> found([list, search] {
    std::vector<Program> items = list.get();
    std::erase_if(items,
                  [part = search.get()](const Program& item) { return !item.name.contains(part); });
    return items;
  });
  const auto add = [list, search, next = preferences.next_id] {
    if (search.Peek().empty()) {
      return;
    }
    std::vector<Program> items = list.Peek();
    items.insert(items.begin(), {.id = next.Peek(), .name = search.Peek()});
    next.set(next.Peek() + 1);
    list.set(std::move(items));
  };
  return ui::Column(
    {.gap = 16, .padding = 28},
    PageTitle("Ứng dụng",
              "Chế độ và delay riêng cho từng ứng dụng. Để đổi phím tắt, bấm vào ô "
              "rồi nhấn tổ hợp mới (Esc để huỷ)."),
    Card(ui::Column({},
                    ShortcutSetting("Mở menu chế độ", "Chọn chế độ gõ cho ứng dụng đang dùng.",
                                    preferences.menu, MenuDefault()),
                    ui::Separator(),
                    ShortcutSetting("Bật/tắt tiếng Việt", "Chuyển VI ⟷ EN cho ứng dụng đang dùng.",
                                    preferences.toggle, ToggleDefault()))),
    SearchBar(search, "Tìm, hoặc nhập tên chương trình để thêm…", add),
    ui::Grow(Card(ui::Column(
      {.padding = 1},
      ui::Box({.padding = {.left = 14, .top = 8, .right = 14, .bottom = 8}},
              ui::Row({.gap = 12}, ui::Grow(Heading([found] {
                        return "Ứng dụng · " + std::to_string(found.get().size());
                      })),
                      ui::Box({.width = kModeWidth}, Heading("Chế độ")),
                      ui::Box({.width = kDelayWidth}, Heading("Delay (ms)")),
                      ui::Box({.width = kRemoveWidth}, ui::Text("")))),
      ui::Separator(),
      ui::Grow(ui::ListView(found, &Program::id,
                            [list](const ui::Signal<Program>& row) {
                              const Program item = row.Peek();
                              return ui::Box(
                                {.padding = RowPadding()},
                                ui::Row({.gap = 12, .align = ui::Align::kCenter}, Badge(item.name),
                                        ui::Grow(ui::Text(item.name, {.max_lines = 1})),
                                        ui::Box({.width = kModeWidth},
                                                ui::Select({.items =
                                                              std::vector<std::string>{
                                                                "Theo cấu hình chung", "Preedit",
                                                                "Forward", "Surrounding"},
                                                            .selected = item.mode,
                                                            .accessible_name = "Chế độ"})),
                                        ui::Box({.width = kDelayWidth},
                                                ui::TextField({.value = item.delay,
                                                               .accessible_name = "Delay (ms)"})),
                                        RemoveButton([list, id = item.id] { Remove(list, id); })));
                            },
                            {.accessible_name = "Các ứng dụng"}))))));
}

// Pale blue text is only readable on the dark sidebar.
ui::Element Sidebar(const ui::Signal<std::optional<Page>>& page, const ui::Computed<bool>& dark) {
  return ui::Box(
    {.fill = ui::ThemeColor::kSidebar, .padding = ui::Insets::All(16), .width = kSidebarWidth},
    ui::Column(
      {.gap = 16},
      ui::Column({}, ui::Text("Tuỳ chọn", {.size = 16, .weight = 700}), Note("Bộ gõ Telex")),
      ui::Grow(ui::ListView(
        std::vector<PageItem>{{.page = Page::kGeneral, .title = "Chung"},
                              {.page = Page::kReplacements, .title = "Gõ tắt"},
                              {.page = Page::kPrograms, .title = "Ứng dụng"}},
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
        {.selected = page, .row_style = ui::RowStyle::kSidebar, .accessible_name = "Trang"}))));
}

ui::Element Content(const Preferences& preferences, const ui::Computed<bool>& dark,
                    const std::function<void()>& quit) {
  const ui::Signal<std::optional<Page>> page{Page::kGeneral};
  const auto shows = [page](Page wanted) {
    return [page, wanted] { return page.get() == wanted; };
  };
  return ui::Row(
    {}, Sidebar(page, dark),
    ui::Grow(ui::Column(
      {}, ui::If(shows(Page::kGeneral), [preferences] { return ui::Grow(General(preferences)); }),
      ui::If(shows(Page::kReplacements),
             [preferences] { return ui::Grow(Replacements(preferences)); }),
      ui::If(shows(Page::kPrograms), [preferences] { return ui::Grow(Programs(preferences)); }),
      ui::Separator(),
      ui::Row({.gap = 8, .padding = 12, .justify = ui::Justify::kEnd},
              ui::Button({.label = "Hoàn tác", .disabled = true}),
              ui::Button({.label = "Lưu & áp dụng", .disabled = true}),
              ui::Button({.label = "Đóng", .on_click = quit})))));
}

Preferences Examples() {
  Preferences preferences;
  preferences.menu.set(MenuDefault());
  preferences.toggle.set(ToggleDefault());
  std::vector<Replacement> replacements;
  for (const auto& [key, text] :
       {std::pair{"kbt", "không biết"}, std::pair{"hnay", "hôm nay"}, std::pair{"ko", "không"},
        std::pair{"trc", "trước"}, std::pair{"mn", "mọi người"}, std::pair{"vn", "việt nam"},
        std::pair{"tv", "tiếng việt"}, std::pair{"cty", "công ty"}, std::pair{"htrc", "hôm trước"},
        std::pair{"ng", "người"}, std::pair{"dc", "được"}}) {
    replacements.push_back({.id = static_cast<int>(replacements.size()),
                            .key = ui::Signal<std::string>(key),
                            .text = ui::Signal<std::string>(text)});
  }
  preferences.replacements.set(std::move(replacements));
  std::vector<Program> programs;
  for (const char* name : {"browser", "calculator", "editor", "files", "image-viewer", "mail",
                           "music", "notes", "office-writer", "terminal", "video"}) {
    const int id = static_cast<int>(programs.size());
    programs.push_back({.id = id, .name = name, .mode = ui::Signal<int>(id % 4)});
  }
  preferences.programs.set(std::move(programs));
  return preferences;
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
  app->OpenWindow({.title = "Preferences", .size = {1020, 900}, .min_size = {640, 460}},
                  [&] { return Content(preferences, app->dark(), [&app] { app->Quit(); }); });
  return app->Run();
}
