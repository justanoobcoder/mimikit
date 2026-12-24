// Whether assistive technology runs, against a private dbus-daemon and a fake org.a11y.Bus.

#include "platform/linux/accessibility_status.hpp"

#include <poll.h>

#include <memory>
#include <optional>
#include <string>

#include <doctest/doctest.h>

#include "fake_accessibility.hpp"
#include "platform/linux/session_bus.hpp"
#include "private_bus.hpp"

namespace mimikit {
namespace {

constexpr const char* kAddress = "unix:path=/nonexistent/accessibility";

struct Fixture {
  // Lets both sides handle what there is, until nothing more can come.
  void Settle() {
    for (int i = 0; i < 100; ++i) {
      pollfd fd = status->poll_fd();
      poll(&fd, 1, 1);
      ProcessIfDue(*status, fd);
      if (service) {
        service->Process();
      }
    }
  }
  void Start(bool enabled) { service.emplace(session, kAddress, enabled); }

  PrivateBus session;
  std::unique_ptr<AccessibilityStatus> status = AccessibilityStatus::Open();
  std::optional<FakeService> service;
};

TEST_CASE("the address is known while accessibility is on") {
  Fixture fixture;
  REQUIRE(fixture.status);
  fixture.Settle();
  CHECK(fixture.status->address().empty());

  // The service starts later than the app.
  fixture.Start(false);
  fixture.Settle();
  CHECK(fixture.service->asked == 1);
  CHECK(fixture.status->address().empty());
  fixture.service->Enable(true);
  fixture.Settle();
  CHECK(fixture.status->address() == kAddress);
  fixture.service->Enable(false);
  fixture.Settle();
  CHECK(fixture.status->address().empty());

  fixture.service->Enable(true);
  fixture.Settle();
  CHECK(fixture.status->address() == kAddress);
  SUBCASE("the service stops, and starts again") {
    fixture.service.reset();
    fixture.Settle();
    CHECK(fixture.status->address().empty());
    fixture.Start(true);
    fixture.Settle();
    CHECK(fixture.status->address() == kAddress);
  }
  SUBCASE("the session bus is lost") {
    fixture.session.Kill();
    fixture.service.reset();
    fixture.Settle();
    CHECK(fixture.status->address().empty());
    CHECK(fixture.status->poll_fd().fd == -1);
    CHECK(!fixture.status->deadline());
  }
}

TEST_CASE("signals that another process sends are not taken") {
  Fixture fixture;
  REQUIRE(fixture.status);
  fixture.Start(true);
  fixture.Settle();
  REQUIRE(fixture.status->address() == kAddress);
  const Intruder intruder(fixture.session.address());
  const std::string& app = fixture.service->client;
  intruder.Send(app, "/org/a11y/bus", kPropertiesInterface, "PropertiesChanged", "sa{sv}as",
                "org.a11y.Status", 0, 0);
  intruder.Send(app, "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", "sss",
                "org.a11y.Bus", ":1.0", "");
  fixture.Settle();
  CHECK(fixture.service->asked == 1);
  CHECK(fixture.status->address() == kAddress);
}

TEST_CASE("without a session bus there is no status") { CHECK(!AccessibilityStatus::Open()); }

}  // namespace
}  // namespace mimikit
