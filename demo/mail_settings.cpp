// The settings of a mail app: a dialog over the window, with a sidebar and cards. "Export" and
// "Import" choose a file with the dialog of the desktop, and write and read one. No mail is sent.
// The accounts are sorted by dragging.

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <fstream>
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

// The panel of the dialog has a line of 1 around it and round corners of 10; what fills it goes up
// to the line.
constexpr float kWidth = 858;
constexpr float kHeight = 618;
constexpr float kCornerRadius = 9;
constexpr float kSidebarWidth = 209;

// Returns the color 0xRRGGBB.
constexpr ui::Color Rgb(unsigned int hex) {
  const auto channel = [hex](unsigned int shift) {
    return static_cast<float>((hex >> shift) & 0xFFU) / 255;
  };
  return {.red = channel(16), .green = channel(8), .blue = channel(0)};
}

constexpr ui::Color kAccent = Rgb(0x8B7CFF);
constexpr ui::Color kPage = Rgb(0x0E0E14);
constexpr ui::Color kSidebar = Rgb(0x101017);
constexpr ui::Color kCard = Rgb(0x17171F);
constexpr ui::Color kLine = Rgb(0x27272F);
constexpr ui::Color kButtonLine = Rgb(0x3E3E45);
constexpr ui::Color kChosen = Rgb(0x201E35);
constexpr ui::Color kNothing{.alpha = 0};

// The sizes of the text of the mails: the default and the ends of the slider.
constexpr int kTextSize = 14;
constexpr int kSmallestText = 12;
constexpr int kLargestText = 24;
constexpr int kTextStep = 2;

struct Page {
  std::string title{};
  ui::ImageSource icon{};
};

// An icon of 16 by 16 made of lines.
ui::ImageSource Lines(std::string_view path) {
  return ui::ImageSource::Bytes(
    std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" fill="none" )"
                R"(stroke="black" stroke-width="1.3" stroke-linecap="round" )"
                R"(stroke-linejoin="round"><path d=")") +
    std::string(path) + R"("/></svg>)");
}

std::vector<Page> Pages() {
  return {
    {"General", Lines("M2 4h6M11 4h3M9.5 2.5v3M2 8h2M7 8h7M5.5 6.5v3M2 12h6M11 12h3M9.5 10.5v3")},
    {"Accounts", Lines("M6 7.5a2.5 2.5 0 1 0 0-5a2.5 2.5 0 1 0 0 5M1.5 13.5a4.5 4.5 0 0 1 9 0"
                       "M11 2.8a2.5 2.5 0 0 1 0 4.4M12.5 9.7a4.5 4.5 0 0 1 2 3.8")},
    {"Appearance", Lines("M1.5 8C4 2.7 12 2.7 14.5 8C12 13.3 4 13.3 1.5 8"
                         "M8 6a2 2 0 1 0 0 4a2 2 0 1 0 0-4")},
    {"Reading", Lines("M8 4v9.5M1.5 2.5h4.5a2 2 0 0 1 2 2a2 2 0 0 1 2-2h4.5v9.5h-4.5a2 2 0 0 0-2 "
                      "1.5a2 2 0 0 0-2-1.5H1.5zM3.5 5.5H6M3.5 8.5H6M10 5.5h2.5M10 8.5h2.5")},
    {"Composing", Lines("M2 14l1-4 8-8 3 3-8 8zM9.5 3.5l3 3")},
    {"Notifications", Lines("M4 6.5a4 4 0 0 1 8 0c0 3 1.5 4.5 1.5 4.5h-11S4 9.5 4 6.5"
                            "M6.8 13.5a1.4 1.4 0 0 0 2.4 0")},
    {"Privacy & Security", Lines("M8 1.5l5.5 2V8c0 3-2.3 5.2-5.5 6.5C4.8 13.2 2.5 11 2.5 8V3.5z")},
    {"Assistants MCP", Lines("M7 3l1.3 3.7L12 8l-3.7 1.3L7 13l-1.3-3.7L2 8l3.7-1.3z"
                             "M12.5 1.5v3M11 3h3M12.5 11.5v3M11 13h3")},
    {"Shortcuts", Lines("M1.5 3.5h13v9h-13zM4 6h.1M6.5 6h.1M9 6h.1M11.5 6h.1M4 8.2h.1M6.5 8.2h.1"
                        "M9 8.2h.1M11.5 8.2h.1M5 10.5h6")},
    {"About", Lines("M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M8 7.5v3.5M8 5h.1")},
    {"Diagnostics", Lines("M2.5 2h11v12h-11zM5.5 2v12M8 5h3.5M8 8h3.5M8 11h3.5")},
  };
}

