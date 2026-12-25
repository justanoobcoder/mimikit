// A window to write a message in: recipients with suggestions while one is typed, a popover to send
// it later, a toast to undo that, files that are chosen or dropped, and a question before a draft
// is thrown away. It opens over a small main window, which can close first.

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

struct Person {
  std::string name{};
  std::string address{};

  bool operator==(const Person&) const = default;
};

const std::vector<Person>& People() {
  static const std::vector<Person> kPeople{
    {"Nguyễn Văn An", "an@example.org"},     {"Trần Thị Bình", "binh@example.org"},
    {"Lê Hoàng Cường", "cuong@example.org"}, {"Phạm Thu Dung", "dung@example.org"},
    {"Đỗ Minh Đức", "duc@example.org"},      {"Vũ Ngọc Hà", "ha@example.org"},
    {"Hoàng Anh Tuấn", "tuan@example.org"},  {"Bùi Thanh Tùng", "tung@example.org"},
  };
  return kPeople;
}

// The people whose name or address has `text` in it and who are not in `chosen`.
std::vector<Person> Find(const std::string& text, const std::vector<std::string>& chosen) {
  std::vector<Person> found;
  if (!text.empty()) {
    std::ranges::copy_if(People(), std::back_inserter(found), [&](const Person& person) {
      return (person.name.contains(text) || person.address.contains(text)) &&
             !std::ranges::contains(chosen, person.address);
    });
  }
  return found;
}

ui::Element Labeled(std::string label, ui::Element field) {
  return ui::Row(
    {.gap = 12, .align = ui::Align::kCenter},
    ui::Box({.width = 60}, ui::Text(std::move(label), {.color = ui::ThemeColor::kSecondaryText})),
    ui::Grow(std::move(field)));
}

class Compose {
 public:
  explicit Compose(ui::App& app) : app_(app) {}

  // Over the window `parent`, or brings the one that is open to the front.
  void Open(const ui::WindowHandle& parent) {
    if (open_.Peek()) {
      window_.Activate();
      return;
    }
    open_.set(true);
    app_.OpenWindow({.open = open_,
                     .on_close =
                       [this] {
                         asking_.set(HasDraft());
                         return !HasDraft();
                       },
                     .title = "Thư mới",
                     .size = {.width = 640, .height = 520},
                     .shortcuts = {{.keys = {.control = true, .key = "Enter"},
                                    .on_press = [this] { SendAt("ngay bây giờ"); }}},
                     .handle = window_,
                     .parent = parent},
                    [this] { return Window(); });
  }

 private:
  bool HasDraft() const {
    return !chosen_.Peek().empty() || !typed_.Peek().empty() || !subject_.Peek().empty() ||
           !body_.Peek().empty() || !files_.Peek().empty();
  }

  void Clear() {
    chosen_.set({});
    typed_.set("");
    subject_.set("");
    body_.set("");
    files_.set({});
  }

  void Attach(const std::vector<std::string>& paths) {
    files_.Update([&paths](std::vector<std::string>& files) {
      for (const std::string& path : paths) {
        if (!std::ranges::contains(files, path)) {
          files.push_back(path);
        }
      }
    });
  }

  void ChooseFiles() {
    app_.OpenFiles({.title = "Đính kèm"}, [this](const ui::FilesResult& chosen) {
      if (!chosen) {
        toasts_.Show({.text = chosen.error().message});
      } else {
        Attach(*chosen);
      }
    });
  }

  // Shows the file in its app.
  void Show(const std::string& path) {
    app_.OpenPath(path, [this](const std::expected<void, ui::Error>& shown) {
      if (!shown) {
        toasts_.Show({.text = shown.error().message});
      }
    });
  }

  void CopyRecipients() {
    std::string text;
    for (const std::string& address : chosen_.Peek()) {
      text += (text.empty() ? "" : ", ") + address;
    }
    app_.SetClipboard(text);
    toasts_.Show({.text = "Đã chép người nhận"});
  }

  // Adds a recipient in place of what is typed.
  void Choose(const std::string& address) {
    if (!address.empty() && !std::ranges::contains(chosen_.Peek(), address)) {
      chosen_.Update([&address](std::vector<std::string>& list) { list.push_back(address); });
    }
    typed_.set("");
    recipients_focus_.Focus();
  }

  void TakeMarked() {
    const std::vector<Person> found = found_.Peek();
    if (marked_.Peek() < found.size()) {
      Choose(found[marked_.Peek()].address);
    }
  }

