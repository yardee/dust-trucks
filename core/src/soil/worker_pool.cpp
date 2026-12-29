#include "soil/worker_pool.h"

#include <algorithm>
#include <chrono>

namespace dt {

namespace {

constexpr auto kPatience = std::chrono::microseconds(500);  // more than a thread that runs needs to finish
constexpr auto kNap = std::chrono::microseconds(50);

// Waits for work of other threads that is nearly done. Not with yield: macOS then lowers the priority of the thread,
// and the simulation may lose its core for many milliseconds.
template <class Done>
void wait_for(Done&& done) {
  using Clock = std::chrono::steady_clock;
  constexpr int kSpins = 256;
  Clock::time_point start{};
  while (true) {
    for (int i = 0; i < kSpins; ++i) {
      if (done()) return;
#if defined(__aarch64__)
      __builtin_arm_yield();
#endif
    }
    const Clock::time_point now = Clock::now();
    if (start == Clock::time_point{}) start = now;
    // Another program holds the core of the thread that has the work. Spinning on would only keep one more busy.
    if (now - start > kPatience) std::this_thread::sleep_for(kNap);
  }
}

}  // namespace

void WorkerPool::set_thread_count(int threads) {
  stop();
  threads_ = std::max(1, threads);
}

void WorkerPool::start() {
  for (int i = 1; i < threads_; ++i) workers_.emplace_back([this] { work(); });
}

void WorkerPool::stop() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  for (std::thread& worker : workers_) worker.join();
  workers_.clear();
  stopping_ = false;
}

void WorkerPool::work() {
  uint64_t seen = 0;
#ifdef __APPLE__
  qos_class_t urgency = qos_class_self();
#endif
  while (true) {
    {
      std::unique_lock lock(mutex_);
      wake_.wait(lock, [&] { return stopping_ || (open_ && job_ != seen); });
      if (stopping_) return;
      seen = job_;
      inside_.fetch_add(1, std::memory_order_relaxed);
#ifdef __APPLE__
      if (urgency != urgency_ && urgency_ != QOS_CLASS_UNSPECIFIED) {
        urgency = urgency_;
        pthread_set_qos_class_self_np(urgency, 0);
      }
#endif
    }
    take_part();
    inside_.fetch_sub(1, std::memory_order_release);
  }
}

void WorkerPool::take_part() {
  for (int phase = 0; phase < phases_; ++phase) {
    while (true) {
      const int begin = next_[phase].fetch_add(kChunk, std::memory_order_relaxed);
      if (begin >= count_) break;
      const int end = std::min(begin + kChunk, count_);
      for (int i = begin; i < end; ++i) (*fn_)(phase, i);
      done_[phase].fetch_add(end - begin, std::memory_order_release);
    }
    wait_for([&] { return done_[phase].load(std::memory_order_acquire) >= count_; });
  }
}

void WorkerPool::run(int count, int phases, const std::function<void(int, int)>& fn) {
  if (threads_ <= 1 || count <= kChunk) {
    for (int phase = 0; phase < phases; ++phase) {
      for (int i = 0; i < count; ++i) fn(phase, i);
    }
    return;
  }
  if (workers_.empty()) start();
  {
    const std::lock_guard lock(mutex_);
    fn_ = &fn;
    count_ = count;
    phases_ = phases;
#ifdef __APPLE__
    urgency_ = qos_class_self();
#endif
    for (int i = 0; i < kMaxPhases; ++i) {
      next_[i].store(0, std::memory_order_relaxed);
      done_[i].store(0, std::memory_order_relaxed);
    }
    ++job_;
    open_ = true;
  }
  wake_.notify_all();
  take_part();
  {
    const std::lock_guard lock(mutex_);
    open_ = false;
  }
  wait_for([&] { return inside_.load(std::memory_order_acquire) == 0; });
}

}  // namespace dt
