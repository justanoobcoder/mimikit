// A mail window in three columns: a sidebar with folders, a list with headings between its rows,
// and the message beside it. The button at the top of the sidebar hides it, and it then comes while
// the pointer is at the left edge. "/" goes to the search. The messages are made up, and nothing is
// sent.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

constexpr float kSidebarWidth = 236;
constexpr float kListWidth = 452;
constexpr float kToolbarHeight = 51;
constexpr float kStreakThickness = 2;  // While it looks for messages.
constexpr float kRowHeight = 30;       // In the sidebar.
constexpr float kAvatarSize = 28;
constexpr float kSmallText = 11;
// Of the dialog that writes a message.
constexpr float kDraftWidth = 718;
constexpr float kDraftPadding = 20;
constexpr float kDraftRowHeight = 44;
constexpr float kDraftLabelWidth = 68;
constexpr std::chrono::milliseconds kReloadTime{2500};  // As a slow server. Quitting waits for it.

constexpr std::array<std::string_view, 2> kAccounts{"lan@example.org", "workshop@example.org"};

// An icon of 16 by 16 made of lines.
ui::ImageSource Lines(std::string_view path) {
  return ui::ImageSource::Bytes(
    std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" fill="none" )"
                R"(stroke="black" stroke-width="1.3" stroke-linecap="round" )"
                R"(stroke-linejoin="round"><path d=")") +
    std::string(path) + R"("/></svg>)");
}

struct Icons {
  ui::ImageSource inbox = Lines("M2 9h3l1 2h4l1-2h3M4 3h8l2 6v4H2V9z");
  ui::ImageSource star = Lines("M8 2l1.8 3.8 4.2.6-3 2.9.7 4.2L8 11.5l-3.7 2 .7-4.2-3-2.9 4.2-.6z");
  ui::ImageSource clock = Lines("M8 2a6 6 0 1 0 0 12A6 6 0 1 0 8 2M8 5v3l2 1.5");
  ui::ImageSource pen = Lines("M3 13l1-3 7-7 2 2-7 7zM8 14h6");
  ui::ImageSource sent = Lines("M14 2L2 7l5 2 2 5zM14 2L7 9");
  ui::ImageSource done = Lines("M3 8.5l3.5 3.5L13 4.5");
  ui::ImageSource trash = Lines("M2.5 4h11M6 4V2.5h4V4M4 4l.6 9.5h6.8L12 4M6.7 7v4M9.3 7v4");
  ui::ImageSource search = Lines("M7 2.5a4.5 4.5 0 1 0 0 9a4.5 4.5 0 1 0 0-9M10.5 10.5L14 14");
  ui::ImageSource reply = Lines("M6 4L2.5 7.5 6 11M2.5 7.5H10a3.5 3.5 0 0 1 3.5 3.5v1.5");
  ui::ImageSource forward = Lines("M10 4l3.5 3.5L10 11M13.5 7.5H6A3.5 3.5 0 0 0 2.5 11v1.5");
  ui::ImageSource unread = Lines("M2 4h12v9H2zM2 4.5l6 4.5 6-4.5");
  ui::ImageSource clip =
    Lines("M12.5 7l-5 5a2.8 2.8 0 0 1-4-4l5.5-5.5a1.9 1.9 0 0 1 2.7 2.7L6.5 10.5");
  ui::ImageSource down = Lines("M4.5 6.5L8 10l3.5-3.5");
  ui::ImageSource right = Lines("M6.5 4.5L10 8l-3.5 3.5");
  ui::ImageSource close = Lines("M4 4l8 8M12 4l-8 8");
  ui::ImageSource reload = Lines("M13 8a5 5 0 1 1-1.5-3.5L13 6M13 2.5V6H9.5");
  ui::ImageSource sidebar = Lines("M2.5 3h11v10h-11zM6.5 3v10");
  ui::ImageSource window = Lines("M9.5 2.5h4v4M13.5 2.5L8 8M7 3.5H3v9.5h9.5V9");
};

struct Message {
  int id = 0;
  std::string from{};
  std::string initials{};
  ui::Color color{};       // Of the avatar.
  ui::ImageSource logo{};  // Instead of the initials.
  std::string date{};
  std::string subject{};
  std::string text{};
  bool unread = false;
  bool attachment = false;

  bool operator==(const Message&) const = default;
};

// A row of the list: a heading, or else a message.
struct Entry {
  int id = 0;  // Below 0 for a heading.
  std::string heading{};
  Message message{};

  bool operator==(const Entry&) const = default;
};

struct Folder {
  std::string name{};
  ui::ImageSource icon{};

  bool operator==(const Folder&) const = default;
};

// The message that is being written. It is kept when its dialog closes, until it is sent or thrown
// away.
struct Draft {
  ui::Signal<std::string> from{"lan@example.org"};
  ui::Signal<std::string> to{std::string()};
  ui::Signal<bool> copies{false};  // Whether there are lines for Cc and Bcc.
  ui::Signal<std::string> cc{std::string()};
  ui::Signal<std::string> bcc{std::string()};
  ui::Signal<std::string> subject{std::string()};
  ui::Signal<std::string> text{std::string()};
  ui::Signal<std::string> attachment{std::string()};  // The names of the files.
  ui::FocusHandle to_field;

