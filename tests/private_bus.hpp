#ifndef MIMIKIT_TESTS_PRIVATE_BUS_HPP_
#define MIMIKIT_TESTS_PRIVATE_BUS_HPP_

#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>

namespace mimikit {

// A dbus-daemon of its own in a temporary directory, which $DBUS_SESSION_BUS_ADDRESS names. The
// kernel kills it if the test dies.
class PrivateBus {
 public:
  // With a `service`, the daemon starts this program with `arguments` when somebody calls that
  // name.
  explicit PrivateBus(const std::string& service = {}, const std::string& arguments = {}) {
    std::string pattern = (std::filesystem::temp_directory_path() / "mimikit-bus-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    directory_ = pattern;
    address_ = "unix:path=" + (directory_ / "bus").string();
    const std::string config = "--config-file=" + (directory_ / "bus.conf").string();
    if (!service.empty()) {
      const std::string program = std::filesystem::read_symlink("/proc/self/exe").string();
      std::ofstream(directory_ / (service + ".service"))
        << "[D-BUS Service]\nName=" << service << "\nExec=/bin/sh -c \"export MIMIKIT_CRASHES='"
        << (directory_ / "crashes").string() << "'; exec '" << program << "' " << arguments
        << " >/dev/null 2>&1\"\n";
    }
    std::ofstream(directory_ / "bus.conf")
      << "<busconfig><type>session</type><listen>" << address_ << "</listen>"
      << "<servicedir>" << directory_.string() << "</servicedir>"
      << R"(<auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/>)"
      << R"(<allow eavesdrop="true"/><allow own="*"/></policy></busconfig>)";

    std::array<int, 2> ready{};
    REQUIRE(pipe(ready.data()) == 0);
    pid_ = fork();
    REQUIRE(pid_ >= 0);
    if (pid_ == 0) {
      prctl(PR_SET_PDEATHSIG, SIGKILL);
      dup2(ready[1], STDOUT_FILENO);
      close(ready[0]);
      close(ready[1]);
      execlp("dbus-daemon", "dbus-daemon", config.c_str(), "--nofork", "--print-address", nullptr);
      _exit(127);
    }
    close(ready[1]);
    // It prints the address once it listens.
    char first = 0;
    const bool listens = read(ready[0], &first, 1) == 1;
    close(ready[0]);
    REQUIRE(listens);
    REQUIRE(setenv("DBUS_SESSION_BUS_ADDRESS", address_.c_str(), 1) == 0);
  }

  PrivateBus(const PrivateBus&) = delete;
  PrivateBus& operator=(const PrivateBus&) = delete;

  ~PrivateBus() {
    Kill();
    std::error_code ignored;
    std::filesystem::remove_all(directory_, ignored);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bus", 1);
  }

  const std::string& address() const { return address_; }

  // How often the service has written that it is about to crash.
  int crashes() const {
    std::ifstream file(directory_ / "crashes");
    int lines = 0;
    for (std::string line; std::getline(file, line);) {
      ++lines;
    }
    return lines;
  }

  void Kill() {
    if (pid_ > 0) {
      kill(pid_, SIGKILL);
      waitpid(pid_, nullptr, 0);
      pid_ = -1;
    }
  }

 private:
  std::filesystem::path directory_;
  std::string address_;
  pid_t pid_ = -1;
};

// Another process on a private bus, which sends signals straight to one connection.
class Intruder {
 public:
  explicit Intruder(const std::string& address) {
    REQUIRE(sd_bus_new(&bus_) >= 0);
    REQUIRE(sd_bus_set_address(bus_, address.c_str()) >= 0);
    REQUIRE(sd_bus_set_bus_client(bus_, 1) >= 0);
    REQUIRE(sd_bus_start(bus_) >= 0);
  }
  Intruder(const Intruder&) = delete;
  Intruder& operator=(const Intruder&) = delete;
  ~Intruder() { sd_bus_close_unref(bus_); }

  // Sends a signal to the connection named `to`, which the daemon has passed on once this returns.
  template <typename... Args>
  void Send(const std::string& to, const char* path, const char* interface, const char* member,
            const char* types, Args... args) const {
    sd_bus_message* signal = nullptr;
    REQUIRE(sd_bus_message_new_signal(bus_, &signal, path, interface, member) >= 0);
    REQUIRE(sd_bus_message_set_destination(signal, to.c_str()) >= 0);
    REQUIRE(sd_bus_message_append(signal, types, args...) >= 0);
    REQUIRE(sd_bus_send(bus_, signal, nullptr) >= 0);
    sd_bus_message_unref(signal);
    REQUIRE(sd_bus_call_method(bus_, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                               "org.freedesktop.DBus", "GetId", nullptr, nullptr, "") >= 0);
  }

 private:
  sd_bus* bus_ = nullptr;
};

// Answers the calls to the desktop portal on the private bus, on a thread of its own.
class PortalThread {
 public:
  // `handler` gets each call, with `data`. `turn` is called again and again between them, if given.
  // Takes the name from another portal, if there is one.
  PortalThread(sd_bus_message_handler_t handler, void* data, std::function<void(sd_bus*)> turn = {})
      : turn_(std::move(turn)) {
    REQUIRE(sd_bus_open_user(&bus_) >= 0);
    REQUIRE(sd_bus_add_object(bus_, nullptr, "/org/freedesktop/portal/desktop", handler, data) >=
            0);
    REQUIRE(sd_bus_request_name(bus_, "org.freedesktop.portal.Desktop",
                                SD_BUS_NAME_ALLOW_REPLACEMENT | SD_BUS_NAME_REPLACE_EXISTING) >= 0);
    thread_ = std::jthread([this](const std::stop_token& stop) { Serve(stop); });
  }

  PortalThread(const PortalThread&) = delete;
  PortalThread& operator=(const PortalThread&) = delete;

  ~PortalThread() {
    thread_.request_stop();
    thread_.join();
    sd_bus_close_unref(bus_);
  }

 private:
  void Serve(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      if (turn_) {
        turn_(bus_);
      }
      // Fails once the daemon is gone.
      const int processed = sd_bus_process(bus_, nullptr);
      if (processed < 0) {
        return;
      }
      if (processed == 0) {
        sd_bus_wait(bus_, 5000);
      }
    }
  }

  const std::function<void(sd_bus*)> turn_;
  sd_bus* bus_ = nullptr;
  std::jthread thread_;
};

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_PRIVATE_BUS_HPP_
