#ifndef MIMIKIT_TESTS_FAKE_ACCESSIBILITY_HPP_
#define MIMIKIT_TESTS_FAKE_ACCESSIBILITY_HPP_

#include <functional>
#include <string>
#include <utility>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>

#include "private_bus.hpp"

namespace mimikit {

inline constexpr const char* kPropertiesInterface = "org.freedesktop.DBus.Properties";

// A connection that the test handles between the turns of the platform.
class Peer {
 public:
  Peer(const std::string& address, const char* name) {
    REQUIRE(sd_bus_new(&bus_) >= 0);
    REQUIRE(sd_bus_set_address(bus_, address.c_str()) >= 0);
    REQUIRE(sd_bus_set_bus_client(bus_, 1) >= 0);
    REQUIRE(sd_bus_start(bus_) >= 0);
    REQUIRE(sd_bus_request_name(bus_, name, 0) >= 0);
  }
  Peer(const Peer&) = delete;
  Peer& operator=(const Peer&) = delete;
  ~Peer() { sd_bus_close_unref(bus_); }

  sd_bus* bus() const { return bus_; }
  void Process() const {
    while (sd_bus_process(bus_, nullptr) > 0) {
    }
  }

 private:
  sd_bus* bus_ = nullptr;
};

// org.a11y.Bus on the session bus.
class FakeService {
 public:
  FakeService(const PrivateBus& session, std::string accessibility, bool enabled)
      : enabled_(enabled),
        accessibility_(std::move(accessibility)),
        peer_(session.address(), "org.a11y.Bus") {
    REQUIRE(sd_bus_add_object(peer_.bus(), nullptr, "/org/a11y/bus", &Handle, this) >= 0);
  }

  void Enable(bool enabled) {
    enabled_ = enabled;
    REQUIRE(sd_bus_emit_signal(peer_.bus(), "/org/a11y/bus", kPropertiesInterface,
                               "PropertiesChanged", "sa{sv}as", "org.a11y.Status", 1, property, "b",
                               static_cast<int>(enabled), 0) >= 0);
  }

  void Process() const { peer_.Process(); }

  int asked = 0;
  std::string client;  // The bus name of the one who asked last.
  // The one property that says whether accessibility is on.
  const char* property = "IsEnabled";
  // Answers a call in place of the service, unless it returns 0.
  std::function<int(sd_bus_message*)> answer;

 private:
  static int Handle(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    auto* service = static_cast<FakeService*>(data);
    if (service->answer) {
      if (const int answered = service->answer(call); answered != 0) {
        return answered;
      }
    }
    if (sd_bus_message_is_method_call(call, kPropertiesInterface, "GetAll") > 0) {
      ++service->asked;
      service->client = sd_bus_message_get_sender(call);
      return sd_bus_reply_method_return(call, "a{sv}", 2, "Other", "s", "x", service->property, "b",
                                        static_cast<int>(service->enabled_));
    }
    if (sd_bus_message_is_method_call(call, "org.a11y.Bus", "GetAddress") > 0) {
      return sd_bus_reply_method_return(call, "s", service->accessibility_.c_str());
    }
    return 0;
  }

  bool enabled_;
  const std::string accessibility_;
  const Peer peer_;
};

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_FAKE_ACCESSIBILITY_HPP_
