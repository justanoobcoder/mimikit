#include "mimikit/signal.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/prop.hpp"

namespace mimikit {
namespace {

// Runs `fn` in a child process and returns whether it ended in abort(), as a failed assert does.
template <typename F>
bool Aborts(F fn) {
  const pid_t child = fork();
  if (child == 0) {
    // Neither the message of the assert nor doctest's report of the signal is wanted.
    static_cast<void>(std::signal(SIGABRT, SIG_DFL));
    static_cast<void>(close(STDERR_FILENO));
    fn();
    _exit(0);
  }
  int status = 0;
  REQUIRE(waitpid(child, &status, 0) == child);
  return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}

// Sets the signal from inside the effect until it reaches `target`, and returns where it got.
int CountUpTo(int target) {
  const Signal<int> count(0);
  const Effect effect([count, target] {
    if (const int value = count.get(); value < target) {
      count.set(value + 1);
    }
  });
  return count.Peek();
}

TEST_CASE("An effect runs at once and again when what it read changes") {
  const Signal<int> count(1);
  std::vector<int> seen;
  const Effect effect([&] { seen.push_back(count.get()); });
  count.set(2);
  CHECK(seen == std::vector{1, 2});
}

TEST_CASE("Peek reads without subscribing") {
  const Signal<int> count(1);
  const Computed<int> twice([count] { return count.get() * 2; });
  int runs = 0;
  const Effect effect([&] {
    static_cast<void>(count.Peek());
    static_cast<void>(twice.Peek());
    ++runs;
  });
  count.set(2);
  CHECK(runs == 1);
  CHECK(twice.Peek() == 4);
}

TEST_CASE("set ignores an equal value, Update always notifies") {
  const Signal<std::string> name("a");
  int runs = 0;
  const Effect effect([&] {
    static_cast<void>(name.get());
    ++runs;
  });
  name.set("a");
  CHECK(runs == 1);
  name.Update([](std::string&) {});
  CHECK(runs == 2);
  name.Update([](std::string& value) { value += 'b'; });
  CHECK(name.Peek() == "ab");
  CHECK(runs == 3);
}

TEST_CASE("set always notifies for a type without ==, also inside a container") {
  struct Opaque {};
  const Signal<Opaque> one(Opaque{});
  const Signal<std::vector<Opaque>> many(std::vector<Opaque>{});
  int runs = 0;
  const Effect effect([&] {
    static_cast<void>(one.get());
    static_cast<void>(many.get());
    ++runs;
  });
  one.set(Opaque{});
  many.set({});
  CHECK(runs == 3);
}

TEST_CASE("A Batch runs the effects once, when the outermost ends") {
  const Signal<int> a(1);
  const Signal<int> b(2);
  std::vector<int> sums;
  const Effect effect([&] { sums.push_back(a.get() + b.get()); });
  {
    const Batch outer;
    a.set(10);
    {
      const Batch inner;
      b.set(20);
    }
    CHECK(sums == std::vector{3});
  }
  CHECK(sums == std::vector{3, 30});
}

TEST_CASE("A computed is lazy and cached") {
  const Signal<int> count(1);
  int computations = 0;
  const Computed<int> twice([&] {
    ++computations;
    return count.get() * 2;
  });
  CHECK(computations == 0);
  CHECK(twice.get() == 2);
  CHECK(twice.get() == 2);
  CHECK(computations == 1);
  count.set(2);
  count.set(3);
  CHECK(computations == 1);
  CHECK(twice.get() == 6);
  CHECK(computations == 2);
}

TEST_CASE("A computed read inside a Batch is up to date") {
  const Signal<int> count(1);
  const Computed<int> twice([count] { return count.get() * 2; });
  const Effect effect([twice] { static_cast<void>(twice.get()); });
  const Batch batch;
  count.set(5);
  CHECK(twice.get() == 10);
}

TEST_CASE("An effect sees no half-updated diamond and runs once") {
  const Signal<int> source(1);
  const Computed<int> left([source] { return source.get() + 1; });
  const Computed<int> right([source] { return source.get() * 10; });
  const Computed<int> bottom([left, right] { return left.get() + right.get(); });
  std::vector<std::pair<int, int>> seen;
  const Effect effect([&] { seen.emplace_back(source.get(), bottom.get()); });
  source.set(2);
  CHECK(seen == std::vector<std::pair<int, int>>{{1, 12}, {2, 23}});
}

TEST_CASE("An effect does not run if its computed inputs came out equal") {
  const Signal<int> count(1);
  const Computed<bool> positive([count] { return count.get() > 0; });
  const Computed<std::string> label(
    [positive] { return std::string(positive.get() ? "yes" : "no"); });
  int runs = 0;
  const Effect effect([&] {
    static_cast<void>(label.get());
    ++runs;
  });
  count.set(2);
  CHECK(runs == 1);
  count.set(-1);
  CHECK(runs == 2);
}

TEST_CASE("Dependencies are collected again on each run") {
  const Signal<bool> use_first(true);
  const Signal<int> first(1);
  const Signal<int> second(2);
  int computations = 0;
  const Computed<int> doubled([&] {
    ++computations;
    return first.get() * 2;
  });
  std::vector<int> seen;
  const Effect effect([&] { seen.push_back(use_first.get() ? doubled.get() : second.get()); });
  second.set(3);
  CHECK(seen == std::vector{2});
  {
    const Batch batch;
    use_first.set(false);
    first.set(5);
  }
  // The computed that the next run no longer reads is not brought up to date for it.
  CHECK(computations == 1);
  first.set(6);
  CHECK(seen == std::vector{2, 3});
}

TEST_CASE("Effects run in the order they were made") {
  const Signal<int> count(0);
  const Signal<int> other(0);
  std::string order;
  const Effect a([&] {
    static_cast<void>(other.get());
    static_cast<void>(count.get());
    order += 'a';
  });
  const Effect b([&] {
    static_cast<void>(count.get());
    order += 'b';
  });
  const Effect c([&] {
    static_cast<void>(count.get());
    order += 'c';
  });
  // Makes the first one the last to subscribe to `count`.
  other.set(1);
  order.clear();
  count.set(1);
  CHECK(order == "abc");
}

TEST_CASE("A set inside an effect joins the current flush") {
  const Signal<int> input(0);
  const Signal<int> derived(0);
  std::string order;
  const Effect early([&] {
    static_cast<void>(derived.get());
    order += 'a';
  });
  const Effect writer([&] {
    derived.set(input.get());
    order += 'w';
  });
  const Effect late([&] {
    static_cast<void>(input.get());
    order += 'z';
  });
  order.clear();
  input.set(1);
  // The earlier effect that the set made due runs before the later one, after the writer is done.
  CHECK(order == "waz");
}

TEST_CASE("The first run of an effect finishes before what it changes takes effect") {
  const Signal<int> count(0);
  std::string order;
  const Effect reader([&] {
    static_cast<void>(count.get());
    order += 'r';
  });
  const Effect writer([&] {
    count.set(1);
    order += 'w';
  });
  CHECK(order == "rwr");
}

TEST_CASE("An effect made inside an effect keeps its reads and may be destroyed by it") {
  const Signal<int> outer_value(0);
  const Signal<int> inner_value(0);
  std::string order;
  std::optional<Effect> child;
  const Effect parent([&] {
    order += 'p';
    static_cast<void>(outer_value.get());
    child.reset();
    child.emplace([&] {
      static_cast<void>(inner_value.get());
      order += 'c';
    });
  });
  CHECK(order == "pc");
  inner_value.set(1);
  CHECK(order == "pcc");
  {
    const Batch batch;
    inner_value.set(2);
    outer_value.set(1);
  }
  // The parent ran first and replaced the child that was due.
  CHECK(order == "pccpc");
}

TEST_CASE("Untracked reads without subscribing and returns the result") {
  const Signal<int> tracked(1);
  const Signal<int> ignored(2);
  int runs = 0;
  int sum = 0;
  const Effect effect([&] {
    const int value = Untracked([&] { return ignored.get(); });
    sum = tracked.get() + value;
    ++runs;
  });
  ignored.set(5);
  CHECK(runs == 1);
  tracked.set(3);
  CHECK(sum == 8);
}

TEST_CASE("A destroyed effect stops, from wherever it is destroyed") {
  const Signal<int> count(0);
  int runs = 0;
  const auto body = [&] {
    static_cast<void>(count.get());
    ++runs;
  };

  SUBCASE("outside any effect") {
    std::optional<Effect> effect(std::in_place, body);
    effect.reset();
    count.set(1);
    CHECK(runs == 1);
  }
  SUBCASE("inside another effect, while it is queued") {
    std::optional<Effect> victim;
    const Effect killer([&] {
      if (count.get() > 0) {
        victim.reset();
      }
    });
    victim.emplace(body);
    count.set(1);
    CHECK(runs == 1);
  }
  SUBCASE("in a Batch, while it is queued") {
    std::optional<Effect> effect(std::in_place, body);
    const Batch batch;
    count.set(1);
    effect.reset();
  }
  SUBCASE("inside its own run") {
    std::optional<Effect> effect;
    const auto alive = std::make_shared<int>(0);
    effect.emplace([&, alive] {
      if (count.get() > 0) {
        effect.reset();
        // The function and its captures outlive the run.
        ++*alive;
        static_cast<void>(count.get());
        ++runs;
      }
    });
    count.set(1);
    CHECK(alive.use_count() == 1);
    count.set(2);
    CHECK(runs == 1);
  }
  SUBCASE("by move assignment") {
    Effect effect(body);
    Effect other([] {});
    effect = std::move(other);
    count.set(1);
    CHECK(runs == 1);
  }
  CHECK(runs <= 1);
}

TEST_CASE("A moved Effect keeps running") {
  const Signal<int> count(0);
  int runs = 0;
  std::vector<Effect> effects;
  {
    Effect effect([&] {
      static_cast<void>(count.get());
      ++runs;
    });
    effects.push_back(std::move(effect));
  }
  count.set(1);
  CHECK(runs == 2);
}

TEST_CASE("A signal may die while an effect that read it lives") {
  const Signal<int> other(0);
  std::optional<Signal<int>> doomed(std::in_place, 7);
  int runs = 0;
  const Effect effect([&] {
    if (doomed) {
      static_cast<void>(doomed->get());
    }
    static_cast<void>(other.get());
    ++runs;
  });
  doomed.reset();
  other.set(1);
  other.set(2);
  CHECK(runs == 3);
}

TEST_CASE("A computed may drop its last handle while it computes") {
  const Signal<int> count(1);
  std::optional<Computed<int>> holder;
  holder.emplace([&] {
    const int value = count.get();
    if (value > 1) {
      holder.reset();
    }
    return value;
  });

  SUBCASE("when read directly") {
    CHECK(holder->get() == 1);
    count.set(2);
    CHECK(holder->get() == 2);
    CHECK_FALSE(holder.has_value());
  }
  SUBCASE("when an effect checks it") {
    int runs = 0;
    const Effect effect([&] {
      if (holder) {
        static_cast<void>(holder->get());
      }
      ++runs;
    });
    count.set(2);
    CHECK_FALSE(holder.has_value());
    count.set(3);
    CHECK(runs == 1);
  }
}

TEST_CASE("A computed may destroy the effect that is checking it") {
  const Signal<int> count(1);
  std::optional<Effect> effect;
  const Computed<int> value([&] {
    if (count.get() > 1) {
      effect.reset();
    }
    return count.get();
  });
  int runs = 0;
  effect.emplace([&] {
    static_cast<void>(value.get());
    ++runs;
  });
  count.set(2);
  CHECK_FALSE(effect.has_value());
  CHECK(runs == 1);
}

// Uses a signal when it dies.
class SetsOnDeath {
 public:
  SetsOnDeath(const Signal<int>& target, int value) : target_(target), value_(value) {}
  SetsOnDeath(const SetsOnDeath&) = delete;
  SetsOnDeath& operator=(const SetsOnDeath&) = delete;
  ~SetsOnDeath() { target_.set(value_); }