  // Marks the suggestion `step` places after this one, around the end.
  void Mark(std::size_t step) {
    if (const std::size_t count = found_.Peek().size(); count > 0) {
      marked_.set((marked_.Peek() + step) % count);
    }
  }

  // Empties the draft, and says when it goes out. The toast can bring it back.
  void SendAt(const std::string& when) {
    if (chosen_.Peek().empty()) {
      toasts_.Show({.text = "Chưa có người nhận"});
      return;
    }
    later_.set(false);
    toasts_.Show({.text = "Thư sẽ được gửi " + when,
                  .action = "Hoàn tác",
                  .on_action = [this, chosen = chosen_.Peek(), subject = subject_.Peek(),
                                body = body_.Peek(), files = files_.Peek()] {
                    chosen_.set(chosen);
                    subject_.set(subject);
                    body_.set(body);
                    files_.set(files);
                  }});
    Clear();
  }

  ui::Element Chips() {
    return ui::Wrap({.gap = 4},
                    ui::For(
                      chosen_, [](const std::string& address) { return address; },
                      [this](const ui::Signal<std::string>& address) {
                        return ui::Button({.label = [address] { return address.get() + "  ×"; },
                                           .on_click =
                                             [this, address] {
                                               chosen_.Update([gone = address.Peek()](
                                                                std::vector<std::string>& list) {
                                                 std::erase(list, gone);
                                               });
                                             }});
                      }));
  }

  ui::Element RecipientField() {
    const auto closed = [this] { return !suggesting_.get(); };
    return ui::TextField(
      {.value = typed_,
       .placeholder = "Tên hoặc địa chỉ",
       .on_submit = [this] { Choose(typed_.Peek()); },
       .shortcuts =
         {{.keys = {.key = "Down"},
           .on_press = [this] { Mark(1); },
           .disabled = closed,
           .repeats = true},
          {.keys = {.key = "Up"},
           .on_press = [this] { Mark(found_.Peek().size() - 1); },
           .disabled = closed,
           .repeats = true},
          {.keys = {.key = "Enter"}, .on_press = [this] { TakeMarked(); }, .disabled = closed},
          {.keys = {.key = "Tab"}, .on_press = [this] { TakeMarked(); }, .disabled = closed},
          {.keys = {.key = "Backspace"},
           .on_press =
             [this] { chosen_.Update([](std::vector<std::string>& list) { list.pop_back(); }); },
           .disabled = [this] { return !typed_.get().empty() || chosen_.get().empty(); }}},
       .focus = recipients_focus_,
       .frame = ui::FieldFrame::kNone,
       .accessible_name = "Người nhận"});
  }

  ui::Element Suggestions() {
    return ui::Column(
      {}, ui::For(found_, &Person::address, [this](const ui::Signal<Person>& person) {
        return ui::Clickable(
          {.on_click = [this, person] { Choose(person.Peek().address); },
           .selected =
             [this, person] {
               const std::vector<Person> found = found_.get();
               return marked_.get() < found.size() && found[marked_.get()] == person.get();
             }},
          ui::Box({.padding = ui::Insets::All(6)},
                  ui::Column({}, ui::Text([person] { return person.get().name; }),
                             ui::Text([person] { return person.get().address; },
                                      {.size = 12, .color = ui::ThemeColor::kSecondaryText}))));
      }));
  }

  ui::Element Recipients() {
    return ui::Popover({.open = suggesting_,
                        .align = ui::Align::kStretch,
                        .takes_focus = false,
                        .padding = 4,
                        .accessible_name = "Gợi ý"},
                       ui::Box({.border = ui::ThemeColor::kBorder,
                                .radius = 6,
                                .padding = {.left = 8, .top = 6, .right = 8, .bottom = 6}},
                               ui::Column({.gap = 4},
                                          ui::If([this] { return !chosen_.get().empty(); },
                                                 [this] { return Chips(); }),
                                          RecipientField())),
                       [this] { return Suggestions(); });
  }

  ui::Element Files() {
    return ui::Wrap(
      {.gap = 4},
      ui::For(
        files_, [](const std::string& path) { return path; },
        [this](const ui::Signal<std::string>& path) {
          const auto name = [path] {
            return std::filesystem::path(path.get()).filename().string();
          };
          return ui::Row(
            {.gap = 2},
            ui::Button({.label = name, .on_click = [this, path] { Show(path.Peek()); }}),
            ui::Button({.label = "×",
                        .on_click =
                          [this, path] {
                            files_.Update([gone = path.Peek()](std::vector<std::string>& files) {
                              std::erase(files, gone);
                            });
                          },
                        .accessible_name = [name] { return "Bỏ " + name(); }}));
        }));
  }

