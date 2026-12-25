#pragma once
#include "frame.hpp"
#include <mutex>
#include <optional>
#include <utility>
namespace whiskey {
// Single-slot, bounded producer/consumer mailbox. Never accumulate queued latency.
class LatestFrame {
    std::mutex mutex_;
    std::optional<Frame> pending_;
    uint64_t dropped_{};
public:
    void publish(Frame frame) {
        std::scoped_lock lock(mutex_);
        if(pending_) ++dropped_;
        pending_=std::move(frame);
    }
    std::optional<Frame> take() {
        std::scoped_lock lock(mutex_);
        auto out=std::move(pending_); pending_.reset(); return out;
    }
    uint64_t dropped() { std::scoped_lock lock(mutex_); return dropped_; }
};
}