 private:
  Signal<int> target_;
  int value_;
};

TEST_CASE("The destructor of a replaced value may set signals") {
  const Signal<int> count(0);
  const Signal<std::shared_ptr<SetsOnDeath>> holder(std::make_shared<SetsOnDeath>(count, 1));
  std::vector<std::pair<bool, int>> seen;
  const Effect effect([&] { seen.emplace_back(holder.get() != nullptr, count.get()); });
  holder.set(nullptr);
  CHECK(seen == std::vector<std::pair<bool, int>>{{true, 0}, {false, 1}});
}

TEST_CASE("A signal with thousands of subscribers loses them in any order") {
  constexpr int kEffects = 20000;
  const Signal<int> count(0);
  int runs = 0;
  std::vector<std::optional<Effect>> effects(kEffects);
  for (std::optional<Effect>& effect : effects) {
    effect.emplace([&] {
      static_cast<void>(count.get());
      ++runs;
    });
  }
  // First every third from the front, then half of the rest from the back.
  for (int i = 0; i < kEffects; i += 3) {
    effects[i].reset();
  }
  int left = 0;
  for (int i = kEffects - 1; i >= 0; --i) {
    if (effects[i] && i % 2 == 0) {
      effects[i].reset();
    }
    left += effects[i] ? 1 : 0;
  }
  runs = 0;
  count.set(1);
  CHECK(runs == left);
}

TEST_CASE("An old effect runs again after each of many younger writers, however many there are") {
  constexpr int kWriters = 150;
  const Signal<int> input(0);
  std::vector<Signal<int>> cells;
  cells.reserve(kWriters);
  for (int i = 0; i < kWriters; ++i) {
    cells.emplace_back(0);
  }
  const Computed<int> total([&] {
    int sum = 0;
    for (const Signal<int>& cell : cells) {
      sum += cell.get();
    }
    return sum;
  });
  int runs = 0;
  int seen = 0;
  const Effect reader([&] {
    seen = total.get();
    ++runs;
  });
  std::vector<Effect> writers;
  writers.reserve(kWriters);
  for (const Signal<int>& cell : cells) {
    writers.emplace_back([input, cell] { cell.set(input.get()); });
  }
  runs = 0;
  input.set(1);
  CHECK(seen == kWriters);
  // A Computed between the writers and the reader saves nothing.
  CHECK(runs == kWriters);
}

TEST_CASE("Writers that are destroyed in the same update do not use up the runs of the reader") {
  constexpr int kWriters = 150;
  const Signal<int> input(0);
  const Signal<int> total(0);
  int seen = 0;
  const Effect reader([&] { seen = total.get(); });
  std::vector<Effect> writers;
  writers.reserve(kWriters);
  for (int i = 0; i < kWriters; ++i) {
    writers.emplace_back([input, total] {
      if (input.get() == 1) {
        total.set(total.Peek() + 1);
      }
    });
  }
  // As a list that is cleared once every row has reported.
  const Effect clear([&] {
    if (total.get() == kWriters) {
      writers.clear();
      total.set(1000);
    }
  });
  input.set(1);
  CHECK(writers.empty());
  CHECK(seen == 1000);
}

TEST_CASE("Computeds in place of writing effects run the reader once") {
  const Signal<int> input(0);
  std::vector<Computed<int>> cells;
  cells.reserve(150);
  for (int i = 0; i < 150; ++i) {
    cells.emplace_back([input] { return input.get(); });
  }
  int runs = 0;
  int seen = 0;
  const Effect reader([&] {
    seen = 0;
    for (const Computed<int>& cell : cells) {
      seen += cell.get();
    }
    ++runs;
  });
  input.set(1);
  CHECK(seen == 150);
  CHECK(runs == 2);
}

// Each effect of the loop is replaced on each turn, after running twice. Returns how many turns it
// took, at most `target`.
int ReplaceUpTo(int target) {
  const Signal<int> turn(0);
  std::optional<Effect> child;
  const Effect parent([&] {
    const int value = turn.get();
    child.reset();
    if (value == target) {
      return;
    }
    const Signal<bool> again(false);
    child.emplace([turn, again, value] {
      if (again.get()) {
        turn.set(value + 1);
      } else {
        again.set(true);
      }
    });
  });
  return turn.Peek();
}

TEST_CASE("A loop that replaces its effects is stopped") {
#ifdef NDEBUG
  CHECK(ReplaceUpTo(1000) < 200);
#else
  CHECK(Aborts([] { static_cast<void>(ReplaceUpTo(1000)); }));
#endif
}

TEST_CASE("An effect may trigger itself until the value settles, up to 100 runs in a flush") {
  CHECK(CountUpTo(5) == 5);
  // The first run is not part of the flush, which then makes exactly 100 runs.
  CHECK(CountUpTo(100) == 100);
}

// Debug builds assert, so the runaway effect has a process of its own.
TEST_CASE("An effect that keeps triggering itself is stopped") {
#ifdef NDEBUG
  CHECK(CountUpTo(1000) == 101);
#else
  CHECK(Aborts([] { static_cast<void>(CountUpTo(101)); }));
#endif
}

#ifndef NDEBUG
TEST_CASE("Using a signal on another thread asserts") {
  CHECK(Aborts([] {
    const Signal<int> count(0);
    std::thread([&] { static_cast<void>(count.get()); }).join();
  }));
  CHECK(Aborts([] {
    const Signal<int> count(0);
    std::thread([&] { count.set(1); }).join();
  }));
}
#endif

TEST_CASE("A Prop holds a constant") {
  const Prop<std::string> label = "Clear";
  CHECK(label.is_constant());
  CHECK(label.get() == "Clear");
  CHECK(Prop<std::string>().get().empty());
  CHECK(Prop<float>(14).get() == 14.0F);
}

TEST_CASE("A Prop follows a signal, a computed or a function") {
  const Signal<std::string> name("a");
  const Computed<std::string> greeting([name] { return "hi " + name.get(); });
  const Prop<std::string> from_signal = name;
  const Prop<std::string> from_computed = greeting;
  const Prop<std::string> from_function = [name] { return name.get() + "!"; };
  // A lambda without captures converts to bool, but must be called.
  const Prop<bool> off = [] { return false; };
  CHECK_FALSE(off.get());
  CHECK_FALSE(off.is_constant());
  CHECK_FALSE(from_signal.is_constant());
  CHECK_FALSE(from_computed.is_constant());
  CHECK_FALSE(from_function.is_constant());

  std::string seen;
  const Effect effect(
    [&] { seen = from_signal.get() + "," + from_computed.get() + "," + from_function.get(); });
  name.set("b");
  CHECK(seen == "b,hi b,b!");
}

struct Options {
  Prop<std::string> label{};
  Prop<float> size = 14;
};

TEST_CASE("A Prop works as a member of an option struct") {
  const Options options = {.label = "Clear"};
  CHECK(options.label.get() == "Clear");
  CHECK(options.size.get() == 14.0F);
}

}  // namespace
}  // namespace mimikit