std::vector<std::string> SwipeActions() {
  return {"None", "Done", "Snooze", "Trash", "Read", "Star"};
}

struct Settings {
  ui::Signal<int> check{0};
  ui::Signal<int> keep{5};
  ui::Signal<int> save{2};
  ui::Signal<bool> animate{true};
  ui::Signal<int> swipe_right{1};
  ui::Signal<int> swipe_left{2};
  ui::Signal<int> full_swipe_left{3};
  ui::Signal<bool> mouse{true};
  ui::Signal<double> text_size{kTextSize};  // Of the mails, in pixels per em.
};

// The names in the file. A choice is saved as its place, which is below `count`.
struct Choice {
  const char* key = nullptr;
  ui::Signal<int> value;
  int count = 0;
};

struct Flag {
  const char* key = nullptr;
  ui::Signal<bool> value;
};

std::array<Choice, 6> Choices(const Settings& settings) {
  return {{{"check_mail", settings.check, 4},
           {"keep_mail", settings.keep, 6},
           {"save_attachments", settings.save, 3},
           {"swipe_right", settings.swipe_right, 6},
           {"swipe_left", settings.swipe_left, 6},
           {"full_swipe_left", settings.full_swipe_left, 6}}};
}

std::array<Flag, 2> Flags(const Settings& settings) {
  return {{{"animated_pictures", settings.animate}, {"swipe_with_mouse", settings.mouse}}};
}

std::string ToJson(const Settings& settings) {
  std::string text = "{";
  const auto add = [&text](const char* key, const std::string& value) {
    text += std::string(text.size() > 1 ? "," : "") + "\n  \"" + key + "\": " + value;
  };
  for (const Choice& choice : Choices(settings)) {
    add(choice.key, std::to_string(choice.value.Peek()));
  }
  for (const Flag& flag : Flags(settings)) {
    add(flag.key, flag.value.Peek() ? "true" : "false");
  }
  add("mail_text_size", std::to_string(std::lround(settings.text_size.Peek())));
  return text + "\n}\n";
}

// Returns what follows `key` in what ToJson wrote; empty if the key is not there. This is no JSON
// parser: an app would use one.
std::string_view ValueOf(std::string_view text, std::string_view key) {
  const std::size_t at = text.find("\"" + std::string(key) + "\":");
  if (at == std::string_view::npos) {
    return {};
  }
  text.remove_prefix(at + key.size() + 3);
  text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
  return text.substr(0, text.find_first_of(",}\n"));
}

// The same for a whole number, if there is one.
std::optional<int> NumberOf(std::string_view text, std::string_view key) {
  const std::string_view value = ValueOf(text, key);
  int number = 0;
  const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
  if (error != std::errc() || end != value.data() + value.size()) {
    return std::nullopt;
  }
  return number;
}

// Takes over the settings in `text`: all of them, or none if one is missing or wrong.
bool FromJson(std::string_view text, const Settings& settings) {
  std::vector<std::function<void()>> changes;
  for (const Choice& choice : Choices(settings)) {
    const std::optional<int> place = NumberOf(text, choice.key);
    if (!place || *place < 0 || *place >= choice.count) {
      return false;
    }
    changes.emplace_back([signal = choice.value, place = *place] { signal.set(place); });
  }
  for (const Flag& flag : Flags(settings)) {
    const std::string_view value = ValueOf(text, flag.key);
    if (value != "true" && value != "false") {
      return false;
    }
    changes.emplace_back([signal = flag.value, on = value == "true"] { signal.set(on); });
  }
  const std::optional<int> size = NumberOf(text, "mail_text_size");
  if (!size || *size < kSmallestText || *size > kLargestText) {
    return false;
  }
  changes.emplace_back([signal = settings.text_size, size = *size] { signal.set(size); });
  for (const auto& change : changes) {
    change();
  }
  return true;
}

// These two run on a worker.
bool Write(const std::string& path, const std::string& text) {
  std::ofstream file(path, std::ios::binary);
  file << text;
  file.close();
  return !file.fail();
}

