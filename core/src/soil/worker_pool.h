#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace dt {

// Runs fn(phase, index) for every index; a phase starts only after the previous one has finished.
// The calling thread takes part. Results must not depend on which thread runs an index.
class WorkerPool {
 public:
  explicit WorkerPool(int threads) : threads_(threads) {}
  ~WorkerPool() { stop(); }
  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  void set_thread_count(int threads);
  void run(int count, int phases, const std::function<void(int, int)>& fn);

 private:
  static constexpr int kMaxPhases = 2;
  static constexpr int kChunk = 2;

  void start();
  void stop();
  void work();
  void take_part();

  int threads_;
  std::vector<std::thread> workers_;
  std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  uint64_t job_ = 0;
  bool open_ = false;
#ifdef __APPLE__
  qos_class_t urgency_ = QOS_CLASS_UNSPECIFIED;  // of the thread that called run
#endif

  const std::function<void(int, int)>* fn_ = nullptr;
  int count_ = 0, phases_ = 0;
  std::atomic<int> inside_{0};
  alignas(64) std::atomic<int> next_[kMaxPhases];
  alignas(64) std::atomic<int> done_[kMaxPhases];
};

}  // namespace dt
