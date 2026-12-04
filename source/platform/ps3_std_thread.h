#pragma once
#if defined(__cplusplus) && defined(LIB_PS3)

extern "C" {
#include <pthread.h>
}
#include <sys/sem.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace ps3cv {

struct cond {
    sys_sem_t sem = 0;
    std::atomic<int> waiters{0};
    std::atomic<int> state{0};
};

inline void ready(cond* c) {
    if (c->state.load() == 2) return;
    int expected = 0;
    if (c->state.compare_exchange_strong(expected, 1)) {
        sys_sem_attr_t attr = {};
        attr.attr_protocol = SYS_SEM_ATTR_PROTOCOL;
        attr.attr_pshared = SYS_SEM_ATTR_PSHARED;
        sysSemCreate(&c->sem, &attr, 0, 0x7FFFFFFF);
        c->state = 2;
    } else {
        while (c->state.load() != 2) usleep(100);
    }
}

inline int init(cond* c, const void*) {
    c->sem = 0;
    c->waiters = 0;
    c->state = 0;
    return 0;
}

inline int destroy(cond* c) {
    if (c->state.load() == 2) sysSemDestroy(c->sem);
    c->state = 0;
    return 0;
}

inline int wait(cond* c, pthread_mutex_t* m) {
    ready(c);
    ++c->waiters;
    pthread_mutex_unlock(m);
    sysSemWait(c->sem, 0);
    pthread_mutex_lock(m);
    return 0;
}

inline int signal(cond* c) {
    ready(c);
    int w = c->waiters.load();
    while (w > 0) {
        if (c->waiters.compare_exchange_weak(w, w - 1)) {
            sysSemPost(c->sem, 1);
            break;
        }
    }
    return 0;
}

inline int broadcast(cond* c) {
    ready(c);
    const int w = c->waiters.exchange(0);
    if (w > 0) sysSemPost(c->sem, w);
    return 0;
}

}

#undef PTHREAD_COND_INITIALIZER
#define PTHREAD_COND_INITIALIZER {}
#define pthread_cond_t ps3cv::cond
#define pthread_cond_init(c, a) ps3cv::init((c), (a))
#define pthread_cond_destroy(c) ps3cv::destroy(c)
#define pthread_cond_wait(c, m) ps3cv::wait((c), (m))
#define pthread_cond_signal(c) ps3cv::signal(c)
#define pthread_cond_broadcast(c) ps3cv::broadcast(c)

namespace std {

class mutex {
public:
    mutex() { pthread_mutex_init(&m_, nullptr); }
    ~mutex() { pthread_mutex_destroy(&m_); }
    mutex(const mutex&) = delete;
    mutex& operator=(const mutex&) = delete;
    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }
    bool try_lock() { return pthread_mutex_trylock(&m_) == 0; }
    pthread_mutex_t* native_handle() { return &m_; }

private:
    pthread_mutex_t m_;
};

class recursive_mutex {
public:
    recursive_mutex() {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&m_, &attr);
        pthread_mutexattr_destroy(&attr);
    }
    ~recursive_mutex() { pthread_mutex_destroy(&m_); }
    recursive_mutex(const recursive_mutex&) = delete;
    recursive_mutex& operator=(const recursive_mutex&) = delete;
    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }
    bool try_lock() { return pthread_mutex_trylock(&m_) == 0; }

private:
    pthread_mutex_t m_;
};

class condition_variable {
public:
    condition_variable() { pthread_cond_init(&c_, nullptr); }
    ~condition_variable() { pthread_cond_destroy(&c_); }
    condition_variable(const condition_variable&) = delete;
    condition_variable& operator=(const condition_variable&) = delete;
    void notify_one() { pthread_cond_signal(&c_); }
    void notify_all() { pthread_cond_broadcast(&c_); }
    void wait(unique_lock<mutex>& lock) { pthread_cond_wait(&c_, lock.mutex()->native_handle()); }
    template <class Predicate>
    void wait(unique_lock<mutex>& lock, Predicate ready) {
        while (!ready()) wait(lock);
    }

private:
    pthread_cond_t c_;
};

class thread {
public:
    thread() = default;
    template <class F, class... Args>
    explicit thread(F&& f, Args&&... args) {
        auto* body = new std::function<void()>(std::bind(std::forward<F>(f), std::forward<Args>(args)...));
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        if (pthread_create(&t_, &attr, &thread::run, body) == 0) joinable_ = true;
        else delete body;
        pthread_attr_destroy(&attr);
    }
    thread(thread&& other) noexcept : t_(other.t_), joinable_(other.joinable_) { other.joinable_ = false; }
    thread& operator=(thread&& other) noexcept {
        if (this != &other) {
            t_ = other.t_;
            joinable_ = other.joinable_;
            other.joinable_ = false;
        }
        return *this;
    }
    thread(const thread&) = delete;
    thread& operator=(const thread&) = delete;
    bool joinable() const { return joinable_; }
    void join() {
        if (joinable_) pthread_join(t_, nullptr);
        joinable_ = false;
    }
    void detach() {
        if (joinable_) pthread_detach(t_);
        joinable_ = false;
    }

private:
    static void* run(void* p) {
        std::unique_ptr<std::function<void()>> body(static_cast<std::function<void()>*>(p));
        (*body)();
        return nullptr;
    }
    pthread_t t_{};
    bool joinable_ = false;
};

namespace this_thread {
template <class Rep, class Period>
void sleep_for(const chrono::duration<Rep, Period>& d) {
    const auto us = chrono::duration_cast<chrono::microseconds>(d).count();
    if (us > 0) usleep((useconds_t)us);
}
inline void yield() { usleep(0); }
}

}

#endif
