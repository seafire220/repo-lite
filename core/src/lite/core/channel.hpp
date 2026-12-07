// What joins the conversation's threads (conversation.hpp): queues between them, and a way to stop all the work of
// one reply at once.
//
// Each reply is a Turn. Everything that waits during it (a queue, a request on the network) is attached to the turn
// while it exists, and stopping the turn wakes and closes all of it at once: that is how interrupting a reply stops
// every thread working on it within a moment, as cancelling Standard's asyncio tasks does.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace lite::core {

using Clock = std::chrono::steady_clock;

inline Clock::time_point after(double seconds) {
    return Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
}

// Something a turn closes when it is stopped.
class Closable {
public:
    virtual ~Closable() = default;
    virtual void close() = 0;
};

class Turn : public Closable {
public:
    Turn() = default;
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;

    // Stop everything attached to it, now and from now on. Safe from any thread, more than once.
    void close() override { stop(); }
    void stop() {
        std::lock_guard lock(mutex_);
        stopped_ = true;
        for (Closable* c : attached_) c->close();
    }
    bool stopped() const { return stopped_.load(); }

    // Attached things close at once if the turn has already stopped.
    void attach(Closable* c) {
        std::lock_guard lock(mutex_);
        attached_.push_back(c);
        if (stopped_) c->close();
    }
    void detach(Closable* c) {
        std::lock_guard lock(mutex_);
        attached_.erase(std::remove(attached_.begin(), attached_.end(), c), attached_.end());
    }

private:
    std::mutex mutex_;
    std::vector<Closable*> attached_;
    std::atomic<bool> stopped_{false};
};

// A part of a turn that can be stopped on its own (a sentence's sound, the fetching of a reply's sound), and stops
// with the turn.
class SubTurn : public Turn {
public:
    explicit SubTurn(Turn& parent) : parent_(parent) { parent_.attach(this); }
    ~SubTurn() override { parent_.detach(this); }

private:
    Turn& parent_;
};

// A flag for work that checks it (a request on the network): set when its turn stops, or by hand.
class Stopper : public Closable {
public:
    explicit Stopper(Turn& turn) : turn_(turn) { turn_.attach(this); }
    ~Stopper() override { turn_.detach(this); }
    Stopper(const Stopper&) = delete;
    Stopper& operator=(const Stopper&) = delete;
    void close() override { flag = true; }
    std::atomic<bool> flag{false};

private:
    Turn& turn_;
};

// A queue between two threads. put() waits while it is full (if it has a limit); take() waits until something comes,
// the time is up, or the queue is closed. Closing (by hand, or by its turn stopping) wakes everything waiting and
// drops what is left: a closed queue gives nothing more.
template <typename T>
class Channel : public Closable {
public:
    enum class Got { Item, Timeout, Closed };

    explicit Channel(Turn& turn, size_t limit = 0) : turn_(turn), limit_(limit) { turn_.attach(this); }
    ~Channel() override { turn_.detach(this); }
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    // False once closed (the item is dropped).
    bool put(T item) {
        std::unique_lock lock(mutex_);
        space_.wait(lock, [&] { return closed_ || limit_ == 0 || items_.size() < limit_; });
        if (closed_) return false;
        items_.push_back(std::move(item));
        ready_.notify_one();
        return true;
    }

    Got take(T& out, Clock::time_point until) {
        std::unique_lock lock(mutex_);
        if (!ready_.wait_until(lock, until, [&] { return closed_ || !items_.empty(); })) return Got::Timeout;
        if (closed_) return Got::Closed;
        out = std::move(items_.front());
        items_.pop_front();
        space_.notify_one();
        return Got::Item;
    }

    void close() override {
        std::lock_guard lock(mutex_);
        closed_ = true;
        items_.clear();
        ready_.notify_all();
        space_.notify_all();
    }

private:
    Turn& turn_;
    size_t limit_;
    std::mutex mutex_;
    std::condition_variable ready_, space_;
    std::deque<T> items_;
    bool closed_ = false;
};

}  // namespace lite::core
