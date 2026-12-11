#include <system_error>

#include "runtime/gc.h"

namespace kit {

const MethodTable kFillerWordMt{};
const MethodTable kFillerMt{};

GcWorkers::GcWorkers(unsigned count) {
  for (unsigned id = 1; id < count; ++id) {
    try {
      threads_.emplace_back([this, id] { loop(id); });
    } catch (const std::system_error&) {
      break;  // collect with the threads we got
    }
  }
}

GcWorkers::~GcWorkers() {
  {
    std::lock_guard lock(mutex_);
    stop_ = true;
  }
  start_.notify_all();
  for (std::thread& t : threads_) t.join();
}

void GcWorkers::run(unsigned n, const std::function<void(unsigned)>& f) {
  if (n <= 1) {
    f(0);
    return;
  }
  {
    std::lock_guard lock(mutex_);
    job_ = &f;
    active_ = n - 1;
    running_ = n - 1;
    ++generation_;
  }
  start_.notify_all();
  f(0);
  std::unique_lock lock(mutex_);
  done_.wait(lock, [this] { return running_ == 0; });
  job_ = nullptr;
}

void GcWorkers::loop(unsigned id) {
  uint64_t seen = 0;
  std::unique_lock lock(mutex_);
  for (;;) {
    start_.wait(lock, [&] { return stop_ || generation_ != seen; });
    if (stop_) return;
    seen = generation_;
    if (id > active_) continue;
    const std::function<void(unsigned)>* job = job_;
    lock.unlock();
    (*job)(id);
    lock.lock();
    if (--running_ == 0) done_.notify_one();
  }
}

}  // namespace kit
