// A settings window with every widget: pages chosen in a list, controls, a long list and a dialog.

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

enum class Page { kAppearance, kAccount, kFonts };

struct PageItem {
  Page page = Page::kAppearance;
  std::string title{};

  bool operator==(const PageItem&) const = default;
};

struct Font {
  int id = 0;
  std::string name{};
  std::string note{};  // Some have one, which makes their row higher.

  bool operator==(const Font&) const = default;
};

struct Settings {
  ui::Signal<int> scheme{0};  // A ui::ColorScheme.
  ui::Signal<int> text_size{1};
  ui::Signal<bool> animations{true};
  ui::Signal<bool> status_bar{true};
  ui::Signal<bool> clock{false};
  ui::Signal<std::string> name{std::string()};
  ui::Signal<bool> sync{false};
  ui::Signal<std::optional<int>> font{0};
  ui::Signal<int> font_style{0};
};

// A setting with its name at the left.
ui::Element Named(std::string name, ui::Element control) {
  return ui::Row({.gap = 12, .align = ui::Align::kCenter}, ui::Grow(ui::Text(std::move(name))),
                 std::move(control));
}

ui::Element Appearance(const Settings& settings) {
  return ui::Column(
    {.gap = 14, .padding = 16}, ui::Text("Appearance", {.size = 20}),
    Named("Colors", ui::Select({.items = std::vector<std::string>{"As the system", "Light", "Dark"},
                                .selected = settings.scheme,
                                .accessible_name = "Colors"})),
    Named("Text size", ui::Select({.items = std::vector<std::string>{"Small", "Normal", "Large"},
                                   .selected = settings.text_size,
                                   .accessible_name = "Text size"})),
    ui::Switch({.on = settings.animations, .label = "Animations"}),
    ui::Checkbox({.checked = settings.status_bar, .label = "Show the status bar"}),
    ui::Checkbox({.checked = settings.clock,
                  .label = "Show a clock in the status bar",
                  .disabled = [bar = settings.status_bar] { return !bar.get(); }}));
}

ui::Element Account(const Settings& settings) {
  const ui::Signal<bool> asking{false};
  return ui::Column(
    {.gap = 14, .padding = 16}, ui::Text("Account", {.size = 20}),
    ui::TextField({.value = settings.name, .placeholder = "Your name"}),
    ui::Switch({.on = settings.sync,
                .label = "Keep settings in sync",
                .disabled = [name = settings.name] { return name.get().empty(); }}),
    ui::Row({}, ui::Button({.label = "Reset...", .on_click = [asking] { asking.set(true); }})),
    ui::Dialog({.open = asking, .title = "Reset the account?"}, [settings, asking] {
      return ui::Column(
        {.gap = 16}, ui::Text("The name is cleared, and nothing is kept in sync any more."),
        ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
                ui::Button({.label = "Cancel", .on_click = [asking] { asking.set(false); }}),
                ui::Button({.label = "Reset", .on_click = [settings, asking] {
                              settings.name.set("");
                              settings.sync.set(false);
                              asking.set(false);
                            }})));
    }));
}

std::vector<Font> Fonts() {
  constexpr int kCount = 10000;
  std::vector<Font> fonts;
  fonts.reserve(kCount);
  for (int id = 0; id < kCount; ++id) {
    fonts.push_back({.id = id,
                     .name = "Font " + std::to_string(id + 1),
                     .note = id % 5 == 0 ? "Has a bold style" : ""});
  }
  return fonts;
}

ui::Element FontPage(const Settings& settings) {
  return ui::Column(
    {.gap = 14, .padding = 16}, ui::Text("Fonts", {.size = 20}),
    ui::Grow(ui::ListView(
      Fonts(), &Font::id,
      [](const ui::Signal<Font>& font) {
        return ui::Column(
          {.gap = 2, .padding = 6}, ui::Text([font] { return font.get().name; }),
          ui::If([font] { return !font.get().note.empty(); },
                 [font] { return ui::Text([font] { return font.get().note; }, {.size = 11}); }));
      },
      {.selected = settings.font, .accessible_name = "Font"})),
    Named("Style", ui::Select({.items = std::vector<std::string>{"Regular", "Bold", "Italic"},
                               .selected = settings.font_style,
                               .accessible_name = "Style"})));
}

ui::Element Content(const Settings& settings) {
  const ui::Signal<std::optional<Page>> page{Page::kAppearance};
  const auto shows = [page](Page wanted) {
    return [page, wanted] { return page.get() == wanted; };
  };
  return ui::Row(
    {.padding = 8},
    ui::Grow(ui::ListView(std::vector<PageItem>{{.page = Page::kAppearance, .title = "Appearance"},
                                                {.page = Page::kAccount, .title = "Account"},
                                                {.page = Page::kFonts, .title = "Fonts"}},
                          &PageItem::page,
                          [](const ui::Signal<PageItem>& item) {
                            return ui::Column({.padding = 8},
                                              ui::Text([item] { return item.get().title; }));
                          },
                          {.selected = page, .accessible_name = "Pages"})),
    ui::Grow(
      ui::Column({}, ui::If(shows(Page::kAppearance), [settings] { return Appearance(settings); }),
                 ui::If(shows(Page::kAccount), [settings] { return Account(settings); }),
                 ui::If(shows(Page::kFonts), [settings] { return ui::Grow(FontPage(settings)); })),
      3));
}

}  // namespace

int main() {
  const Settings settings;
  auto app =
    ui::App::Create({.id = "dev.mimikit.settings", .color_scheme = [scheme = settings.scheme] {
                       return static_cast<ui::ColorScheme>(scheme.get());
                     }});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  app->OpenWindow({.title = "Settings"}, [&settings] { return Content(settings); });
  return app->Run();
}
