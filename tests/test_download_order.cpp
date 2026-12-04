#include "core/fs.h"
#include "store/downloads.h"
#include "content/ps3/ps3_license.h"
#include "test.h"

namespace {

using store::Job;
using store::JobState;

Job job(uint64_t id, JobState state) {
    Job j;
    j.id = id;
    j.item.url = "http://h/" + std::to_string(id) + ".pkg";
    j.item.title_id = "T" + std::to_string(id);
    j.state = state;
    return j;
}

std::string url(uint64_t id) { return "http://h/" + std::to_string(id) + ".pkg"; }

std::string order(const std::vector<Job>& jobs) {
    std::string out;
    for (const auto& j : jobs) out += std::to_string(j.id);
    return out;
}

}

TEST(download_moved_above_running_one_takes_over) {
    using namespace store;
    std::vector<Job> jobs{job(1, JobState::Downloading), job(2, JobState::Queued), job(3, JobState::Queued)};
    bool overtook = true;
    CHECK(move_job(jobs, url(3), -1, &overtook) && !overtook && order(jobs) == "132");
    CHECK(move_job(jobs, url(3), -1, &overtook) && overtook && order(jobs) == "312");
    CHECK(give_way(jobs, 3));
    CHECK(next_queued(jobs) == 3);
    CHECK(!move_job(jobs, url(3), -1, &overtook) && !overtook);
    CHECK(!move_job(jobs, url(1), -1));
    CHECK(!move_job(jobs, url(9), -1));
    CHECK(!move_job(jobs, url(2), 0));

    jobs[1].state = JobState::Queued;
    jobs[1].done = 12345;
    CHECK(next_queued(jobs) == 3);
    jobs[0].state = JobState::Downloading;
    CHECK(!give_way(jobs, 3));
    jobs[0].state = JobState::Done;
    CHECK(next_queued(jobs) == 1 && jobs[1].done == 12345);
}

TEST(download_moved_up_and_straight_back_keeps_running) {
    using namespace store;
    std::vector<Job> jobs{job(1, JobState::Downloading), job(2, JobState::Queued)};
    bool overtook = false;
    CHECK(move_job(jobs, url(2), -1, &overtook) && overtook && give_way(jobs, 2));
    CHECK(move_job(jobs, url(2), +1, &overtook) && !overtook && order(jobs) == "12");
    CHECK(!give_way(jobs, 2));
    CHECK(kGiveWayDelayMs >= 500);

    CHECK(move_job(jobs, url(2), -1, &overtook) && overtook);
    jobs[0].state = JobState::Paused;
    CHECK(!give_way(jobs, 2));
    jobs[0].state = JobState::Cancelled;
    CHECK(!give_way(jobs, 2));
    jobs[0].state = JobState::Queued;
    jobs[1].state = JobState::Done;
    CHECK(!give_way(jobs, 2));
    CHECK(!give_way(jobs, 0));
}

TEST(download_paused_moved_above_running_one_does_not_take_over) {
    using namespace store;
    std::vector<Job> jobs{job(1, JobState::Downloading), job(2, JobState::Failed), job(3, JobState::Paused)};
    bool overtook = true;
    CHECK(move_job(jobs, url(3), -1, &overtook) && !overtook && order(jobs) == "321");
    CHECK(!give_way(jobs, 3));
    CHECK(next_queued(jobs) == 0);
    std::vector<Job> two{job(5, JobState::Queued), job(6, JobState::Downloading)};
    CHECK(move_job(two, url(5), +1, &overtook) && !overtook && order(two) == "65");
}