  ui::Element SendLater() {
    const auto choice = [this](const std::string& when) {
      return ui::Button({.label = when, .on_click = [this, when] { SendAt(when); }});
    };
    return ui::Popover(
      {.open = later_,
       .side = ui::PopoverSide::kAbove,
       .align = ui::Align::kEnd,
       .accessible_name = "Gửi sau"},
      ui::Button({.label = "Gửi sau", .on_click = [this] { later_.set(true); }}), [this, choice] {
        return ui::Box(
          {.width = 260},
          ui::Column(
            {.gap = 8}, ui::Text("Gửi khi nào?", {.weight = 600}), choice("sáng mai"),
            choice("thứ Hai tới"),
            ui::Row(
              {.gap = 8},
              ui::Grow(ui::TextField(
                {.value = other_time_, .placeholder = "Lúc khác", .accessible_name = "Lúc khác"})),
              ui::Button({.label = "Đặt",
                          .on_click = [this] { SendAt(other_time_.Peek()); },
                          .disabled = [this] { return other_time_.get().empty(); }}))));
      });
  }

  ui::Element Question() {
    return ui::Dialog(
      {.open = asking_, .title = "Bỏ thư nháp?", .close_on_press_outside = true}, [this] {
        return ui::Row(
          {.gap = 8, .justify = ui::Justify::kEnd},
          ui::Button({.label = "Viết tiếp", .on_click = [this] { asking_.set(false); }}),
          ui::Button({.label = "Bỏ", .on_click = [this] {
                        asking_.set(false);
                        Clear();
                        open_.set(false);
                      }}));
      });
  }

  ui::Element Window() {
    return ui::Toaster(
      toasts_,
      ui::DropArea(
        {.on_drop = [this](const std::vector<std::string>& paths) { Attach(paths); }},
        ui::Column(
          {.gap = 12, .padding = 16}, Labeled("Đến", Recipients()),
          Labeled("Tiêu đề",
                  ui::TextField(
                    {.value = subject_, .size = 16, .weight = 600, .accessible_name = "Tiêu đề"})),
          ui::Grow(ui::TextArea({.value = body_,
                                 .placeholder = "Viết thư...",
                                 .size = 15,
                                 .accessible_name = "Nội dung"})),
          ui::If([this] { return !files_.get().empty(); }, [this] { return Files(); }),
          ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
                  ui::Button({.label = "Đính kèm...", .on_click = [this] { ChooseFiles(); }}),
                  ui::Button({.label = "Chép người nhận",
                              .on_click = [this] { CopyRecipients(); },
                              .disabled = [this] { return chosen_.get().empty(); }}),
                  SendLater(),
                  ui::Button({.label = "Gửi",
                              .on_click = [this] { SendAt("ngay bây giờ"); },
                              .kind = ui::ButtonKind::kPrimary})),
          Question())));
  }

  ui::App& app_;
  const ui::WindowHandle window_;
  const ui::Signal<bool> open_{false};
  const ui::Signal<bool> asking_{false};
  const ui::Signal<bool> later_{false};
  const ui::Signal<std::string> other_time_{std::string()};
  const ui::Signal<std::string> subject_{std::string()};
  const ui::Signal<std::string> body_{std::string()};
  const ui::Signal<std::vector<std::string>> files_{std::vector<std::string>()};
  const ui::ToastHandle toasts_;
  const ui::FocusHandle recipients_focus_;
  const ui::Signal<std::vector<std::string>> chosen_{std::vector<std::string>()};
  const ui::Signal<std::string> typed_{std::string()};
  const ui::Computed<std::vector<Person>> found_{
    [this] { return Find(typed_.get(), chosen_.get()); }};
  const ui::Signal<std::size_t> marked_{0};
  const ui::Signal<bool> suggesting_{false};
  // Other suggestions open the list again after Escape has closed it.
  const ui::Effect suggest_{[this] {
    suggesting_.set(!found_.get().empty());
    marked_.set(0);
  }};
};

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.compose"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  Compose compose(*app);
  const ui::WindowHandle main_window;
  app->OpenWindow(
    {.title = "Hộp thư", .size = {.width = 360, .height = 200}, .handle = main_window},
    [&compose, main_window] {
      return ui::Column(
        {.gap = 12, .padding = 16}, ui::Text([main_window] {
          return main_window.active() ? "Cửa sổ này đang được dùng" : "Đang dùng cửa sổ khác";
        }),
        ui::Button({.label = "Viết thư",
                    .on_click = [&compose, main_window] { compose.Open(main_window); }}));
    });
  return app->Run();
}
