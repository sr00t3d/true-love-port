// Thread/mutex compatibility for the shared core.
//
// Linux and PS4 have real std::mutex/std::thread: tl:: is just an
// alias. The PPU libstdc++ (PS3/PSL1GHT) was built without
// gthreads — std::mutex does not exist and std::thread creates no thread —
// so on PS3 tl:: is implemented on PSL1GHT pthread, which
// is the console's real path. Same semantics on all three: non-recursive
// mutex, thread joined in the destructor if still joinable
// (the core always joins/cancels beforehand, as on Linux).
#pragma once

#if defined(TRUELOVE_PSL1GHT)
extern "C" {
#include <pthread.h>
}
#include <functional>
#include <utility>

namespace tl {
class mutex {
  public:
    mutex() { pthread_mutex_init(&m_, nullptr); }
    ~mutex() { pthread_mutex_destroy(&m_); }
    mutex(const mutex&) = delete;
    mutex& operator=(const mutex&) = delete;
    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }
    bool try_lock() { return pthread_mutex_trylock(&m_) == 0; }
  private:
    pthread_mutex_t m_{};
};

class thread {
  public:
    thread() = default;
    template <typename F>
    explicit thread(F&& f) { start(std::function<void()>(std::forward<F>(f))); }
    thread(thread&& other) noexcept
        : handle_(other.handle_), joinable_(other.joinable_) {
        other.joinable_ = false;
    }
    thread& operator=(thread&& other) noexcept {
        if (joinable_) pthread_join(handle_, nullptr);
        handle_ = other.handle_;
        joinable_ = other.joinable_;
        other.joinable_ = false;
        return *this;
    }
    thread(const thread&) = delete;
    thread& operator=(const thread&) = delete;
    ~thread() { if (joinable_) pthread_join(handle_, nullptr); }
    bool joinable() const { return joinable_; }
    void join() {
        if (joinable_) { pthread_join(handle_, nullptr); joinable_ = false; }
    }
    void detach() {
        if (joinable_) { pthread_detach(handle_); joinable_ = false; }
    }
  private:
    void start(std::function<void()> fn) {
        auto* heap = new std::function<void()>(std::move(fn));
        auto tramp = [](void* arg) -> void* {
            auto* f = static_cast<std::function<void()>*>(arg);
            (*f)();
            delete f;
            return nullptr;
        };
        joinable_ = pthread_create(&handle_, nullptr, tramp, heap) == 0;
        if (!joinable_) { (*heap)(); delete heap; }
    }
    pthread_t handle_{};
    bool joinable_{false};
};
template <typename M>
class lock_guard {
  public:
    explicit lock_guard(M& m) : m_(m) { m_.lock(); }
    ~lock_guard() { m_.unlock(); }
    lock_guard(const lock_guard&) = delete;
    lock_guard& operator=(const lock_guard&) = delete;
  private:
    M& m_;
};
}  // namespace tl
#else
#include <mutex>
#include <thread>
namespace tl {
using mutex = std::mutex;
using thread = std::thread;
template <typename M>
using lock_guard = std::lock_guard<M>;
}  // namespace tl
#endif