TEST(download_licence_prepared_again_changes_nothing) {
    NEED_KEYS();
    using namespace store;
    using namespace store::license;
    const std::string root = test::temp_dir() + "/order-licence", home = root + "/home", raps = root + "/exdata";
    std::string act(0x1038, '\0');
    for (int i = 8; i < 16; ++i) act[i] = (char)(0x20 + i);
    lib::make_dirs(home + "/00000001/exdata");
    lib::write_file_atomic(home + "/00000001/exdata/act.dat", act);
    Item item;
    item.title_id = "NPUB31842";
    item.content_id = "UP4040-NPUB31842_00-99VIDAS000000000";
    item.rap = "00112233445566778899AABBCCDDEEFF";
    auto idps = [](Key& k) {
        for (int i = 0; i < 16; ++i) k[i] = (uint8_t)(0x40 + i);
        return true;
    };
    const std::string rap = raps + "/" + item.content_id + ".rap";
    const std::string rif = home + "/00000001/exdata/" + item.content_id + ".rif";
    const Result first = prepare_at(item, raps, home, idps);
    std::string rap1, rif1, rap2, rif2;
    CHECK(first.ok && lib::read_file(rap, rap1) && lib::read_file(rif, rif1));
    const Result again = prepare_at(item, raps, home, idps);
    CHECK(again.ok && lib::read_file(rap, rap2) && lib::read_file(rif, rif2));
    CHECK(rap1 == rap2 && rif1 == rif2);
    CHECK(again.message.find("existing RIF kept") != std::string::npos);
    CHECK(!Job().licence_ready);
}

TEST(download_missing_drive_is_said_when_shown) {
    using namespace store;
    Job waiting = job(1, JobState::Paused);
    waiting.message = kDriveMissing;
    const std::string said = job_message(waiting);
    CHECK(said != kDriveMissing && said.find("is not connected") != std::string::npos);
    Job paused = job(2, JobState::Paused);
    paused.message = "Paused.";
    CHECK(job_message(paused) == "Paused.");
    CHECK(job_message(job(3, JobState::Queued)).empty());
}

TEST(download_retry_only_after_network_failures) {
    using store::retryable_download_failure;
    lib::HttpResponse r;
    r.error = "Could not connect to 127.0.0.1:9.";
    CHECK(retryable_download_failure(r));
    r.error = "The download ended early.";
    CHECK(retryable_download_failure(r));
    r.error.clear();
    for (int s : {408, 429, 500, 502, 503, 504}) {
        r.status = s;
        CHECK(retryable_download_failure(r));
    }
    for (int s : {400, 401, 403, 404, 410, 416, 501}) {
        r.status = s;
        CHECK(!retryable_download_failure(r));
    }
    lib::HttpResponse full;
    full.error = "Not enough free space for this download.";
    full.insufficient_space = true;
    CHECK(!retryable_download_failure(full));
    lib::HttpResponse write;
    write.error = "Could not write the file (is the storage full?).";
    write.storage_failed = true;
    CHECK(!retryable_download_failure(write));
    lib::HttpResponse stopped;
    stopped.error = "Cancelled.";
    CHECK(!retryable_download_failure(stopped));
    lib::HttpResponse cut;
    cut.error = "The connection closed early.";
    const uint64_t top = ~0ull;
    CHECK(store::retry_delay_ms(1, cut, 0, 40000) == 40000 && store::retry_delay_ms(1, cut, 0, 40001) == 0);
    CHECK(store::retry_delay_ms(4, cut, 0, 300000) == 300000);
    CHECK(store::retry_delay_ms(4, cut, 0, top) <= 300000);
    CHECK(store::retry_delay_ms(5, cut, 0, 0) == -1);
    lib::HttpResponse busy;
    busy.status = 503;
    busy.retry_after = "7";
    CHECK(store::retry_delay_ms(2, busy, 0, 0) == 7000);
    busy.retry_after = "999999";
    CHECK(store::retry_delay_ms(1, busy, 0, 0) == -1);
}

TEST(download_waiting_for_its_retry_is_passed_over) {
    using namespace store;
    std::vector<Job> jobs{job(1, JobState::Queued), job(2, JobState::Queued)};
    jobs[0].retry_at_ms = 5000;
    CHECK(next_queued(jobs) == 2);
    jobs[1].state = JobState::Downloading;
    CHECK(!give_way(jobs, 1));
    jobs[0].retry_at_ms = 0;
    CHECK(give_way(jobs, 1));
}
