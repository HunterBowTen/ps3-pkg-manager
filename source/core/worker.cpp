#include "core/worker.h"

#include <pthread.h>

#include <deque>
#include <map>
#include <vector>

#include "pal/services.h"
#include "core/redraw.h"

namespace lib {

namespace {

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_wake = PTHREAD_COND_INITIALIZER;
std::map<int, std::deque<std::function<void()>>, std::greater<int>> g_jobs;
std::vector<std::function<void()>> g_done;
std::vector<pthread_t> g_threads;
bool g_stopping = false;
int g_running = 0;

void background_priority() {
    if (pal::installed()) pal::threads().set_background_priority();
}

void* worker_main(void*) {
    background_priority();
    for (;;) {
        pthread_mutex_lock(&g_lock);
        while (!g_stopping && g_jobs.empty()) pthread_cond_wait(&g_wake, &g_lock);
        if (g_stopping) {
            pthread_mutex_unlock(&g_lock);
            return nullptr;
        }
        auto queue = g_jobs.begin();
        std::function<void()> job = std::move(queue->second.front());
        queue->second.pop_front();
        if (queue->second.empty()) g_jobs.erase(queue);
        ++g_running;
        pthread_mutex_unlock(&g_lock);

        job();

        pthread_mutex_lock(&g_lock);
        --g_running;
        pthread_mutex_unlock(&g_lock);
        lib::request_redraw();
    }
}

}

bool start_thread(std::function<void()> fn, pthread_t* joinable) {
    auto* job = new std::function<void()>(std::move(fn));
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    pthread_t thread;
    const int rc = pthread_create(&thread, &attr, [](void* context) -> void* {
        std::unique_ptr<std::function<void()>> run(static_cast<std::function<void()>*>(context));
        background_priority();
        (*run)();
        return nullptr;
    }, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        delete job;
        return false;
    }
    if (joinable) *joinable = thread;
    else pthread_detach(thread);
    return true;
}

struct ThreadTeam::State {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
    pthread_cond_t done = PTHREAD_COND_INITIALIZER;
    int count = 0;
    std::vector<pthread_t> threads;
    const std::function<void()>* job = nullptr;
    uint64_t round = 0;
    int remaining = 0;
    bool quit = false;
};

ThreadTeam::ThreadTeam(int count) : s_(new State) { s_->count = count; }

ThreadTeam::~ThreadTeam() {
    pthread_mutex_lock(&s_->lock);
    s_->quit = true;
    pthread_cond_broadcast(&s_->wake);
    pthread_mutex_unlock(&s_->lock);
    for (pthread_t t : s_->threads) pthread_join(t, nullptr);
    pthread_cond_destroy(&s_->wake);
    pthread_cond_destroy(&s_->done);
    pthread_mutex_destroy(&s_->lock);
    delete s_;
}

int ThreadTeam::run(const std::function<void()>& fn) {
    const int n = start(fn);
    if (n > 0) wait();
    return n;
}

int ThreadTeam::start(const std::function<void()>& fn) {
    State* s = s_;
    if (s->threads.empty()) {
        for (int i = 0; i < s->count; ++i) {
            pthread_t thread;
            const bool started = start_thread(
                [s] {
                    uint64_t seen = 0;
                    pthread_mutex_lock(&s->lock);
                    for (;;) {
                        while (!s->quit && s->round == seen) pthread_cond_wait(&s->wake, &s->lock);
                        if (s->quit) break;
                        seen = s->round;
                        const std::function<void()>* job = s->job;
                        pthread_mutex_unlock(&s->lock);
                        (*job)();
                        pthread_mutex_lock(&s->lock);
                        if (--s->remaining == 0) pthread_cond_signal(&s->done);
                    }
                    pthread_mutex_unlock(&s->lock);
                },
                &thread);
            if (started) s->threads.push_back(thread);
        }
    }
    const int n = (int)s->threads.size();
    if (n == 0) return 0;
    pthread_mutex_lock(&s->lock);
    s->job = &fn;
    s->remaining = n;
    ++s->round;
    pthread_cond_broadcast(&s->wake);
    pthread_mutex_unlock(&s->lock);
    return n;
}

void ThreadTeam::wait() {
    State* s = s_;
    pthread_mutex_lock(&s->lock);
    while (s->remaining > 0) pthread_cond_wait(&s->done, &s->lock);
    s->job = nullptr;
    pthread_mutex_unlock(&s->lock);
}

void workers_start(int count) {
    pthread_mutex_lock(&g_lock);
    g_stopping = false;
    pthread_mutex_unlock(&g_lock);
    for (int i = 0; i < count; ++i) {
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 1024 * 1024);
        if (pthread_create(&thread, &attr, worker_main, nullptr) == 0) g_threads.push_back(thread);
        pthread_attr_destroy(&attr);
    }
}

void workers_stop() {
    pthread_mutex_lock(&g_lock);
    g_stopping = true;
    g_jobs.clear();
    pthread_cond_broadcast(&g_wake);
    pthread_mutex_unlock(&g_lock);
    for (pthread_t t : g_threads) pthread_join(t, nullptr);
    g_threads.clear();
}

void run_async(std::function<void()> job, int priority) {
    pthread_mutex_lock(&g_lock);
    g_jobs[priority].push_back(std::move(job));
    pthread_cond_signal(&g_wake);
    pthread_mutex_unlock(&g_lock);
}

void post(std::function<void()> fn) {
    pthread_mutex_lock(&g_lock);
    g_done.push_back(std::move(fn));
    pthread_mutex_unlock(&g_lock);
    lib::request_redraw();
}

bool run_completions() {
    std::vector<std::function<void()>> ready;
    pthread_mutex_lock(&g_lock);
    ready.swap(g_done);
    pthread_mutex_unlock(&g_lock);
    for (auto& fn : ready) fn();
    return !ready.empty();
}

int jobs_in_flight() {
    pthread_mutex_lock(&g_lock);
    int n = g_running;
    for (const auto& entry : g_jobs) n += (int)entry.second.size();
    pthread_mutex_unlock(&g_lock);
    return n;
}

}