  void Clear() const {
    for (const auto& line : {to, cc, bcc, subject, text, attachment}) {
      line.set("");
    }
    copies.set(false);
  }
};

// What the parts of the window share.
struct State {
  ui::Signal<std::string> query{std::string()};
  ui::Signal<bool> only_unread{false};
  ui::Signal<bool> loading{false};
  ui::Signal<bool> sidebar{true};  // Whether it stays, or only comes when the pointer is there.
  ui::Signal<float> sidebar_width{kSidebarWidth};
  ui::Signal<float> list_width{kListWidth};
  ui::Signal<std::vector<int>> messages{std::vector<int>{}};  // The selected ones.
  ui::Signal<std::optional<std::string>> account{"lan@example.org"};
  ui::Signal<std::optional<std::string>> folder{"Inbox"};
  // The messages that were swiped away or chosen in a menu, those of the last time at the end.
  ui::Signal<std::vector<std::vector<int>>> removed{std::vector<std::vector<int>>{}};
  ui::Signal<bool> writing{false};
  Draft draft{};
  ui::Signal<int> scrollbars{1};  // A ui::ScrollbarMode.
  ui::FocusHandle search;
  Icons icons{};
};

std::vector<Entry> Examples() {
  // A square, which the corners of the Image make round.
  const ui::ImageSource logo = ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="56" height="56">
         <path fill="#1f9d6b" d="M0 0h56v56H0z"/><path fill="#fff" d="M12 40l16-26 16 26z"/>
       </svg>)");
  const ui::Color orange{.red = 0.95F, .green = 0.55F, .blue = 0.2F};
  const ui::Color pink{.red = 0.9F, .green = 0.35F, .blue = 0.6F};
  const ui::Color violet{.red = 0.45F, .green = 0.35F, .blue = 0.9F};
  const ui::Color blue{.red = 0.2F, .green = 0.55F, .blue = 0.9F};
  return {
    {.id = -1, .heading = "YESTERDAY"},
    {.id = 1,
     .message = {.from = "Pelican Library",
                 .initials = "PL",
                 .color = orange,
                 .date = "Yesterday",
                 .subject = "Two books are waiting for you at the desk",
                 .text = "The atlas of clouds and the one about knots are here until Friday.",
                 .unread = true}},
    {.id = 2,
     .message = {.from = "Tạ Hải Đăng",
                 .initials = "HĐ",
                 .color = violet,
                 .date = "Yesterday",
                 .subject = "Lịch leo núi cuối tuần này",
                 .text = "Trời có thể mưa vào buổi chiều, mọi người nhớ mang áo khoác 🌧️ nhé."}},
    {.id = -2, .heading = "THIS WEEK"},
    {.id = 3,
     .message = {.from = "Triangle Gardens",
                 .logo = logo,
                 .date = "Mon 09:12",
                 .subject = "Your tomato seedlings are on their way to you",
                 .text = "Keep them out of the wind for the first week, and water them early.",
                 .unread = true}},
    {.id = 4,
     .message = {.from = "Marble & Moss",
                 .initials = "MM",
                 .color = pink,
                 .date = "Mon 08:40",
                 .subject = "Receipt 0042 for one teapot, blue, slightly chipped",
                 .text = "Thank you for giving it a home. The receipt is attached.",
                 .attachment = true}},
    {.id = -3, .heading = "LAST WEEK"},
    {.id = 5,
     .message = {.from = "Xưởng gốm Mây",
                 .initials = "XM",
                 .color = blue,
                 .date = "Thu",
                 .subject = "Lớp nặn gốm tối thứ năm còn hai chỗ",
                 .text = "Đất sét và tạp dề đã có sẵn, bạn chỉ cần đến đúng giờ."}},
    {.id = 6,
     .message = {.from = "Night Train Radio",
                 .initials = "NT",
                 .color = violet,
                 .date = "Wed",
                 .subject = "Episode 17: the station that nobody gets off at",
                 .text = "Forty minutes of rails, rain and a very patient conductor.",
                 .unread = true}},
    {.id = 7,
     .message = {.from = "Triangle Gardens",
                 .logo = logo,
                 .date = "Tue",
                 .subject = "What to sow while it is still cold",
                 .text = "Broad beans do not mind the frost, and neither does garlic."}},
    {.id = 8,
     .message = {.from = "Pelican Library",
                 .initials = "PL",
                 .color = orange,
                 .date = "Tue",
                 .subject = "The reading room closes early on Saturday",
                 .text = "We are moving the shelves. Come and help, there will be cake."}},
  };
}

