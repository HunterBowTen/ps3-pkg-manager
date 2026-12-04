#pragma once
#include <pthread.h>

#include <atomic>
#include <functional>
#include <memory>

namespace lib {

using CancelToken = std::shared_ptr<std::atomic<bool>>;
inline CancelToken make_token() { return std::make_shared<std::atomic<bool>>(false); }

void workers_start(int count);
void workers_stop();

bool start_thread(std::function<void()> fn, pthread_t* joinable = nullptr);

class ThreadTeam {
public:
    explicit ThreadTeam(int count);
    ~ThreadTeam();
    ThreadTeam(const ThreadTeam&) = delete;
    ThreadTeam& operator=(const ThreadTeam&) = delete;

    int run(const std::function<void()>& fn);
    int start(const std::function<void()>& fn);
    void wait();

private:
    struct State;
    State* s_;
};

void run_async(std::function<void()> job, int priority = 1);
void post(std::function<void()> fn);
bool run_completions();
int jobs_in_flight();

template <typename T>
void async(CancelToken token, std::function<T()> work, std::function<void(T&)> done, int priority = 1) {
    run_async(
        [token, work = std::move(work), done = std::move(done)]() mutable {
            if (token && *token) return;
            auto result = std::make_shared<T>(work());
            post([token, result, done = std::move(done)]() {
                if (!token || !*token) done(*result);
            });
        },
        priority);
}

}
