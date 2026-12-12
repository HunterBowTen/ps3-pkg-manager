#pragma once

#if defined(LIB_PS3)

#include <sys/sem.h>
#include <sys/thread.h>

#include <atomic>

namespace lib {

class LightMutex {
public:
    constexpr LightMutex() = default;
    LightMutex(const LightMutex&) = delete;
    LightMutex& operator=(const LightMutex&) = delete;

    void lock() {
        if (count_.fetch_add(1, std::memory_order_acquire) == 0) return;
        ready();
        sysSemWait(sem_, 0);
    }

    void unlock() {
        if (count_.fetch_sub(1, std::memory_order_release) == 1) return;
        ready();
        sysSemPost(sem_, 1);
    }

private:
    void ready() {
        if (state_.load(std::memory_order_acquire) == 2) return;
        int expected = 0;
        if (state_.compare_exchange_strong(expected, 1)) {
            sys_sem_attr_t attr = {};
            attr.attr_protocol = SYS_SEM_ATTR_PROTOCOL;
            attr.attr_pshared = SYS_SEM_ATTR_PSHARED;
            sysSemCreate(&sem_, &attr, 0, 0x7FFFFFFF);
            state_.store(2, std::memory_order_release);
            return;
        }
        while (state_.load(std::memory_order_acquire) != 2) sysThreadYield();
    }

    std::atomic<int> count_{0};
    std::atomic<int> state_{0};
    sys_sem_t sem_ = 0;
};

}

#else

#include <mutex>

namespace lib {
using LightMutex = std::mutex;
}

#endif
