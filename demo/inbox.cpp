// A mail window in three columns: a sidebar with folders, a list with headings between its rows,
// and the message beside it. "/" goes to the search. The messages are made up, and nothing is sent.

#include <array>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

constexpr float kSidebarWidth = 236;
constexpr float kListWidth = 452;
constexpr float kToolbarHeight = 51;
constexpr float kRowHeight = 30;  // In the sidebar.
constexpr float kAvatarSize = 28;
constexpr float kSmallText = 11;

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

// What the parts of the window share.
struct State {
  ui::Signal<std::string> query{std::string()};
  ui::Signal<bool> only_unread{false};
  ui::Signal<std::optional<int>> message{std::nullopt};
  ui::Signal<std::optional<std::string>> account{"lan@example.org"};
  ui::Signal<std::optional<std::string>> folder{"Inbox"};
  ui::Signal<bool> writing{false};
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

// Returns the messages that the search and the filter leave, with the headings that still have
// some.
std::vector<Entry> Shown(const std::vector<Entry>& entries, const std::string& query,
                         bool only_unread) {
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
    if (!found || (only_unread && !message.unread)) {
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

ui::Element VerticalLine() {
  return ui::Box({.fill = ui::ThemeColor::kBorder, .width = 1}, ui::Text(""));
}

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

ui::Element Toolbar(ui::Element content) {
  return ui::Column(
    {},
    ui::Box({.padding = {.left = 12, .right = 12}, .height = kToolbarHeight}, std::move(content)),
    ui::Separator());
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
  const std::vector<std::string> names{"lan@example.org", "workshop@example.org"};
  return ui::Box(
    {.height = kRowHeight * static_cast<float>(names.size())},
    ui::ListView(names, std::identity(),
                 [](const ui::Signal<std::string>& row) {
                   const std::string name = row.Peek();
                   const ui::Color color = name.starts_with('l')
                                             ? ui::Color{.red = 0.2F, .green = 0.55F, .blue = 0.9F}
                                             : ui::Color{.red = 0.4F, .green = 0.4F, .blue = 0.45F};
                   return SidebarRow(Avatar({static_cast<char>(name[0] - 'a' + 'A')}, color, 18),
                                     name, ui::ThemeColor::kText);
                 },
                 {.selected = state.account, .row_style = ui::RowStyle::kRounded}));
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
      {.selected = state.folder, .text = &Folder::name, .row_style = ui::RowStyle::kRounded}));
}

ui::Element Sidebar(const State& state) {
  const ui::Signal<bool> accounts{true};
  const ui::Signal<bool> folders{true};
  return ui::Box(
    {.fill = ui::ThemeColor::kSidebar, .padding = ui::Insets::All(12), .width = kSidebarWidth},
    ui::Column(
      {.gap = 14},
      ui::TextField({.value = state.query,
                     .placeholder = "Search mail",
                     .icon = state.icons.search,
                     .hint = "/",
                     .focus = state.search}),
      Section(state, "ACCOUNTS", accounts, [state] { return Accounts(state); }),
      Section(state, "MAILBOX", folders, [state] { return Folders(state); }),
      ui::Column({.gap = 6}, Small("SCROLLBARS"),
                 ui::Select({.items = std::vector<std::string>{"Always", "Automatic", "Hidden"},
                             .selected = state.scrollbars}))));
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

ui::Element Messages(const State& state, const std::vector<Entry>& entries) {
  const ui::Signal<bool> only_unread = state.only_unread;
  const ui::Computed<std::vector<Entry>> shown([entries, query = state.query, only_unread] {
    return Shown(entries, query.get(), only_unread.get());
  });
  return ui::Box(
    {.width = kListWidth},
    ui::Column(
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
                      ui::Grow(Space(0)),
                      ui::Button({.label = "Compose",
                                  .icon = state.icons.pen,
                                  .on_click = [writing = state.writing] { writing.set(true); },
                                  .kind = ui::ButtonKind::kFlat}))),
      ui::Grow(ui::ListView(shown, &Entry::id,
                            [state](const ui::Signal<Entry>& row) {
                              const Entry entry = row.Peek();
                              return entry.id < 0 ? ui::Box({.padding = {.left = 20,
                                                                         .top = 14,
                                                                         .right = 20,
                                                                         .bottom = 4}},
                                                            Small(entry.heading))
                                                  : MessageRow(state, entry.message);
                            },
                            {.selected = state.message,
                             .text = [](const Entry& entry) { return entry.message.from; },
                             .selectable = [](const Entry& entry) { return entry.id > 0; },
                             .row_style = ui::RowStyle::kRounded,
                             .scrollbar = Scrollbars(state),
                             .scrollbar_color = ui::ThemeColor::kAccent}))));
}