// Adds two messages for each day of ten months, for a list that is worth scrolling. Every fifth one
// is long enough to scroll too.
void AddOlder(std::vector<Entry>& entries) {
  struct Topic {
    std::string_view subject;
    std::string_view text;
  };
  constexpr std::array<std::string_view, 10> kMonths{"November", "October", "September", "August",
                                                     "July",     "June",    "May",       "April",
                                                     "March",    "February"};
  constexpr std::array<Topic, 11> kTopics{{
    {.subject = "The lighthouse is open again", .text = "Mind the stairs, there are 212 of them."},
    {.subject = "Chuyến phà sáng đổi giờ", .text = "Phà rời bến lúc 6 giờ 40, sớm hơn 20 phút."},
    {.subject = "A kite was found on the roof", .text = "Red, with a long tail. Is it yours?"},
    {.subject = "Notes from the bridge club", .text = "Nobody remembers who won, so we all did."},
    {.subject = "Công thức mứt gừng",
     .text = "Gừng thái mỏng, ngâm nước muối một đêm rồi rửa sạch."},
    {.subject = "Your umbrella is repaired", .text = "It opens again, and now also closes."},
    {.subject = "Sổ tay quan sát chim", .text = "Hôm nay có ba con chim sẻ và một con rất lạ."},
    {.subject = "The piano has to move", .text = "We need six people and one good idea."},
    {.subject = "Spare chairs for the picnic", .text = "Eleven so far, two of them wobble."},
    {.subject = "Đêm nhạc ngoài hiên",
     .text = "Ai có đàn thì mang đàn, ai không có thì mang bánh."},
    {.subject = "The map was upside down", .text = "That explains the lake. We start again."},
  }};
  const std::vector<Entry> examples = entries;
  int id = static_cast<int>(entries.size());
  for (size_t month = 0; month < kMonths.size(); ++month) {
    std::string heading(kMonths[month]);
    for (char& letter : heading) {
      letter = letter >= 'a' ? static_cast<char>(letter - 'a' + 'A') : letter;
    }
    entries.push_back({.id = -10 - static_cast<int>(month), .heading = std::move(heading)});
    for (int left = 56; left > 0; --left) {
      const auto number = static_cast<size_t>(++id);
      const Topic& topic = kTopics[number % kTopics.size()];
      // Its sender and avatar. A heading in its place gives way to the message after it.
      const size_t sender = number % examples.size();
      Message message = examples[examples[sender].id < 0 ? sender + 1 : sender].message;
      message.date =
        std::string(kMonths[month].substr(0, 3)) + ' ' + std::to_string((left + 1) / 2);
      message.subject = std::string(topic.subject) + " (" + std::to_string(id) + ")";
      message.text = topic.text;
      if (number % 5 == 0) {
        for (const Topic& other : kTopics) {
          for (int i = 0; i < 3; ++i) {
            message.text += "\n\n";
            message.text += other.text;
          }
        }
      }
      message.unread = number % 7 == 0;
      message.attachment = number % 9 == 0;
      entries.push_back({.id = id, .message = std::move(message)});
    }
  }
}

// Returns the messages that the search, the filter and `removed` leave, with the headings that
// still have some.
std::vector<Entry> Shown(const std::vector<Entry>& entries, const std::string& query,
                         bool only_unread, const std::vector<std::vector<int>>& removed) {
  std::vector<Entry> shown;
  std::optional<Entry> heading;
  for (const Entry& entry : entries) {
    if (entry.id < 0) {
      heading = entry;
      continue;
    }
    const Message& message = entry.message;
    const bool found = message.from.contains(query) || message.subject.contains(query) ||
                       message.text.contains(query);
    const bool gone = std::ranges::any_of(removed, [&entry](const std::vector<int>& ids) {
      return std::ranges::contains(ids, entry.id);
    });
    if (!found || (only_unread && !message.unread) || gone) {
      continue;
    }
    if (heading) {
      shown.push_back(*std::exchange(heading, std::nullopt));
    }
    shown.push_back(entry);
  }
  return shown;
}

ui::Prop<ui::ScrollbarMode> Scrollbars(const State& state) {
  return [mode = state.scrollbars] { return static_cast<ui::ScrollbarMode>(mode.get()); };
}

ui::Element Space(float width) { return ui::Box({.width = width}, ui::Text("")); }

ui::Element Small(std::string text) {
  return ui::Text(std::move(text), {.size = kSmallText,
                                    .family = "monospace",
                                    .color = ui::ThemeColor::kSecondaryText,
                                    .max_lines = 1});
}

