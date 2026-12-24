#include "app/renderer_choice.hpp"

#include <expected>
#include <memory>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "fakes.hpp"

namespace mimikit {
namespace {

enum class Runs { kOnGpu, kOnCpu, kNot };

// Which renderers were tried, in order; those on the CPU too have a "+".
struct Choice {
  std::vector<std::string> tried;
  std::vector<Error> warnings;
  std::string error;  // Empty if there is a renderer.
};

Choice Choose(RendererKind kind, Runs vulkan, Runs opengl) {
  Choice choice;
  DrawLog log;
  const auto factory = [&](const std::string& name, Runs runs) -> RendererFactories::Create {
    return [&, name, runs](bool allow_software) -> std::expected<std::unique_ptr<Renderer>, Error> {
      choice.tried.push_back(name + (allow_software ? "+" : ""));
      if (runs == Runs::kNot || (runs == Runs::kOnCpu && !allow_software)) {
        return std::unexpected(Error{"no " + name});
      }
      return std::make_unique<FakeRenderer>(&log, true);
    };
  };
  const auto renderer =
    ChooseRenderer(kind, {.vulkan = factory("vulkan", vulkan), .opengl = factory("opengl", opengl)},
                   choice.warnings);
  choice.error = renderer ? "" : renderer.error().message;
  return choice;
}

using Tried = std::vector<std::string>;

TEST_CASE("by itself the app takes OpenGL, but rather Vulkan than the CPU") {
  Choice choice = Choose(RendererKind::kAuto, Runs::kOnGpu, Runs::kOnGpu);
  CHECK(choice.tried == Tried{"opengl"});
  choice = Choose(RendererKind::kAuto, Runs::kOnGpu, Runs::kOnCpu);
  CHECK(choice.tried == Tried{"opengl", "vulkan"});
  choice = Choose(RendererKind::kAuto, Runs::kOnGpu, Runs::kNot);
  CHECK(choice.tried == Tried{"opengl", "vulkan"});
  choice = Choose(RendererKind::kAuto, Runs::kOnCpu, Runs::kOnCpu);
  CHECK(choice.tried == Tried{"opengl", "vulkan", "opengl+"});
  choice = Choose(RendererKind::kAuto, Runs::kOnCpu, Runs::kNot);
  CHECK(choice.tried == Tried{"opengl", "vulkan", "opengl+", "vulkan+"});
  // Nobody asked for the one that is missing.
  CHECK(choice.warnings.empty());
  CHECK(choice.error.empty());
}

TEST_CASE("a renderer that was asked for is used, also on the CPU") {
  Choice choice = Choose(RendererKind::kOpenGl, Runs::kOnGpu, Runs::kOnCpu);
  CHECK(choice.tried == Tried{"opengl+"});
  CHECK(choice.warnings.empty());
  choice = Choose(RendererKind::kVulkan, Runs::kOnCpu, Runs::kOnGpu);
  CHECK(choice.tried == Tried{"vulkan+"});
  CHECK(choice.warnings.empty());
}

TEST_CASE("the other renderer replaces one that does not start, with a warning") {
  Choice choice = Choose(RendererKind::kOpenGl, Runs::kOnGpu, Runs::kNot);
  CHECK(choice.tried == Tried{"opengl+", "vulkan+"});
  CHECK(choice.error.empty());
  REQUIRE(choice.warnings.size() == 1);
  CHECK(choice.warnings[0].message == "OpenGL does not start, so Vulkan is used: no opengl");
  choice = Choose(RendererKind::kVulkan, Runs::kNot, Runs::kOnCpu);
  CHECK(choice.tried == Tried{"vulkan+", "opengl+"});
  REQUIRE(choice.warnings.size() == 1);
  CHECK(choice.warnings[0].message == "Vulkan does not start, so OpenGL is used: no vulkan");
}

TEST_CASE("without any renderer the error has both reasons") {
  for (const RendererKind kind : {RendererKind::kAuto, RendererKind::kOpenGl}) {
    const Choice choice = Choose(kind, Runs::kNot, Runs::kNot);
    CHECK(choice.error == "no renderer starts: OpenGL: no opengl; Vulkan: no vulkan");
    CHECK(choice.warnings.empty());
  }
  CHECK(Choose(RendererKind::kVulkan, Runs::kNot, Runs::kNot).error ==
        "no renderer starts: Vulkan: no vulkan; OpenGL: no opengl");
}

TEST_CASE("the environment names a renderer") {
  std::vector<Error> warnings;
  CHECK(ParseRendererKind("vulkan", RendererKind::kOpenGl, warnings) == RendererKind::kVulkan);
  CHECK(ParseRendererKind("opengl", RendererKind::kAuto, warnings) == RendererKind::kOpenGl);
  CHECK(ParseRendererKind(nullptr, RendererKind::kOpenGl, warnings) == RendererKind::kOpenGl);
  CHECK(ParseRendererKind("", RendererKind::kVulkan, warnings) == RendererKind::kVulkan);
  CHECK(warnings.empty());
  CHECK(ParseRendererKind("metal", RendererKind::kVulkan, warnings) == RendererKind::kVulkan);
  REQUIRE(warnings.size() == 1);
  CHECK(warnings[0].message == "MIMIKIT_RENDERER is 'metal', but must be vulkan or opengl");
}

}  // namespace
}  // namespace mimikit