std::expected<std::string, std::string> Read(const std::string& path) {
  constexpr std::size_t kMost = 65536;  // Far more than the settings need.
  std::ifstream file(path, std::ios::binary);
  std::string text(kMost, '\0');
  file.read(text.data(), static_cast<std::streamsize>(text.size()));
  if (!file.is_open() || file.bad()) {
    return std::unexpected("Could not read " + path);
  }
  text.resize(static_cast<std::size_t>(file.gcount()));
  return text;
}

// What exporting and importing need.
struct Backup {
  ui::App& app;
  Settings settings{};
  ui::Signal<bool> busy{false};  // While a dialog is open or a file is read or written.
  ui::Signal<std::string> note{std::string()};

  void End(std::string text) const {
    note.set(std::move(text));
    busy.set(false);
  }

  // Calls `use` with the path that was chosen, if there is one.
  std::function<void(const ui::FileResult&)> Then(
    std::function<void(const std::string& path)> use) const {
    busy.set(true);
    note.set("");
    return [backup = *this, use = std::move(use)](const ui::FileResult& file) {
      if (!file) {
        backup.End(file.error().message);
      } else if (!*file) {
        backup.End("");
      } else {
        use(**file);
      }
    };
  }

  static std::vector<ui::FileFilter> JsonFiles() {
    return {{.name = "JSON files", .patterns = {"*.json"}},
            {.name = "All files", .patterns = {"*"}}};
  }

  void Export() const {
    app.SaveFile({.title = "Export settings", .name = "mail-settings.json", .filters = JsonFiles()},
                 Then([backup = *this](const std::string& path) {
                   backup.app.Spawn(
                     [path, text = ToJson(backup.settings)] { return Write(path, text); },
                     [backup, path](bool written) {
                       backup.End((written ? "Exported to " : "Could not write ") + path);
                     });
                 }));
  }

  void Import() const {
    app.OpenFile({.title = "Import settings", .filters = JsonFiles()},
                 Then([backup = *this](const std::string& path) {
                   backup.app.Spawn(
                     [path] { return Read(path); },
                     [backup, path](const std::expected<std::string, std::string>& text) {
                       if (!text) {
                         backup.End(text.error());
                       } else if (FromJson(*text, backup.settings)) {
                         backup.End("Imported from " + path);
                       } else {
                         backup.End("No settings in " + path);
                       }
                     });
                 }));
  }
};

ui::Element Card(ui::Element content) {
  return ui::Box({.fill = kCard, .border = kLine, .radius = 12}, std::move(content));
}

ui::Element Line() { return ui::Box({.fill = kLine, .height = 1}, ui::Column({})); }

ui::Element Note(ui::Prop<std::string> text) {
  return ui::Text(std::move(text), {.size = 12, .color = ui::ThemeColor::kSecondaryText});
}

ui::Element Names(std::string title, ui::Prop<std::string> note) {
  return ui::Column({.gap = 1}, ui::Text(std::move(title), {.weight = 600}), Note(std::move(note)));
}

// A part of a card with the control at the right.
ui::Element Beside(std::string title, ui::Prop<std::string> note, ui::Element control) {
  return ui::Box({.padding = {.left = 16, .top = 12, .right = 16, .bottom = 12}},
                 ui::Row({.gap = 16, .align = ui::Align::kCenter},
                         ui::Grow(Names(std::move(title), std::move(note))), std::move(control)));
}

// A part of a card with the control below, for a wide one.
ui::Element Below(std::string title, std::string note, ui::Element control) {
  return ui::Box({.padding = {.left = 16, .top = 12, .right = 16, .bottom = 12}},
                 ui::Column({.gap = 12, .align = ui::Align::kStart},
                            Names(std::move(title), std::move(note)), std::move(control)));
}

ui::Element Swipe(std::string title, std::string note, const ui::Signal<int>& action) {
  ui::Element actions =
    ui::Segmented({.items = SwipeActions(), .selected = action, .accessible_name = title});
  return Below(std::move(title), std::move(note), std::move(actions));
}

ui::Element Heading(std::string text) {
  return ui::Box(
    {.padding = {.top = 12}},
    ui::Text(
      std::move(text),
      {.size = 11, .weight = 500, .family = "monospace", .color = ui::ThemeColor::kSecondaryText}));
}

// A button with an outline and no fill.
ui::Element Outlined(std::string label, const ui::Signal<bool>& busy,
                     std::function<void()> on_click) {
  return ui::Box({.border = kButtonLine, .radius = 7, .padding = ui::Insets::All(1)},
                 ui::Button({.label = std::move(label),
                             .on_click = std::move(on_click),
                             .disabled = busy,
                             .kind = ui::ButtonKind::kFlat}));
}