ui::Element Avatar(const std::string& initials, ui::Color color, float size) {
  const ui::Color pale{
    .red = (color.red + 1) / 2, .green = (color.green + 1) / 2, .blue = (color.blue + 1) / 2};
  return ui::Box(
    {.fill = pale, .fill_end = color, .radius = size / 2, .width = size, .height = size},
    ui::Row({.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
            ui::Text(initials, {.size = size * 0.36F,
                                .weight = 700,
                                .color = ui::Color{.red = 0.08F, .green = 0.08F, .blue = 0.1F}})));
}

ui::Element AccountPicture(std::string_view address, float size) {
  const ui::Color color = address == kAccounts[0]
                            ? ui::Color{.red = 0.2F, .green = 0.55F, .blue = 0.9F}
                            : ui::Color{.red = 0.4F, .green = 0.4F, .blue = 0.45F};
  return Avatar({static_cast<char>(address[0] - 'a' + 'A')}, color, size);
}

// `line` is below the content, and `thickness` its height, of which the lowest pixel is the line.
// The content is as high up as in a toolbar with a Separator.
ui::Element Toolbar(ui::Element content, ui::Element line = ui::Separator(), float thickness = 1) {
  return ui::Column({},
                    ui::Box({.padding = {.left = 12, .top = thickness - 1, .right = 12},
                             .height = kToolbarHeight + 1 - thickness},
                            std::move(content)),
                    std::move(line));
}

// A heading that folds what is below it.
ui::Element Section(const State& state, std::string title, const ui::Signal<bool>& open,
                    std::function<ui::Element()> builder) {
  return ui::Column(
    {.gap = 4},
    ui::Row({}, ui::Clickable(
                  {.on_click = [open] { open.set(!open.Peek()); }},
                  ui::Box({.padding = {.left = 10, .top = 4, .right = 6, .bottom = 4}},
                          ui::Row({.gap = 4, .align = ui::Align::kCenter}, Small(std::move(title)),
                                  ui::Icon(
                                    [open, icons = state.icons] {
                                      return open.get() ? icons.down : icons.right;
                                    },
                                    {.size = 12, .color = ui::ThemeColor::kSecondaryText}))))),
    ui::If(open, std::move(builder)));
}

ui::Element SidebarRow(ui::Element mark, const std::string& name, ui::Prop<ui::ThemedColor> color) {
  return ui::Box({.padding = {.left = 10, .right = 10}, .height = kRowHeight},
                 ui::Row({.gap = 10, .align = ui::Align::kCenter}, std::move(mark),
                         ui::Text(name, {.color = std::move(color), .max_lines = 1})));
}

ui::Element Accounts(const State& state) {
  return ui::Box(
    {.height = kRowHeight * static_cast<float>(kAccounts.size())},
    ui::ListView(std::vector<std::string>(kAccounts.begin(), kAccounts.end()), std::identity(),
                 [](const ui::Signal<std::string>& row) {
                   const std::string name = row.Peek();
                   return SidebarRow(AccountPicture(name, 18), name, ui::ThemeColor::kText);
                 },
                 {.selected = state.account,
                  .row_style = ui::RowStyle::kRounded,
                  .accessible_name = "Accounts"}));
}

ui::Element Folders(const State& state) {
  const Icons& icons = state.icons;
  const std::vector<Folder> folders{
    {.name = "Inbox", .icon = icons.inbox},   {.name = "Starred", .icon = icons.star},
    {.name = "Snoozed", .icon = icons.clock}, {.name = "Drafts", .icon = icons.pen},
    {.name = "Sent", .icon = icons.sent},     {.name = "Done", .icon = icons.done},
    {.name = "Trash", .icon = icons.trash}};
  return ui::Box(
    {.height = kRowHeight * static_cast<float>(folders.size())},
    ui::ListView(
      folders, &Folder::name,
      [selected = state.folder](const ui::Signal<Folder>& row) {
        const Folder folder = row.Peek();
        const auto color = [selected, name = folder.name](ui::ThemeColor on, ui::ThemeColor off) {
          return [selected, name, on, off] { return selected.get() == name ? on : off; };
        };
        return SidebarRow(
          ui::Icon(folder.icon,
                   {.color = color(ui::ThemeColor::kAccent, ui::ThemeColor::kSecondaryText)}),
          folder.name, color(ui::ThemeColor::kText, ui::ThemeColor::kSecondaryText));
      },
      {.selected = state.folder,
       .text = &Folder::name,
       .row_style = ui::RowStyle::kRounded,
       .accessible_name = "Mailbox"}));
}

ui::Element Sidebar(const State& state) {
  const ui::Signal<bool> accounts{true};
  const ui::Signal<bool> folders{true};
  return ui::Box(
    {.padding = ui::Insets::All(12)},
    ui::Column(
      {.gap = 14},
      ui::Row({},
              ui::Tooltip(
                ui::Button({.icon = state.icons.sidebar,
                            .on_click = [pinned = state.sidebar] { pinned.set(!pinned.Peek()); },
                            .kind = ui::ButtonKind::kFlat}),
                [pinned = state.sidebar] {
                  return std::string(pinned.get() ? "Hide sidebar" : "Keep sidebar");
                })),
      ui::TextField({.value = state.query,
                     .placeholder = "Search mail",
                     .icon = state.icons.search,
                     .hint = "/",
                     .focus = state.search}),
      Section(state, "ACCOUNTS", accounts, [state] { return Accounts(state); }),
      Section(state, "MAILBOX", folders, [state] { return Folders(state); }),
      ui::Column({.gap = 6}, Small("SCROLLBARS"),
                 ui::Select({.items = std::vector<std::string>{"Always", "Automatic", "Hidden"},
                             .selected = state.scrollbars,
                             .accessible_name = "Scrollbars"}))));
}

ui::Element Mark(const Message& message) {
  return message.logo == ui::ImageSource()
           ? Avatar(message.initials, message.color, kAvatarSize)
           : ui::Image(message.logo, {.size = ui::Size{kAvatarSize, kAvatarSize},
                                      .fit = ui::Fit::kCover,
                                      .radius = kAvatarSize / 2});
}

ui::Element MessageRow(const State& state, const Message& message) {
  return ui::Box(
    {.padding = {.left = 20, .top = 10, .right = 20, .bottom = 10}},
    ui::Row(
      {.gap = 14, .align = ui::Align::kStart}, Mark(message),
      ui::Grow(ui::Column(
        {.gap = 6},
        ui::Row(
          {.gap = 8, .align = ui::Align::kCenter},
          ui::Grow(ui::Text(message.from, {.weight = message.unread ? 700 : 500, .max_lines = 1})),
          Small(message.date)),
        ui::Row(
          {.gap = 8, .align = ui::Align::kCenter},
          ui::Grow(ui::Text(message.subject, {.max_lines = 1})),
          ui::If(message.attachment,
                 [clip = state.icons.clip] {
                   return ui::Box({.border = ui::ThemeColor::kBorder,
                                   .radius = 8,
                                   .padding = {.left = 7, .top = 2, .right = 7, .bottom = 2}},
                                  ui::Icon(clip, {.size = 12}));
                 })),
        ui::Text(message.text, {.color = ui::ThemeColor::kSecondaryText, .max_lines = 1})))));
}

// Takes the messages with `ids` out of the list, for Undo to bring back together.
void Remove(const State& state, const std::vector<int>& ids) {
  const ui::Batch batch;
  state.removed.Update([&ids](std::vector<std::vector<int>>& all) { all.push_back(ids); });
  state.messages.Update([&ids](std::vector<int>& selected) {
    std::erase_if(selected, [&ids](int id) { return std::ranges::contains(ids, id); });
  });
}

// Returns what the menu of the row of `id` is for: that message alone, or if it is selected, all
// selected ones that are `shown`. The selection may hold others, which the search or the filter
// hides.
std::vector<int> Chosen(const State& state, const std::vector<Entry>& shown, int id) {
  const std::vector<int> selected = state.messages.Peek();
  if (!std::ranges::contains(selected, id)) {
    return {id};
  }
  std::vector<int> ids;
  for (const Entry& entry : shown) {
    if (std::ranges::contains(selected, entry.id)) {
      ids.push_back(entry.id);
    }
  }
  return ids;
}

// A row that can be swiped to the right when it is done, or to the left to snooze it or throw it
// away. Its menu has the same for the keyboard, and for all selected rows at once.
ui::Element SwipedRow(const State& state, const ui::Computed<std::vector<Entry>>& shown,
                      const Message& message, int id) {
  const auto remove = [state, id] { Remove(state, {id}); };
  const auto remove_chosen = [state, shown, id] { Remove(state, Chosen(state, shown.Peek(), id)); };
  const Icons& icons = state.icons;
  return ui::ContextMenu(
    ui::Swipeable({.leading = {{.label = "Done",
                                .icon = icons.done,
                                .color = ui::Color{.red = 0.45F, .green = 0.8F, .blue = 0.55F},
                                .on_action = remove}},
                   .trailing = {{.label = "Snooze",
                                 .icon = icons.clock,
                                 .color = ui::Color{.red = 1, .green = 0.71F, .blue = 0.42F},
                                 .on_action = remove},
                                {.label = "Trash",
                                 .icon = icons.trash,
                                 .color = ui::Color{.red = 1, .green = 0.47F, .blue = 0.7F},
                                 .on_action = remove}}},
                  MessageRow(state, message)),
    [icons, remove_chosen] {
      return std::vector<ui::MenuItem>{
        {.label = "Done", .icon = icons.done, .on_click = remove_chosen},
        {.label = "Snooze", .icon = icons.clock, .on_click = remove_chosen},
        {.label = "Trash",
         .icon = icons.trash,
         .on_click = remove_chosen,
         .separator_before = true}};
    });
}

// Brings back the messages that were removed last.
ui::Element UndoButton(const State& state) {
  return ui::Button({.label = "Undo",
                     .on_click =
                       [removed = state.removed] {
                         removed.Update([](std::vector<std::vector<int>>& all) { all.pop_back(); });
                       },
                     .disabled = [removed = state.removed] { return removed.get().empty(); },
                     .kind = ui::ButtonKind::kFlat});
}

// Looks for new messages, of which there are never any.
ui::Element ReloadButton(ui::App& app, const State& state) {
  return ui::Tooltip(ui::Button({.icon = state.icons.reload,
                                 .on_click =
                                   [&app, loading = state.loading] {
                                     loading.set(true);
                                     app.Spawn([] { std::this_thread::sleep_for(kReloadTime); },
                                               [loading] { loading.set(false); });
                                   },
                                 .disabled = state.loading,
                                 .kind = ui::ButtonKind::kFlat}),
                     "Check for new messages");
}

ui::Element Messages(ui::App& app, const State& state, const std::vector<Entry>& entries) {
  const ui::Signal<bool> only_unread = state.only_unread;
  const ui::Computed<std::vector<Entry>> shown(
    [entries, query = state.query, only_unread, removed = state.removed] {
      return Shown(entries, query.get(), only_unread.get(), removed.get());
    });
  return ui::Column(
    {},
    Toolbar(ui::Row({.gap = 4, .align = ui::Align::kCenter},
                    ui::Button({.label = "All",
                                .icon = state.icons.inbox,
                                .on_click = [only_unread] { only_unread.set(false); },
                                .selected = [only_unread] { return !only_unread.get(); },
                                .kind = ui::ButtonKind::kFlat}),
                    ui::Button({.label = "Unread",
                                .icon = state.icons.unread,
                                .on_click = [only_unread] { only_unread.set(true); },
                                .selected = only_unread,
                                .kind = ui::ButtonKind::kFlat}),
                    ui::Grow(Space(0)), ReloadButton(app, state), UndoButton(state),
                    ui::Button({.label = "Compose",
                                .icon = state.icons.pen,
                                .on_click = [writing = state.writing] { writing.set(true); },
                                .kind = ui::ButtonKind::kFlat})),
            ui::LoadingLine({.active = state.loading,
                             .thickness = kStreakThickness,
                             .side = ui::StreakSide::kAbove,
                             .accessible_name = "Checking for new messages"}),
            kStreakThickness),
    ui::Grow(
      ui::ListView(shown, &Entry::id,
                   [state, shown](const ui::Signal<Entry>& row) {
                     const Entry entry = row.Peek();
                     return entry.id < 0
                              ? ui::Box(
                                  {.padding = {.left = 20, .top = 14, .right = 20, .bottom = 4}},
                                  Small(entry.heading))
                              : SwipedRow(state, shown, entry.message, entry.id);
                   },
                   {.selection = state.messages,
                    .text = [](const Entry& entry) { return entry.message.from; },
                    .selectable = [](const Entry& entry) { return entry.id > 0; },
                    .row_style = ui::RowStyle::kRounded,
                    .scrollbar = Scrollbars(state),
                    .scrollbar_color = ui::ThemeColor::kAccent,
                    .accessible_name = "Messages"})));
}

// A button without a label, which its tooltip names.
ui::Element Tool(const ui::ImageSource& icon, const std::string& name,
                 const ui::Prop<bool>& disabled) {
  return ui::Tooltip(
    ui::Button({.icon = icon, .disabled = disabled, .kind = ui::ButtonKind::kFlat}), name);
}

ui::Element Reader(const State& state, const std::vector<Entry>& entries) {
  const Icons& icons = state.icons;
  const ui::Computed<Message> message([entries, selected = state.messages] {
    const std::vector<int> ids = selected.get();
    for (const Entry& entry : entries) {
      if (ids.size() == 1 && ids[0] == entry.id) {
        return entry.message;
      }
    }
    return Message{};
  });
  const ui::Computed<std::size_t> count(
    [selected = state.messages] { return selected.get().size(); });
  const ui::Computed<bool> none([count] { return count.get() == 0; });
  return ui::Column(
    {},
    Toolbar(ui::Row({.gap = 4, .align = ui::Align::kCenter},
                    ui::Button({.label = "Done",
                                .icon = icons.done,
                                .on_click = [selected = state.messages] { selected.set({}); },
                                .disabled = none,
                                .kind = ui::ButtonKind::kFlat}),
                    ui::Button({.label = "Reply",
                                .icon = icons.reply,
                                .on_click = [writing = state.writing] { writing.set(true); },
                                .disabled = none,
                                .kind = ui::ButtonKind::kFlat}),
                    Tool(icons.forward, "Forward", none), ui::Grow(Space(0)),
                    Tool(icons.star, "Star", none), Tool(icons.clock, "Snooze", none),
                    Tool(icons.trash, "Move to trash", none))),
    ui::If(none,
           [] {
             return ui::Grow(ui::Row(
               {.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
               ui::Text("No conversation selected", {.color = ui::ThemeColor::kSecondaryText})));
           }),
    ui::If([count] { return count.get() > 1; },
           [count] {
             return ui::Grow(
               ui::Row({.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
                       ui::Text([count] { return std::to_string(count.get()) + " selected"; },
                                {.color = ui::ThemeColor::kSecondaryText})));
           }),
    ui::If([count] { return count.get() == 1; },
           [message, scrollbars = Scrollbars(state)] {
             return ui::Grow(ui::Scroll(
               ui::Column(
                 {.gap = 12, .padding = 28},
                 ui::Text([message] { return message.get().subject; }, {.size = 22, .weight = 700}),
                 ui::Text([message] { return message.get().from; },
                          {.color = ui::ThemeColor::kSecondaryText}),
                 ui::Text([message] { return message.get().text; }, {.selectable = true})),
               {.scrollbar = scrollbars}));
           }));
}

// A line of the draft with its name at the left.
ui::Element DraftRow(const std::string& name, ui::Element content) {
  return ui::Column(
    {},
    ui::Box({.padding = {.left = kDraftPadding, .right = kDraftPadding}, .height = kDraftRowHeight},
            ui::Row({.align = ui::Align::kCenter},
                    ui::Box({.width = kDraftLabelWidth},
                            ui::Text(name, {.size = 13, .color = ui::ThemeColor::kSecondaryText})),
                    ui::Grow(std::move(content)))),
    ui::Separator());
}

ui::Element DraftField(const std::string& name, const ui::Signal<std::string>& value,
                       const std::string& placeholder,
                       std::optional<ui::FocusHandle> focus = std::nullopt) {
  return ui::TextField({.value = value,
                        .placeholder = placeholder,
                        .focus = std::move(focus),
                        .frame = ui::FieldFrame::kNone,
                        .accessible_name = name});
}

ui::Element Sender(const Draft& draft) {
  const auto items = [from = draft.from] {
    std::vector<ui::MenuItem> list;
    list.reserve(kAccounts.size());
    for (const std::string_view account : kAccounts) {
      list.push_back({.label = std::string(account),
                      .on_click = [from, account] { from.set(std::string(account)); }});
    }
    return list;
  };
  // Built again for another sender, for its picture.
  return ui::Row(
    {.align = ui::Align::kCenter},
    ui::For([from = draft.from] { return std::vector<std::string>{from.get()}; }, std::identity(),
            [](const ui::Signal<std::string>& from) { return AccountPicture(from.Peek(), 18); }),
    ui::MenuButton({.label = draft.from,
                    .items = items,
                    .kind = ui::ButtonKind::kFlat,
                    .accessible_name = [from = draft.from] { return "From " + from.get(); }}));
}

// The keys that do the same as the button they are on.
ui::Element Keys(const std::string& keys, ui::ThemedColor border, ui::ThemedColor fill,
                 ui::ThemedColor text) {
  return ui::Box({.fill = fill,
                  .border = border,
                  .radius = 4,
                  .padding = {.left = 5, .top = 1, .right = 5, .bottom = 1}},
                 ui::Text(keys, {.size = kSmallText, .family = "monospace", .color = text}));
}

ui::Element SendButton(const std::string& label, ui::Element keys, ui::ThemedColor text,
                       std::function<void()> on_click) {
  return ui::Clickable(
    {.on_click = std::move(on_click)},
    ui::Box({.padding = {.left = 12, .top = 6, .right = 12, .bottom = 6}},
            ui::Row({.gap = 8, .align = ui::Align::kCenter},
                    ui::Text(label, {.weight = 700, .color = text}), std::move(keys))));
}

ui::Element DraftActions(ui::App& app, const State& state, const std::function<void()>& send) {
  const Draft& draft = state.draft;
  const auto attach = [&app, attachment = draft.attachment] {
    app.OpenFiles({.title = "Attach files"}, [attachment](const ui::FilesResult& files) {
      if (!files || files->empty()) {
        return;
      }
      std::string names;
      for (const std::string& path : *files) {
        names += (names.empty() ? "" : ", ") + path.substr(path.rfind('/') + 1);
      }
      attachment.set(names);
    });
  };
  const auto attached = [attachment = draft.attachment] {
    const std::string name = attachment.get();
    return name.empty() ? std::string("Attach files") : name;
  };
  constexpr ui::Color kNone{.alpha = 0};
  return ui::Box(
    {.padding = {.left = kDraftPadding - 6, .top = 13, .right = kDraftPadding, .bottom = 13}},
    ui::Row(
      {.gap = 10, .align = ui::Align::kCenter},
      ui::Grow(ui::Row(
        {}, ui::Clickable(
              {.on_click = attach},
              ui::Box({.padding = ui::Insets::All(6)},
                      ui::Row({.gap = 10, .align = ui::Align::kCenter},
                              ui::Icon(state.icons.clip, {.color = ui::ThemeColor::kSecondaryText}),
                              ui::Text(attached, {.size = 13,
                                                  .color = ui::ThemeColor::kSecondaryText,
                                                  .max_lines = 1})))))),
      ui::Tooltip(
        ui::Button({.icon = state.icons.trash,
                    .on_click =
                      [draft, writing = state.writing] {
                        draft.Clear();
                        writing.set(false);
                      },
                    .kind = ui::ButtonKind::kFlat}),
        "Discard"),
      ui::Box(
        {.fill = ui::ThemeColor::kBackground, .border = ui::ThemeColor::kBorder, .radius = 6},
        SendButton("Send later",
                   Keys("Ctrl+Shift+Enter", ui::ThemeColor::kBorder, kNone, ui::ThemeColor::kText),
                   ui::ThemeColor::kText, send)),
      ui::Box(
        {.fill = ui::ThemeColor::kAccent,
         .fill_end = ui::Color{.red = 0.65F, .green = 0.22F, .blue = 0.5F},
         .fill_direction = ui::GradientDirection::kRight,
         .radius = 6},
        SendButton("Send",
                   Keys("Ctrl+Enter", kNone, ui::Color{.alpha = 0.25F}, ui::ThemeColor::kOnAccent),
                   ui::ThemeColor::kOnAccent, send))));
}

ui::Element DraftPanel(ui::App& app, const State& state, const std::function<void()>& send) {
  const Draft& draft = state.draft;
  const auto show_copies = [copies = draft.copies] { copies.set(!copies.Peek()); };
  return ui::Box(
    {.width = kDraftWidth},
    ui::Column(
      {},
      DraftRow("From",
               ui::Row({.align = ui::Align::kCenter}, ui::Grow(Sender(draft)),
                       ui::Button({.icon = state.icons.window,
                                   .disabled = true,
                                   .kind = ui::ButtonKind::kFlat,
                                   .accessible_name = "Open in a window"}),
                       ui::Button({.icon = state.icons.close,
                                   .on_click = [writing = state.writing] { writing.set(false); },
                                   .kind = ui::ButtonKind::kFlat,
                                   .accessible_name = "Close"}))),
      DraftRow(
        "To",
        ui::Row(
          {.gap = 8, .align = ui::Align::kCenter},
          ui::Grow(DraftField("To", draft.to, "name@example.com", draft.to_field)),
          ui::Box({.border = ui::ThemeColor::kBorder, .radius = 5},
                  ui::Clickable(
                    {.on_click = show_copies},
                    ui::Box({.padding = {.left = 8, .top = 3, .right = 8, .bottom = 3}},
                            ui::Text("Cc Bcc",
                                     {.size = 12, .color = ui::ThemeColor::kSecondaryText})))))),
      ui::If(draft.copies,
             [draft] {
               return ui::Column({}, DraftRow("Cc", DraftField("Cc", draft.cc, "")),
                                 DraftRow("Bcc", DraftField("Bcc", draft.bcc, "")));
             }),
      DraftRow("Subject", DraftField("Subject", draft.subject, "Subject")),
      ui::Grow(ui::Box({.padding = {.left = kDraftPadding, .top = 16, .right = 8, .bottom = 12}},
                       ui::TextArea({.value = draft.text,
                                     .placeholder = "Write your message…",
                                     .rows = 17,
                                     .frame = ui::FieldFrame::kNone,
                                     .accessible_name = "Message"}))),
      ui::Separator(), DraftActions(app, state, send)));
}

// Nothing is sent: the draft is thrown away.
ui::Element Writing(ui::App& app, const State& state) {
  const auto send = [draft = state.draft, writing = state.writing] {
    draft.Clear();
    writing.set(false);
  };
  return ui::Dialog(
    {.open = state.writing,
     .padding = 1,
     .shortcuts = {{.keys = {.control = true, .key = "Enter"}, .on_press = send},
                   {.keys = {.control = true, .shift = true, .key = "Enter"}, .on_press = send}},
     .accessible_name = "New message"},
    [&app, state, send] {
      state.draft.to_field.Focus();  // The dialog would otherwise start with the sender.
      return DraftPanel(app, state, send);
    });
}

ui::Element Content(ui::App& app, const State& state) {
  std::vector<Entry> entries = Examples();
  AddOlder(entries);
  return ui::Row(
    {},
    ui::Grow(ui::SidePanel({.pinned = state.sidebar,
                            .resize = ui::PanelResize{.size = state.sidebar_width,
                                                      .min = 180,
                                                      .max = 360,
                                                      .min_content = 700,
                                                      .initial = kSidebarWidth,
                                                      .accessible_name = "Width of the sidebar"}},
                           Sidebar(state),
                           ui::Split({.size = state.list_width,
                                      .min = 340,
                                      .max = 720,
                                      .min_content = 320,
                                      .initial = kListWidth,
                                      .accessible_name = "Width of the list"},
                                     Messages(app, state, entries), Reader(state, entries)))),
    Writing(app, state));
}

}  // namespace

int main() {
  const ui::Signal<float> zoom{1};
  auto app =
    ui::App::Create({.id = "dev.mimikit.inbox",
                     .color_scheme = ui::ColorScheme::kDark,
                     .accent = ui::Color{.red = 0.45F, .green = 0.36F, .blue = 0.8F},
                     .background = ui::Color{.red = 0.05F, .green = 0.05F, .blue = 0.07F},
                     .sidebar = ui::Color{.red = 0.08F, .green = 0.07F, .blue = 0.13F},
                     .sidebar_text = ui::Color{.red = 0.78F, .green = 0.76F, .blue = 0.9F},
                     .border = ui::Color{.red = 1, .green = 1, .blue = 1, .alpha = 0.08F},
                     .hovered_row = ui::Color{.red = 1, .green = 1, .blue = 1, .alpha = 0.045F},
                     .zoom = zoom});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const State state;
  const auto zoom_by = [zoom](float factor) {
    return [zoom, factor] { zoom.set(std::clamp(zoom.Peek() * factor, 0.5F, 3.0F)); };
  };
  app->OpenWindow(
    {.title = "Inbox",
     .size = {1280, 800},
     .min_size = {900, 520},
     .shortcuts = {{.keys = {.key = "/"}, .on_press = [state] { state.search.Focus(); }},
                   {.keys = {.control = true, .key = "n"},
                    .on_press = [state] { state.writing.set(true); }},
                   {.keys = {.control = true, .key = "="}, .on_press = zoom_by(1.1F)},
                   {.keys = {.control = true, .key = "+"}, .on_press = zoom_by(1.1F)},
                   {.keys = {.control = true, .key = "-"}, .on_press = zoom_by(1 / 1.1F)},
                   {.keys = {.control = true, .key = "0"}, .on_press = [zoom] { zoom.set(1); }}}},
    [&app, &state] { return Content(*app, state); });
  return app->Run();
}