// A button without a label, which its tooltip names.
ui::Element Tool(const ui::ImageSource& icon, const std::string& name,
                 const ui::Prop<bool>& disabled) {
  return ui::Tooltip(
    ui::Button({.icon = icon, .disabled = disabled, .kind = ui::ButtonKind::kFlat}), name);
}

ui::Element Reader(const State& state, const std::vector<Entry>& entries) {
  const Icons& icons = state.icons;
  const ui::Computed<Message> message([entries, selected = state.message] {
    const std::optional<int> id = selected.get();
    for (const Entry& entry : entries) {
      if (id == entry.id) {
        return entry.message;
      }
    }
    return Message{};
  });
  const ui::Computed<bool> none([selected = state.message] { return !selected.get(); });
  return ui::Column(
    {},
    Toolbar(ui::Row(
      {.gap = 4, .align = ui::Align::kCenter},
      ui::Button({.label = "Done",
                  .icon = icons.done,
                  .on_click = [selected = state.message] { selected.set(std::nullopt); },
                  .disabled = none,
                  .kind = ui::ButtonKind::kFlat}),
      ui::Button({.label = "Reply",
                  .icon = icons.reply,
                  .on_click = [writing = state.writing] { writing.set(true); },
                  .disabled = none,
                  .kind = ui::ButtonKind::kFlat}),
      Tool(icons.forward, "Forward", none), ui::Grow(Space(0)), Tool(icons.star, "Star", none),
      Tool(icons.clock, "Snooze", none), Tool(icons.trash, "Move to trash", none))),
    ui::If(none,
           [] {
             return ui::Grow(ui::Row(
               {.align = ui::Align::kCenter, .justify = ui::Justify::kCenter},
               ui::Text("No conversation selected", {.color = ui::ThemeColor::kSecondaryText})));
           }),
    ui::If([none] { return !none.get(); },
           [message, scrollbars = Scrollbars(state)] {
             return ui::Grow(ui::Scroll(
               ui::Column(
                 {.gap = 12, .padding = 28},
                 ui::Text([message] { return message.get().subject; }, {.size = 22, .weight = 700}),
                 ui::Text([message] { return message.get().from; },
                          {.color = ui::ThemeColor::kSecondaryText}),
                 ui::Text([message] { return message.get().text; })),
               {.scrollbar = scrollbars}));
           }));
}

ui::Element Writing(const State& state) {
  return ui::Dialog({.open = state.writing, .title = "New message"}, [writing = state.writing] {
    return ui::Column(
      {.gap = 10}, ui::Box({.width = 380}, ui::TextField({.placeholder = "To"})),
      ui::TextField({.placeholder = "Subject"}),
      ui::Row({.justify = ui::Justify::kEnd},
              ui::Button({.label = "Discard", .on_click = [writing] { writing.set(false); }})));
  });
}

ui::Element Content(const State& state) {
  std::vector<Entry> entries = Examples();
  AddOlder(entries);
  return ui::Row({}, Sidebar(state), VerticalLine(), Messages(state, entries), VerticalLine(),
                 ui::Grow(Reader(state, entries)), Writing(state));
}

}  // namespace

int main() {
  auto app =
    ui::App::Create({.id = "dev.mimikit.inbox",
                     .color_scheme = ui::ColorScheme::kDark,
                     .accent = ui::Color{.red = 0.55F, .green = 0.45F, .blue = 0.98F},
                     .background = ui::Color{.red = 0.05F, .green = 0.05F, .blue = 0.07F}});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const State state;
  app->OpenWindow(
    {.title = "Inbox",
     .size = {1280, 800},
     .min_size = {900, 420},
     .shortcuts = {{.keys = {.key = "/"}, .on_press = [state] { state.search.Focus(); }},
                   {.keys = {.control = true, .key = "n"},
                    .on_press = [state] { state.writing.set(true); }}}},
    [&state] { return Content(state); });
  return app->Run();
}