ui::Element General(const Backup& backup) {
  const Settings& settings = backup.settings;
  return ui::Column(
    {.gap = 16, .padding = 32}, ui::Text("General", {.size = 26, .weight = 700}),
    Card(ui::Column(
      {},
      Beside("Check for new mail", "How often the server is asked for new mail.",
             ui::Segmented({.items = {"10 s", "30 s", "1 min", "5 min"},
                            .selected = settings.check,
                            .accessible_name = "Check for new mail"})),
      Line(),
      Below("Keep mail on this computer for",
            "Older mail is removed from this computer, not from the server.",
            ui::Segmented(
              {.items = {"3 months", "6 months", "1 year", "2 years", "5 years", "Everything"},
               .selected = settings.keep,
               .accessible_name = "Keep mail on this computer for"})),
      Line(),
      Below("Save attachments to",
            "The folder an attachment is saved to, or a file picker each time.",
            ui::Segmented({.items = {"Downloads", "Other…", "Ask each time"},
                           .selected = settings.save,
                           .accessible_name = "Save attachments to"})),
      Line(),
      Beside("Play animated pictures",
             "Plays animated GIFs and WebPs in mail. Every frame is kept in memory, up to 32 MB a "
             "picture. Applies to mail opened afterwards.",
             ui::Switch({.on = settings.animate, .accessible_name = "Play animated pictures"})))),
    Heading("SWIPE ACTIONS"),
    Card(ui::Column(
      {}, Swipe("Swipe right", "A full swipe runs it.", settings.swipe_right), Line(),
      Swipe("Swipe left", "The button beside the conversation.", settings.swipe_left), Line(),
      Swipe("Full swipe left", "The button at the edge. A full swipe runs it.",
            settings.full_swipe_left),
      Line(),
      Beside("Swipe with the mouse", "Press a conversation and move sideways to swipe it.",
             ui::Switch({.on = settings.mouse, .accessible_name = "Swipe with the mouse"})))),
    Heading("BACKUP"),
    Card(Below(
      "Back up settings",
      "Preferences, accounts, signatures, addresses, label colours and swipe actions, in one file. "
      "Passwords and mail stay out. The file is not encrypted.",
      ui::Column(
        {.gap = 10},
        ui::Row({.gap = 8}, Outlined("Export…", backup.busy, [backup] { backup.Export(); }),
                Outlined("Import…", backup.busy, [backup] { backup.Import(); })),
        ui::If([note = backup.note] { return !note.get().empty(); },
               [note = backup.note] { return Note(note); })))));
}

ui::Element Appearance(const ui::Signal<double>& text_size) {
  constexpr float kSliderWidth = 172;
  const auto note = [text_size] {
    const int size = static_cast<int>(std::lround(text_size.get()));
    return "The text of your emails: " +
           (size == kTextSize ? "default" : std::to_string(size) + " px");
  };
  return ui::Column(
    {.gap = 16, .padding = 32}, ui::Text("Appearance", {.size = 26, .weight = 700}),
    Card(Beside(
      "Mail text size", note,
      ui::Row({.gap = 8, .align = ui::Align::kCenter}, ui::Text("A", {.size = 12}),
              ui::Box({.width = kSliderWidth}, ui::Slider({.value = text_size,
                                                           .min = kSmallestText,
                                                           .max = kLargestText,
                                                           .step = kTextStep,
                                                           .marks = true,
                                                           .accessible_name = "Mail text size"})),
              ui::Text("A", {.size = 20})))));
}

struct Account {
  std::string address{};
  std::string kind{};
  ui::Color top{};  // The colors of its picture.
  ui::Color bottom{};

  bool operator==(const Account&) const = default;
};

std::vector<Account> Accounts() {
  return {{"linh@example.com", "Gmail · IMAP", Rgb(0x77747F), Rgb(0x2A2930)},
          {"minh@example.com", "Gmail · IMAP", Rgb(0x8FD0FF), Rgb(0x2F7FE0)},
          {"team@example.org", "Exchange", Rgb(0xFFC38B), Rgb(0xE0632F)},
          {"billing@example.org", "Exchange", Rgb(0xB9E08C), Rgb(0x4E9A3B)},
          {"hoa@example.net", "IMAP", Rgb(0xFFA8C5), Rgb(0xD23F77)},
          {"jobs@example.org", "Exchange", Rgb(0xC9B3FF), Rgb(0x7447D6)},
          {"news@example.net", "IMAP", Rgb(0xFFE08A), Rgb(0xC98A12)},
          {"photos@example.com", "Gmail · IMAP", Rgb(0x8CE5DA), Rgb(0x1E8F86)},
          {"support@example.org", "Exchange", Rgb(0xFF9E9E), Rgb(0xC63B3B)},
          {"travel@example.com", "Gmail · IMAP", Rgb(0xA9C1FF), Rgb(0x3F5FCB)}};
}

