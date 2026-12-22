#include "mimikit/signal.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace mimikit {
namespace detail {
namespace {

// What an effect or a computed read in its last run.
struct Dependency {
  Node* source;           // Null once the source is destroyed.
  std::size_t slot;       // Where the observer is in the source's subscribers.
  std::uint64_t version;  // The source's version when it was read.
};

struct Subscriber {
  Node* observer;
  std::size_t index;  // Where the source is in the observer's dependencies.
};

// The effects that are due, in the order they were made.
using Queue = std::map<std::uint64_t, Node*>;

// The graph of one thread.
struct Runtime {
  Node* running = nullptr;  // The effect or computed whose reads subscribe it.
  Queue* queue = nullptr;   // Allocated while effects are due, so that there is nothing to destroy.
  std::uint64_t last_id = 0;
  std::uint64_t last_stamp = 0;  // Numbers the runs and the changes.
  std::uint64_t flush = 0;
  // Of the current flush: the last id when it began, the runs of effects, without first runs, and
  // how many effects made them, without those that were both made and destroyed in the flush.
  std::uint64_t flush_start_id = 0;
  std::int64_t flush_runs = 0;
  std::int64_t flush_effects = 0;
  int batch_depth = 0;
};

constinit thread_local Runtime runtime;

constexpr int kMaxRunsPerFlush = 100;

}  // namespace

struct Node {
  std::move_only_function<bool()> compute;  // Empty for a signal.
  bool is_effect = false;
  std::vector<Dependency> dependencies;  // In the order they were read.
  std::vector<Subscriber> subscribers;   // In no order.
  const Runtime* owner = &runtime;       // Tells the threads apart.
  std::uint64_t id = ++runtime.last_id;
  std::uint64_t version = 0;    // Grows with every change of the value.
  std::uint64_t run_stamp = 0;  // Of its current or last run.
  std::uint64_t read_by = 0;    // The stamp of the last run that read it.
  std::uint64_t marked_by = 0;  // The stamp of the last change that reached it.
  std::uint64_t flush = 0;      // The last flush it ran in,
  int runs = 0;                 // and how often.
  bool stale = false;           // Something it depends on may have changed.
  bool never_run = true;
  bool busy = false;  // Being refreshed, so it is not deleted yet.
  bool dead = false;  // Destroyed while busy.
};

namespace {

void CheckThread([[maybe_unused]] const Node& node) {
  // NOLINTNEXTLINE(misc-static-assert): a false positive, it is only known at run time.
  assert(node.owner == &runtime && "signals and effects belong to the thread that made them");
}

// Removes the node from the subscribers of all it read. Constant time for each.
void Unsubscribe(Node& node) {
  for (const Dependency& dependency : node.dependencies) {
    if (dependency.source == nullptr) {
      continue;
    }
    std::vector<Subscriber>& subscribers = dependency.source->subscribers;
    const Subscriber last = subscribers.back();
    subscribers.pop_back();
    if (dependency.slot < subscribers.size()) {
      subscribers[dependency.slot] = last;
      last.observer->dependencies[last.index].slot = dependency.slot;
    }
  }
  node.dependencies.clear();
}

void Destroy(Node* node) {
  CheckThread(*node);
  node->dead = true;
  if (node->is_effect && node->flush == runtime.flush && node->id > runtime.flush_start_id) {
    --runtime.flush_effects;
  }
  Unsubscribe(*node);
  for (const Subscriber& subscriber : node->subscribers) {
    subscriber.observer->dependencies[subscriber.index].source = nullptr;
  }
  node->subscribers.clear();
  if (node->is_effect && runtime.queue != nullptr) {
    runtime.queue->erase(node->id);
  }
  if (!node->busy) {
    delete node;
  }
}

void Refresh(Node& node);

// Returns whether anything `node` read has a new value, bringing computeds up to date on the way.
// It stops at the first one, because the run may not read the later ones again.
bool DependenciesChanged(Node& node) {
  // Refreshing may destroy sources, or `node` itself, which empties the list.
  for (std::size_t i = 0; i < node.dependencies.size(); ++i) {
    if (Node* source = node.dependencies[i].source; source != nullptr) {
      Refresh(*source);
    }
    if (i >= node.dependencies.size()) {
      break;
    }
    const Dependency& dependency = node.dependencies[i];
    if (dependency.source != nullptr && dependency.source->version != dependency.version) {
      return true;
    }
  }
  return false;
}

// Counts a run of an effect other than its first, and returns whether it may run.
//
// Many runs alone do not show that an effect triggers itself: it runs again after each younger
// effect that writes what it reads, and there may be any number of those. So it is stopped only if
// the flush as a whole also runs on, past the limit for each of its effects. Effects made and
// destroyed in the flush do not count, or a loop that replaces an effect on each turn would raise
// its own limit.
bool CountRun(Node& node) {
  if (node.flush != runtime.flush) {
    node.flush = runtime.flush;
    node.runs = 0;
    ++runtime.flush_effects;
  }
  ++node.runs;
  ++runtime.flush_runs;
  const bool allowed =
    node.runs <= kMaxRunsPerFlush || runtime.flush_runs <= kMaxRunsPerFlush * runtime.flush_effects;
  // NOLINTNEXTLINE(misc-static-assert): a false positive, it is only known at run time.
  assert(allowed && "an effect keeps triggering itself");
  return allowed;
}

void Run(Node& node) {
  Unsubscribe(node);
  node.never_run = false;
  node.run_stamp = ++runtime.last_stamp;
  Node* previous = std::exchange(runtime.running, &node);
  if (node.compute()) {
    ++node.version;
  }
  runtime.running = previous;
}

// Runs a computed or an effect if something it read has changed.
void Refresh(Node& node) {
  // NOLINTNEXTLINE(misc-static-assert): a false positive, it is only known at run time.
  assert(!node.busy && "a computed reads itself");
  if (node.busy || !node.stale) {
    return;
  }
  node.busy = true;
  const bool changed = node.never_run || DependenciesChanged(node);
  node.stale = false;
  if (changed && !node.dead && (!node.is_effect || node.never_run || CountRun(node))) {
    Run(node);
  }
  node.busy = false;
  if (node.dead) {
    delete &node;
  }
}

// Marks what depends on `node` as stale and queues the effects among it.
void Mark(const Node& node, std::uint64_t stamp) {
  for (const Subscriber& subscriber : node.subscribers) {
    Node& observer = *subscriber.observer;
    observer.stale = true;
    if (observer.is_effect) {
      if (runtime.queue == nullptr) {
        runtime.queue = new Queue;
      }
      runtime.queue->try_emplace(observer.id, &observer);
    } else if (observer.marked_by != stamp) {
      observer.marked_by = stamp;
      Mark(observer, stamp);
    }
  }
}

void Flush() {
  if (runtime.queue == nullptr) {
    return;
  }
  // Changes made by the effects join this flush.
  ++runtime.batch_depth;
  ++runtime.flush;
  runtime.flush_start_id = runtime.last_id;
  runtime.flush_runs = 0;
  runtime.flush_effects = 0;
  while (!runtime.queue->empty()) {
    Node* node = runtime.queue->begin()->second;
    runtime.queue->erase(runtime.queue->begin());
    Refresh(*node);
  }
  delete std::exchange(runtime.queue, nullptr);
  --runtime.batch_depth;
}

}  // namespace

Source::Source() : node_(new Node) {}

Source::Source(std::move_only_function<bool()> compute) : Source() {
  node_->compute = std::move(compute);
  node_->stale = true;
}

Source::~Source() { Destroy(node_); }

void Source::Refresh() const {
  CheckThread(*node_);
  detail::Refresh(*node_);
}

void Source::Read() const {
  Refresh();
  Node* observer = runtime.running;
  // One subscription for each run is enough. A computed that ran in between may hide an earlier
  // read, which only costs a second entry.
  if (observer == nullptr || observer->dead || node_->read_by == observer->run_stamp) {
    return;
  }
  node_->read_by = observer->run_stamp;
  observer->dependencies.push_back(
    {.source = node_, .slot = node_->subscribers.size(), .version = node_->version});
  node_->subscribers.push_back({.observer = observer, .index = observer->dependencies.size() - 1});
}

void Source::Changed() const {
  CheckThread(*node_);
  ++node_->version;
  Mark(*node_, ++runtime.last_stamp);
  if (runtime.batch_depth == 0) {
    Flush();
  }
}

UntrackedScope::UntrackedScope() : previous_(std::exchange(runtime.running, nullptr)) {}

UntrackedScope::~UntrackedScope() { runtime.running = previous_; }

}  // namespace detail

Batch::Batch() { ++detail::runtime.batch_depth; }

Batch::~Batch() {
  if (--detail::runtime.batch_depth == 0) {
    detail::Flush();
  }
}

Effect::Effect(std::move_only_function<void()> run) : node_(new detail::Node) {
  node_->compute = [run = std::move(run)] mutable {
    run();
    return false;
  };
  node_->is_effect = true;
  node_->stale = true;
  // What the first run changes takes effect after it.
  const Batch batch;
  detail::Refresh(*node_);
}

Effect::Effect(Effect&& other) noexcept : node_(std::exchange(other.node_, nullptr)) {}

Effect& Effect::operator=(Effect&& other) noexcept {
  if (this != &other) {
    // The old effect stops now, not when `other` dies.
    detail::Node* old = std::exchange(node_, std::exchange(other.node_, nullptr));
    if (old != nullptr) {
      detail::Destroy(old);
    }
  }
  return *this;
}

Effect::~Effect() {
  if (node_ != nullptr) {
    detail::Destroy(node_);
  }
}

}  // namespace mimikit
