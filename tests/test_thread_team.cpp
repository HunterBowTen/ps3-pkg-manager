#include <pthread.h>

#include <atomic>
#include <mutex>
#include <set>

#include "core/worker.h"
#include "pal/services.h"
#include "test.h"

TEST(thread_team_runs_rounds_on_the_same_threads) {
    std::mutex lock;
    std::set<pthread_t> seen;
    std::atomic<int> calls{0};
    {
        lib::ThreadTeam team(3);
        for (int round = 0; round < 500; ++round) {
            std::atomic<int> in_round{0};
            const std::function<void()> fn = [&] {
                ++in_round;
                ++calls;
                std::lock_guard<std::mutex> l(lock);
                seen.insert(pthread_self());
            };
            CHECK(team.run(fn) == 3);
            CHECK(in_round == 3);
        }
    }
    CHECK(calls == 1500);
    CHECK(seen.size() == 3);
}

TEST(thread_team_shares_work_between_its_threads) {
    lib::ThreadTeam team(2);
    std::atomic<size_t> next{0};
    std::atomic<int> sum{0};
    const std::function<void()> fn = [&] {
        for (size_t i; (i = next++) < 100;) sum += (int)i;
    };
    CHECK(team.run(fn) == 2);
    CHECK(sum == 4950);
}

TEST(thread_team_start_returns_while_the_round_runs) {
    lib::ThreadTeam team(2);
    std::atomic<bool> release{false};
    std::atomic<int> finished{0};
    const std::function<void()> fn = [&] {
        while (!release) pal::clock().sleep_ms(1);
        ++finished;
    };
    for (int round = 0; round < 3; ++round) {
        release = false;
        CHECK(team.start(fn) == 2);
        pal::clock().sleep_ms(5);
        CHECK(finished == round * 2);
        release = true;
        team.wait();
        CHECK(finished == (round + 1) * 2);
    }
}