ui::Element IconButton(ui::ImageSource icon, std::string name) {
  return ui::Button(
    {.icon = std::move(icon), .kind = ui::ButtonKind::kFlat, .accessible_name = std::move(name)});
}

// One for all rows, so that each is decoded once.
struct AccountIcons {
  ui::ImageSource edit = Lines("M2 14l1-4 8-8 3 3-8 8zM9.5 3.5l3 3");
  ui::ImageSource sign_out = Lines("M6 2.5H3a1 1 0 0 0-1 1v9a1 1 0 0 0 1 1h3M6 8h8M11 5l3 3-3 3");
  ui::ImageSource grip = ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">)"
    R"(<g fill="black"><circle cx="5.5" cy="3.5" r="1.3"/>)"
    R"(<circle cx="10.5" cy="3.5" r="1.3"/><circle cx="5.5" cy="8" r="1.3"/>)"
    R"(<circle cx="10.5" cy="8" r="1.3"/><circle cx="5.5" cy="12.5" r="1.3"/>)"
    R"(<circle cx="10.5" cy="12.5" r="1.3"/></g></svg>)");
};

ui::Element AccountRow(const Account& account, const AccountIcons& icons) {
  constexpr float kPicture = 36;
  std::string initial(1, static_cast<char>(account.address[0] - 'a' + 'A'));
  return ui::Box(
    {.padding = {.left = 14, .top = 12, .right = 8, .bottom = 12}},
    ui::Row(
      {.gap = 12, .align = ui::Align::kCenter},
      ui::Box({.fill = account.top,
               .fill_end = account.bottom,
               .radius = kPicture / 2,
               .width = kPicture,
               .height = kPicture},
              ui::Column({.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
                         ui::Text(std::move(initial), {.size = 13, .weight = 700}))),
      ui::Grow(ui::Column({.gap = 1}, ui::Text(account.address), Note(account.kind))),
      ui::Row({}, IconButton(icons.edit, "Edit"), IconButton(icons.sign_out, "Sign out"),
              ui::DragHandle(ui::Box({.padding = {.left = 14, .top = 8, .right = 14, .bottom = 8}},
                                     ui::Icon(icons.grip, {.accessible_name = "Move"}))))));
}

ui::Element AccountsPage(const ui::Signal<std::vector<Account>>& accounts) {
  const auto move = [accounts](std::size_t from, std::size_t to) {
    std::vector<Account> list = accounts.Peek();
    ui::MoveItem(list, from, to);
    accounts.set(std::move(list));
  };
  return ui::Column(
    {.gap = 16, .padding = 32}, ui::Text("Accounts", {.size = 26, .weight = 700}),
    ui::Box({.border = kLine, .radius = 12},
            ui::Reorderable(
              accounts, [](const Account& account) { return account.address; },
              [icons = AccountIcons()](const ui::Signal<Account>& account) {
                return AccountRow(account.Peek(), icons);
              },
              {.on_move = move, .separators = true})),
    ui::Row({}, ui::Box({.fill = kAccent,
                         .fill_end = Rgb(0xFF7EB6),
                         .fill_direction = ui::GradientDirection::kRight,
                         .radius = 6},
                        ui::Clickable(
                          {}, ui::Box({.padding = {.left = 14, .top = 7, .right = 14, .bottom = 7}},
                                      ui::Text("Add account"))))));
}

ui::Element PageRow(const Page& item, int place, const ui::Signal<int>& page) {
  const auto pick = [page, place](ui::ThemedColor chosen, ui::ThemedColor other) {
    return [page, place, chosen, other] { return page.get() == place ? chosen : other; };
  };
  constexpr ui::ThemeColor kQuiet = ui::ThemeColor::kSecondaryText;
  return ui::Box(
    {.fill = pick(kChosen, kNothing), .radius = 6},
    ui::Clickable(
      {.on_click = [page, place] { page.set(place); }},
      ui::Box({.padding = {.left = 10, .top = 7, .right = 10, .bottom = 7}},
              ui::Row({.gap = 10, .align = ui::Align::kCenter},
                      ui::Icon(item.icon, {.color = pick(ui::ThemeColor::kAccent, kQuiet)}),
                      ui::Text(item.title, {.color = pick(ui::ThemeColor::kText, kQuiet)})))));
}

ui::Element SettingsPanel(const std::vector<Page>& pages, const Backup& backup) {
  const ui::Signal<int> page{0};
  const ui::Signal<std::vector<Account>> accounts{Accounts()};
  std::vector<int> places(pages.size());
  for (std::size_t i = 0; i < places.size(); ++i) {
    places[i] = static_cast<int>(i);
  }
  return ui::Row(
    {},
    ui::Box({.fill = kSidebar,
             .corners = ui::Corners{.top_left = kCornerRadius, .bottom_left = kCornerRadius},
             .padding = ui::Insets::All(12),
             .width = kSidebarWidth,
             .height = kHeight},
            ui::Column({.gap = 2}, ui::For(
                                     places, [](int place) { return place; },
                                     [pages, page](const ui::Signal<int>& row) {
                                       const int place = row.Peek();
                                       return PageRow(pages[static_cast<std::size_t>(place)], place,
                                                      page);
                                     }))),
    ui::Box({.fill = kLine, .width = 1, .height = kHeight}, ui::Column({})),
    ui::Box({.fill = kPage,
             .corners = ui::Corners{.top_right = kCornerRadius, .bottom_right = kCornerRadius},
             .width = kWidth - kSidebarWidth - 1,
             .height = kHeight},
            ui::Column({},
                       ui::If([page] { return page.get() == 0; },
                              [backup] { return ui::Grow(ui::Scroll(General(backup))); }),
                       ui::If([page] { return page.get() == 1; },
                              [accounts] { return ui::Grow(ui::Scroll(AccountsPage(accounts))); }),
                       ui::If([page] { return page.get() == 2; },
                              [size = backup.settings.text_size] { return Appearance(size); }),
                       ui::If([page] { return page.get() > 2; },
                              [] {
                                return ui::Column({.padding = 32},
                                                  Note("This page is empty in the demo."));
                              }))));
}

ui::Element Mail(std::string from, std::string subject, std::string start, float size) {
  return ui::Box(
    {.padding = {.left = 16, .top = 10, .right = 16, .bottom = 10}},
    ui::Column({.gap = 2}, ui::Text(std::move(from), {.size = size, .weight = 600, .max_lines = 1}),
               ui::Text(std::move(subject), {.size = size, .max_lines = 1}),
               ui::Text(std::move(start),
                        {.size = size, .color = ui::ThemeColor::kSecondaryText, .max_lines = 1})));
}

ui::Element Mails(float size) {
  return ui::Column(
    {}, Mail("Account team", "Your account sign-in code", "We received a request…", size),
    Mail("Linh", "Lunch on Friday?", "The place by the lake has a table…", size),
    Mail("Music", "Your subscription is confirmed", "Thank you for staying…", size),
    Mail("Minh", "Photos from the trip", "Here are the ones I promised…", size));
}

ui::Element Content(const Backup& backup) {
  const ui::Signal<bool> open{true};
  return ui::Row(
    {},
    ui::Box(
      {.width = 340},
      ui::Column({},
                 ui::Box({.padding = ui::Insets::All(12)},
                         ui::Button({.label = "Settings", .on_click = [open] { open.set(true); }})),
                 // The size of a Text is fixed, so another size makes new ones.
                 ui::For([size = backup.settings.text_size] { return std::vector{size.get()}; },
                         [](double size) { return size; },
                         [](const ui::Signal<double>& size) {
                           return Mails(static_cast<float>(size.Peek()));
                         }),
                 ui::Dialog({.open = open, .padding = 1, .accessible_name = "Settings"},
                            [backup, pages = Pages()] { return SettingsPanel(pages, backup); }))),
    ui::Box({.fill = kLine, .width = 1}, ui::Column({})));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.mail-settings",
                              .color_scheme = ui::ColorScheme::kDark,
                              .accent = kAccent,
                              .background = kPage});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const Backup backup{.app = *app};
  app->OpenWindow({.title = "Mail", .size = {1100, 760}, .min_size = {892, 652}},
                  [&backup] { return Content(backup); });
  return app->Run();
}
