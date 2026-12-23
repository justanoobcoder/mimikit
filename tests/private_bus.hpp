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
#include <string>
#include <system_error>

#include <doctest/doctest.h>

namespace mimikit {

// A dbus-daemon of its own in a temporary directory, which $DBUS_SESSION_BUS_ADDRESS names. The
// kernel kills it if the test dies.
class PrivateBus {
 public:
  PrivateBus() {
    std::string pattern = (std::filesystem::temp_directory_path() / "mimikit-bus-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    directory_ = pattern;
    const std::string address = "unix:path=" + (directory_ / "bus").string();
    const std::string config = "--config-file=" + (directory_ / "bus.conf").string();
    std::ofstream(directory_ / "bus.conf")
      << "<busconfig><type>session</type><listen>" << address << "</listen>"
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
    REQUIRE(setenv("DBUS_SESSION_BUS_ADDRESS", address.c_str(), 1) == 0);
  }

  PrivateBus(const PrivateBus&) = delete;
  PrivateBus& operator=(const PrivateBus&) = delete;

  ~PrivateBus() {
    Kill();
    std::error_code ignored;
    std::filesystem::remove_all(directory_, ignored);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bus", 1);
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
  pid_t pid_ = -1;
};

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_PRIVATE_BUS_HPP_
