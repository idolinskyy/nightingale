#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <streambuf>
#include <string>
#include <utility>

struct LiveInput {
  std::mutex mutex;
  std::condition_variable condition;
  std::string pending;
  bool waiting = false;
  bool closed = false;
};

inline void appendLiveLines(LiveInput &live, std::string text) {
  if (text.empty() || text.back() != '\n') {
    text.push_back('\n');
  }
  {
    std::lock_guard<std::mutex> lock(live.mutex);
    if (live.closed) {
      return;
    }
    live.pending.append(std::move(text));
  }
  live.condition.notify_all();
}

inline void sealLiveInput(LiveInput &live) {
  {
    std::lock_guard<std::mutex> lock(live.mutex);
    live.closed = true;
    live.pending.clear();
  }
  live.condition.notify_all();
}

class LiveInputBuf : public std::streambuf {
public:
  explicit LiveInputBuf(std::shared_ptr<LiveInput> live) : live_(std::move(live)) {}

protected:
  int_type underflow() override {
    if (gptr() < egptr()) {
      return traits_type::to_int_type(*gptr());
    }
    std::unique_lock<std::mutex> lock(live_->mutex);
    if (live_->pending.empty() && !live_->closed) {
      live_->waiting = true;
      live_->condition.notify_all();
      live_->condition.wait(lock, [this] { return !live_->pending.empty() || live_->closed; });
      live_->waiting = false;
    }
    if (live_->pending.empty()) {
      return traits_type::eof();
    }
    chunk_ = std::move(live_->pending);
    live_->pending.clear();
    char *data = chunk_.data();
    setg(data, data, data + chunk_.size());
    return traits_type::to_int_type(*gptr());
  }

private:
  std::shared_ptr<LiveInput> live_;
  std::string chunk_;
};
