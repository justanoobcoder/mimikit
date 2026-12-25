#include "image/svg_document.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "image/svg_values.hpp"

namespace mimikit {
namespace {

std::string Svg(std::string_view content) {
  return std::string("<svg>").append(content).append("</svg>");
}

SvgDocument Parse(const std::string& svg) {
  std::expected<SvgDocument, Error> document = SvgDocument::Parse(svg);
  REQUIRE_MESSAGE(document.has_value(), svg.substr(0, 200));
  return std::move(*document);
}

bool Refused(const std::string& svg) { return !SvgDocument::Parse(svg).has_value(); }

std::string Repeat(size_t times, std::string_view text) {
  std::string all;
  for (size_t i = 0; i < times; ++i) {
    all += text;
  }
  return all;
}

// What is declared for the element with the id "t".
std::string Declared(std::string_view content, SvgProperty property = SvgProperty::kFill) {
  const std::string svg = Svg(content);
  const SvgDocument document = Parse(svg);
  const std::optional<size_t> found = document.Find("t");
  REQUIRE(found.has_value());
  return std::string(document.Declared(*found)[property]);
}

std::string Styled(std::string_view css, std::string_view content) {
  return Declared(std::string("<style>").append(css).append("</style>").append(content));
}

TEST_CASE("an SVG is read into a tree of elements") {
  const std::string svg =
    "\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!-- a > b -->\n"
    "<!DOCTYPE svg [ <!ENTITY x \"]>\"> <!-- ]> ' --> ]>\n"
    R"(<svg xmlns="x" id="root"><g><rect/><circle /></g><a/><switch></switch></svg>)"
    "\n<!-- after -->\n";
  const SvgDocument document = Parse(svg);
  const auto elements = document.elements();
  REQUIRE(elements.size() == 6);
  CHECK(elements[0].kind == SvgKind::kSvg);
  CHECK(elements[0].parent == SvgElement::kNone);
  CHECK(elements[0].first_child == 1);
  CHECK(elements[1].first_child == 2);
  CHECK(elements[1].next_sibling == 4);
  CHECK(elements[2].next_sibling == 3);
  CHECK(elements[3].parent == 1);
  CHECK(elements[4].kind == SvgKind::kGroup);
  CHECK(elements[4].next_sibling == 5);
  CHECK(elements[5].next_sibling == SvgElement::kNone);
  CHECK(elements[0].Attribute("xmlns").empty());
  CHECK(document.Find("root") == 0);
  CHECK_FALSE(document.Find("").has_value());
  CHECK_FALSE(document.Find("no").has_value());
}

TEST_CASE("entities are decoded, and stay valid when the document moves") {
  const std::string svg =
    Svg(R"(<g id="a&amp;&lt;&gt;&quot;&apos;&#65;&#x1F600;&#0;&#xD800;&#99999999999;" )"
        R"(class="&x; & &#; &#12"/>)");
  SvgDocument first = Parse(svg);
  const SvgDocument document = std::move(first);
  CHECK(document.elements()[1].Attribute("id") == "a&<>\"'A\xF0\x9F\x98\x80");
  CHECK(document.elements()[1].Attribute("class") == "&x; & &#; &#12");
}

TEST_CASE("prefixes are taken off names") {
  const std::string svg =
    R"(<svg:svg xmlns:svg="x" xmlns:xlink="y"><svg:path xlink:href="#a" xml:space="preserve" )"
    R"(inkscape:label="l"/><use xlink:href="#b" href="#c"/><use href="#d" xlink:href="#e"/>)"
    R"(<sodipodi:path/><inkscape:g><path/></inkscape:g></svg:svg>)";
  const SvgDocument document = Parse(svg);
  const auto elements = document.elements();
  REQUIRE(elements.size() == 4);
  CHECK(elements[1].kind == SvgKind::kPath);
  CHECK(elements[1].attributes.size() == 1);
  CHECK(elements[1].Attribute("href") == "#a");
  CHECK(elements[2].Attribute("href") == "#c");
  CHECK(elements[3].Attribute("href") == "#d");
}

TEST_CASE("unknown elements are skipped with what is in them") {
  const std::string svg =
    Svg(R"(<metadata><rdf:RDF><style>rect{fill:red}</style><g id="x"/></rdf:RDF></metadata>)"
        R"(<text>a &amp; <tspan>b</tspan><![CDATA[<g>]]></text><filter/><rect id="t"/>)");
  const SvgDocument document = Parse(svg);
  CHECK(document.elements().size() == 2);
  CHECK_FALSE(document.Find("x").has_value());
  CHECK(document.selector_count() == 0);
}

TEST_CASE("attributes that nothing reads are not kept") {
  const SvgDocument document = Parse(Svg(R"(<g a="1" id="ab" version="2" fill="red" xmlns="x"/>)"));
  const SvgElement& group = document.elements()[1];
  REQUIRE(group.attributes.size() == 2);
  CHECK(group.value_bytes == 5);
}

TEST_CASE("a compound selector of very many classes is left out") {
  const auto count = [](int classes) {
    return Parse(Svg("<style>" + Repeat(classes, ".a") + "{fill:red}</style>")).selector_count();
  };
  CHECK(count(16) == 1);
  CHECK(count(17) == 0);
  CHECK(count(100000) == 0);
}

TEST_CASE("the selectors of an SVG are limited in number") {
  const auto rule = [](size_t selectors) {
    return Svg("<style>" + Repeat(selectors - 1, "*,") + "*{fill:red}</style>");
  };
  CHECK(Parse(rule(kMaxSvgSelectors)).selector_count() == kMaxSvgSelectors);
  CHECK(Refused(rule(kMaxSvgSelectors + 1)));
}

TEST_CASE("an SVG that is not well formed is refused") {
  for (const std::string_view svg : {"",
                                     "text",
                                     "<g/>",
                                     "<x:svg/>",
                                     "<svg>",
                                     "<svg></g>",
                                     "<svg><g></svg></g>",
                                     "<svg/><svg/>",
                                     "<svg/>text",
                                     "text<svg/>",
                                     "<svg a=b/>",
                                     "<svg a/>",
                                     "<svg a=\"1/>",
                                     "<svg a='1'b='2'/>",
                                     "<svg id='1' id='2'/>",
                                     "<svg><!-- </svg>",
                                     "<svg><![CDATA[ </svg>",
                                     "<?xml <svg/>",
                                     "<!DOCTYPE svg [ <svg/>",
                                     "<svg></svg",
                                     "<svg><text></svg></text>",
                                     "< svg/>",
                                     "<svg><!ELEMENT a></svg>"}) {
    CAPTURE(svg);
    CHECK(Refused(std::string(svg)));
  }
}

TEST_CASE("the elements of an SVG are limited in number and depth") {
  const size_t deep = kMaxSvgFileDepth - 1;
  CHECK_FALSE(Refused(Svg(Repeat(deep, "<g>") + Repeat(deep, "</g>"))));
  CHECK(Refused(Svg(Repeat(deep + 1, "<g>") + Repeat(deep + 1, "</g>"))));
  CHECK(Refused(Svg(Repeat(deep, "<g>") + "<g/>" + Repeat(deep, "</g>"))));
  CHECK(Refused(Svg("<text>" + Repeat(deep, "<g>") + Repeat(deep, "</g>") + "</text>")));
  CHECK_FALSE(Refused(Svg(Repeat(kMaxSvgFileElements - 1, "<g/>"))));
  CHECK(Refused(Svg(Repeat(kMaxSvgFileElements, "<g/>"))));
  CHECK(Refused(Svg("<text>" + Repeat(kMaxSvgFileElements, "<g/>") + "</text>")));
}

TEST_CASE("style sheets and attributes apply in the order of CSS") {
  const std::string_view rect = R"(<rect id="t" class="a" fill="#111"/>)";
  CHECK(Declared(rect) == "#111");
  CHECK(Styled("rect{fill:#222}", rect) == "#222");
  CHECK(Styled(".a{fill:#333} rect{fill:#222}", rect) == "#333");
  CHECK(Styled("#t{fill:#444} .a{fill:#333}", rect) == "#444");
  CHECK(Styled(".a{fill:#333} .a{fill:#555}", rect) == "#555");
  CHECK(Styled("rect.a{fill:#666} .a{fill:#333}", rect) == "#666");
  CHECK(Styled("#t{fill:#444}", R"(<rect id="t" style=" fill : #777 "/>)") == "#777");
  CHECK(Styled("rect{fill:#888 !important} #t{fill:#444}", R"(<rect id="t" style="fill:#777"/>)") ==
        "#888");
  CHECK(Styled("rect{fill:#888!important}", R"(<rect id="t" style="fill:#999 ! IMPORTANT"/>)") ==
        "#999");
  CHECK(Styled("rect{fill:#111!important;fill:#222} ", R"(<rect id="t"/>)") == "#111");
  CHECK(Styled("rect{FILL:red; fill:blue;fill:;bad;x:y}", R"(<rect id="t"/>)") == "blue");
  CHECK(Declared(R"(<rect id="t" fill="  red  "/>)") == "red");
  CHECK(Declared(R"(<rect id="t" style="fill:/*x*/red/*"/>)") == "red");
  CHECK(Declared(R"(<rect id="t" style="stroke-width:2;visibility:hidden"/>)",
                 SvgProperty::kVisibility) == "hidden");
}

TEST_CASE("a value that is not valid does not count as declared") {
  CHECK(Styled("rect{fill:nope}", R"(<rect id="t" fill="red"/>)") == "red");
  CHECK(Styled("rect{fill:nope!important}", R"(<rect id="t" style="fill:red"/>)") == "red");
  CHECK(Styled("rect{fill:red;fill:var(--x)}", R"(<rect id="t"/>)") == "red");
  CHECK(Declared(R"(<rect id="t" fill="red" style="fill:1"/>)") == "red");
  for (const std::string_view value : {"inherit", "Initial", "unset", "none", "url(#a) red"}) {
    CAPTURE(value);
    CHECK(Styled("rect{fill:" + std::string(value) + "}", R"(<rect id="t" fill="red"/>)") == value);
  }
  const auto valid = [](std::string_view declaration, SvgProperty property) {
    return !Declared(R"(<rect id="t" style=")" + std::string(declaration) + R"("/>)", property)
              .empty();
  };
  CHECK(valid("display:block", SvgProperty::kDisplay));
  CHECK_FALSE(valid("display:nope", SvgProperty::kDisplay));
  CHECK(valid("stroke-width:2px", SvgProperty::kStrokeWidth));
  CHECK_FALSE(valid("stroke-width:-2px", SvgProperty::kStrokeWidth));
  CHECK_FALSE(valid("stroke-dasharray:1 -2", SvgProperty::kStrokeDasharray));
  CHECK_FALSE(valid("stroke-miterlimit:0", SvgProperty::kStrokeMiterlimit));
  CHECK_FALSE(valid("opacity:half", SvgProperty::kOpacity));
  CHECK_FALSE(valid("clip-path:c", SvgProperty::kClipPath));
}

TEST_CASE("a style sheet for another medium does not apply") {
  const auto fill = [](std::string_view media) {
    return Declared(std::string(R"x(<style media=")x")
                      .append(media)
                      .append(R"x(">rect{fill:red}</style><rect id="t"/>)x"));
  };
  for (const std::string_view media : {"", "all", " Screen ", "print, screen"}) {
    CAPTURE(media);
    CHECK(fill(media) == "red");
  }
  for (const std::string_view media : {"print", "speech, print", "(max-width: 1px)"}) {
    CAPTURE(media);
    CHECK(fill(media).empty());
  }
}

TEST_CASE("selectors are matched with their combinators") {
  const std::string_view tree =
    R"(<g id="o" class="o"><g class="m"><a><path id="t" class="x y"/></a></g></g>)";
  const auto matches = [tree](std::string_view selector) {
    return Styled(std::string(selector) + "{fill:red}", tree) == "red";
  };
  for (const std::string_view selector : {"path",
                                          "*",
                                          ".x",
                                          ".y.x",
                                          "path.x.y.x",
                                          "#t",
                                          "path#t.x",
                                          "a path",
                                          "a > path",
                                          "a>path",
                                          "svg path",
                                          ".o path",
                                          "#o a > path",
                                          ".o > .m path",
                                          ".o .m > a > path",
                                          "g g path",
                                          "svg > g > g > a > path",
                                          "g > g path",
                                          "* * > path",
                                          "text, path",
                                          "path:hover, .x",
                                          "[d], path",
                                          " \n path \n "}) {
    CAPTURE(selector);
    CHECK(matches(selector));
  }
  for (const std::string_view selector : {"g",
                                          "Path",
                                          ".z",
                                          ".x.z",
                                          "#o",
                                          "path#o",
                                          "#t#o",
                                          ".o > path",
                                          "svg > a path",
                                          "a > g path",
                                          "path path",
                                          "g g g path",
                                          "a + path",
                                          "a ~ path",
                                          "path[d]",
                                          "path:nth-child(1)",
                                          "path::before",
                                          "a >",
                                          "> path",
                                          "a >> path",
                                          ".1",
                                          "path.",
                                          "text"}) {
    CAPTURE(selector);
    CHECK_FALSE(matches(selector));
  }
  // The nearest "g" is not the one that is a child of the root.
  CHECK(matches("svg > g path"));
}

TEST_CASE("selectors are matched with siblings, places and attributes") {
  // What is not read still is a sibling.
  const std::string_view tree =
    R"(<title/><g id="a" class="p"/><g class="q"/><rect class="p"/><circle class="r"/><text/>)"
    R"(<path id="t" class="x" stroke="red" stroke-linecap="" d="M0 0h1"><title/></path><g/>)"
    R"(<g><path/></g>)";
  const auto matches = [tree](std::string_view selector) {
    return Styled(std::string(selector) + "{fill:red}", tree) == "red";
  };
  for (const std::string_view selector : {"rect ~ path",
                                          "circle~path",
                                          "* ~ .x",
                                          "g ~ rect + circle ~ path",
                                          "#a ~ path",
                                          "#a + .q ~ path",
                                          "#a + g + rect + circle ~ path",
                                          "svg > .q ~ path",
                                          ":root > path",
                                          ":ROOT path",
                                          "path:not-this, .x",
                                          "[d]",
                                          "path[stroke]",
                                          "[stroke-linecap]",
                                          "[stroke = red][d]",
                                          "[stroke=\"red\"]",
                                          "[ stroke='red' ]",
                                          "[d^=M0]",
                                          "[d$=\"h1\"]",
                                          "[stroke|=red]",
                                          "[id=t].x"}) {
    CAPTURE(selector);
    CHECK(matches(selector));
  }
  for (const std::string_view selector : {"circle + path",
                                          "path ~ path",
                                          "g:first-child ~ path",
                                          "#a:first-child ~ path",
                                          ".r + .p ~ path",
                                          "rect > path",
                                          "path:first-child",
                                          "path:last-child",
                                          "path:root",
                                          "[r]",
                                          "[stroke=re]",
                                          "[stroke^=\"\"]",
                                          "[stroke$='']",
                                          "[stroke|=re]",
                                          "[d*=M]",
                                          "[stroke=red i]",
                                          "[stroke=]",
                                          "[stroke=\"red]",
                                          "[=red]",
                                          "[]",
                                          "[d",
                                          "+ path",
                                          "rect ~",
                                          "rect ~ ~ path"}) {
    CAPTURE(selector);
    CHECK_FALSE(matches(selector));
  }
  const auto styled = [](std::string_view selector, std::string_view content) {
    return Styled(std::string(selector) + "{fill:red}", content) == "red";
  };
  CHECK(styled(":first-child", R"(<g><g id="t"/><title/></g>)"));
  CHECK_FALSE(styled("g > :last-child", R"(<g><g id="t"/><title/></g>)"));
  CHECK(styled("g > :last-child", R"(<g><title/><g id="t"/></g>)"));
  CHECK_FALSE(styled("g > :last-child", R"(<g><g id="t"/><g/></g>)"));
  CHECK(styled("rect + g", R"(<rect/><g id="t"/>)"));
  CHECK(styled("rect + g > a", R"(<rect/><g><a id="t"/></g>)"));
  // The nearest that fits "g" lacks what is asked for further left, but another one has it.
  CHECK(styled("rect ~ g a", R"(<rect/><g><g><a id="t"/></g></g>)"));
  CHECK(styled("rect + g ~ a", R"(<rect/><g/><g/><a id="t"/>)"));
  // Both count as much as a class.
  const std::string_view rect = R"(<rect id="t" class="a"/>)";
  CHECK(Styled("[class]{fill:red} rect{fill:blue}", rect) == "red");
  CHECK(Styled(".a{fill:blue} :last-child{fill:red}", rect) == "red");
}

TEST_CASE("at-rules, comments and what is left open") {
  const std::string_view rect = R"(<rect id="t"/>)";
  CHECK(Styled("@import url(\"a;b\"); rect{fill:#111}", rect) == "#111");
  CHECK(Styled("@media print { rect{fill:#222} a{} } rect{fill:#111}", rect) == "#111");
  CHECK(Styled("@font-face{font-family:x} rect{fill:#111}", rect) == "#111");
  CHECK(Styled("/* rect{fill:#222} */ re/**/ /* { */ct, rect /*}*/ {fill:#111}", rect) == "#111");
  CHECK(Styled("rect{fill:#111} /* rect{fill:#222}", rect) == "#111");
  CHECK(Styled("rect{fill:#111", rect) == "#111");
  CHECK(Styled("rect{fill:url(\"a;}/*\");stroke:2}", rect) == "url(\"a;}/*\")");
  CHECK(Styled("rect{fill:url(a;b}c)}", rect) == "url(a;b}c)");
  CHECK(Styled("rect{fill:red;stroke:\"a;fill:blue}", rect) == "red");
  CHECK(Styled("<![CDATA[ <!-- rect{fill:#111} --> ]]>", rect) == "#111");
  CHECK(Styled("rect{fill:url(&quot;&gt;&quot;)}", rect) == "url(\">\")");
  CHECK(Declared(R"(<rect id="t"/><style>rect{fill:#111}/*</style><defs><style>)"
                 R"(rect{fill:#222}<g/></style></defs><style/>)") == "#222");
}

TEST_CASE("hostile input does not take long") {
  constexpr size_t kTimes = 100000;
  for (const std::string_view piece :
       {"/*", "{",  "(", "\"",  "@",     "@a{", "a{", "}",   "a,",    "a>",         "a ",
        "a+", "a~", "[", "[a]", ":root", ".a",  "\\", "-->", "&amp;", "a{fill:red}"}) {
    CAPTURE(piece);
    Parse(Svg("<style>" + Repeat(kTimes, piece) + "</style>"));
    Parse(Svg("<style>a{" + Repeat(kTimes, piece) + "</style>"));
  }
  const std::string long_rule =
    "<style>" + Repeat(10000, "a,") + "a{" + Repeat(kTimes, "fill:red;") + "}</style>";
  CHECK(Parse(Svg(long_rule)).selector_count() == 10001);
  Parse(Svg("<g class=\"" + Repeat(kTimes, "a ") + "\" x=\"" + Repeat(kTimes, "&") + "\"/>"));
  std::string attributes;
  for (int i = 0; i < 200000; ++i) {
    attributes += " a" + std::to_string(i) + "=''";
  }
  Parse(Svg("<g" + attributes + "/>"));
  CHECK(Refused("<!DOCTYPE " + Repeat(kTimes, "[") + Svg("")));

  // Each selector fails only at the far end of the tree.
  const size_t deep = kMaxSvgFileDepth - 2;
  const std::string tree = Repeat(deep, "<g>") + "<rect id=\"t\"/>" + Repeat(deep, "</g>");
  CHECK(Styled(Repeat(1000, ".no g g g g g g g g g g g g g rect{fill:1}") +
                 Repeat(1000, "rect > g g > g g > g g > g g > g rect{fill:1}"),
               tree)
          .empty());
}

TEST_CASE("numbers are read as far as they go") {
  const auto take = [](std::string_view text) {
    const std::optional<double> number = TakeSvgNumber(text);
    return std::pair(number, std::string(text));
  };
  CHECK(take("+5") == std::pair(std::optional(5.0), std::string()));
  CHECK(take("-.5") == std::pair(std::optional(-0.5), std::string()));
  CHECK(take("5.") == std::pair(std::optional(5.0), std::string()));
  CHECK(take("1e") == std::pair(std::optional(1.0), std::string("e")));
  CHECK(take("1em") == std::pair(std::optional(1.0), std::string("em")));
  CHECK(take("1e-999") == std::pair(std::optional(0.0), std::string()));
  const std::string zeros(400, '0');
  CHECK(take("0." + zeros + "1").first == 0.0);
  CHECK(take("0." + zeros + "1e5").first == 0.0);
  CHECK_FALSE(take("1" + zeros).first.has_value());
  CHECK_FALSE(take("1" + zeros + "e-5").first.has_value());
  CHECK_FALSE(take("1e99999999999999999999").first.has_value());
  CHECK(take("1e-99999999999999999999").first == 0.0);
  for (const std::string_view text : {"1e999", "-1e999", "inf", "nan", "--1", "+-1", ".", ""}) {
    CAPTURE(text);
    CHECK(take(text) == std::pair(std::optional<double>(), std::string(text)));
  }
}

TEST_CASE("lengths are read with their units") {
  const auto pixels = [](std::string_view text) {
    const std::optional<SvgLength> length = ParseSvgLength(text);
    return length && !length->percent ? length->value : -1;
  };
  CHECK(pixels(" 2 ") == 2);
  CHECK(pixels("2px") == 2);
  CHECK(pixels("72PT") == 96);
  CHECK(pixels("1pc") == 16);
  CHECK(pixels("25.4mm") == doctest::Approx(96));
  CHECK(pixels("2.54cm") == doctest::Approx(96));
  CHECK(pixels("1in") == 96);
  CHECK(pixels("2em") == 32);
  CHECK(pixels("2Rem") == 32);
  CHECK(pixels("2ex") == 16);
  CHECK(pixels("1e1") == 10);
  REQUIRE(ParseSvgLength("50%").has_value());
  CHECK(ParseSvgLength("50%")->percent);
  CHECK(ParseSvgLength("50%")->value == 50);
  for (const std::string_view text : {"", "px", "1 px", "1vw", "1pxx", "1,", "1 2", "1e308in"}) {
    CAPTURE(text);
    CHECK_FALSE(ParseSvgLength(text).has_value());
  }
  std::string_view list = "4px,2 1%";
  std::vector<double> values;
  while (const std::optional<SvgLength> length = TakeSvgLength(list)) {
    values.push_back(length->value);
    SkipSvgSeparator(list);
  }
  CHECK(values == std::vector<double>{4, 2, 1});
  CHECK(list.empty());
}

TEST_CASE("colors are read as CSS writes them") {
  const auto rgba = [](std::string_view text) {
    const std::optional<SvgColor> color = ParseSvgColor(text);
    return color ? std::vector<double>{static_cast<double>(color->r), static_cast<double>(color->g),
                                       static_cast<double>(color->b), color->a}
                 : std::vector<double>{};
  };
  using Rgba = std::vector<double>;
  CHECK(rgba("#f80") == Rgba{255, 136, 0, 1});
  CHECK(rgba("#F800") == Rgba{255, 136, 0, 0});
  CHECK(rgba(" #102030 ") == Rgba{16, 32, 48, 1});
  CHECK(rgba("#10203000") == Rgba{16, 32, 48, 0});
  CHECK(rgba("rgb(1,2,3)") == Rgba{1, 2, 3, 1});
  CHECK(rgba("RGB( 1 2 3 )") == Rgba{1, 2, 3, 1});
  CHECK(rgba("rgba(100%, 50%, 0%, .5)") == Rgba{255, 128, 0, 0.5});
  CHECK(rgba("rgb(300 -1 0 / 50%)") == Rgba{255, 0, 0, 0.5});
  CHECK(rgba("hsl(0, 100%, 50%)") == Rgba{255, 0, 0, 1});
  CHECK(rgba("hsl(120deg 100% 25%)") == Rgba{0, 128, 0, 1});
  CHECK(rgba("hsla(-0.5turn,100%,50%,0)") == Rgba{0, 255, 255, 0});
  CHECK(rgba("red") == Rgba{255, 0, 0, 1});
  CHECK(rgba("AliceBlue") == Rgba{240, 248, 255, 1});
  CHECK(rgba("yellowgreen") == Rgba{154, 205, 50, 1});
  CHECK(rgba("lightgoldenrodyellow") == Rgba{250, 250, 210, 1});
  CHECK(rgba("transparent") == Rgba{0, 0, 0, 0});
  for (const std::string_view text :
       {"", "none", "currentColor", "#", "#12", "#12345", "#ggg", "#+12", "rgb(1,2)", "rgb(1,2,3",
        "rgb(1,2,3,)", "rgb(1,2,3 4)", "rgb(1,2,3)x", "cmyk(1,2,3)", "lightgoldenrodyellowx",
        "url(#a)"}) {
    CAPTURE(text);
    CHECK_FALSE(ParseSvgColor(text).has_value());
  }
}

}  // namespace
}  // namespace mimikit
