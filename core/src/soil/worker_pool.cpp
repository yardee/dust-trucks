#include "soil/worker_pool.h"

#include <algorithm>

namespace dt {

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
  while (true) {
    {
      std::unique_lock lock(mutex_);
      wake_.wait(lock, [&] { return stopping_ || (open_ && job_ != seen); });
      if (stopping_) return;
      seen = job_;
      inside_.fetch_add(1, std::memory_order_relaxed);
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
    while (done_[phase].load(std::memory_order_acquire) < count_) std::this_thread::yield();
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
  while (inside_.load(std::memory_order_acquire) != 0) std::this_thread::yield();
}

}  // namespace dt
