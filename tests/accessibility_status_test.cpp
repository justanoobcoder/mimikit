// Whether assistive technology runs, against a private dbus-daemon and a fake org.a11y.Bus.

#include "platform/linux/accessibility_status.hpp"

#include <poll.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>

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

TEST_CASE("a screen reader alone turns accessibility on") {
  Fixture fixture;
  REQUIRE(fixture.status);
  fixture.Start(true);
  fixture.service->property = "ScreenReaderEnabled";
  fixture.Settle();
  CHECK(fixture.status->address() == kAddress);
  fixture.service->Enable(false);
  fixture.Settle();
  CHECK(fixture.status->address().empty());
}

TEST_CASE("an answer that is an error or of the wrong type gives no address") {
  Fixture fixture;
  REQUIRE(fixture.status);
  fixture.Start(true);
  const char* method = nullptr;
  std::function<int(sd_bus_message*)> wrong;
  const auto error = [](sd_bus_message* call) {
    return sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.Failed", "no");
  };
  const auto number = [](sd_bus_message* call) {
    return sd_bus_reply_method_return(call, "u", 1U);
  };
  SUBCASE("GetAll fails") {
    method = "GetAll";
    wrong = error;
  }
  SUBCASE("GetAll gives no properties") {
    method = "GetAll";
    wrong = number;
  }
  SUBCASE("GetAll gives a property that is no bool") {
    method = "GetAll";
    wrong = [](sd_bus_message* call) {
      return sd_bus_reply_method_return(call, "a{sv}", 1, "IsEnabled", "s", "yes");
    };
  }
  SUBCASE("GetAddress fails") {
    method = "GetAddress";
    wrong = error;
  }
  SUBCASE("GetAddress gives no string") {
    method = "GetAddress";
    wrong = number;
  }
  fixture.service->answer = [&](sd_bus_message* call) {
    return std::string_view(sd_bus_message_get_member(call)) == method ? wrong(call) : 0;
  };
  fixture.Settle();
  CHECK(fixture.status->address().empty());
  CHECK(fixture.service->asked == (std::string_view(method) == "GetAll" ? 0 : 1));

  // The next change asks again.
  fixture.service->answer = nullptr;
  fixture.service->Enable(true);
  fixture.Settle();
  CHECK(fixture.status->address() == kAddress);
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
