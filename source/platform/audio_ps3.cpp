#include <pthread.h>
#include <unistd.h>

#include <atomic>

#include <audio/audio.h>
#include <sys/event_queue.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>

#include "core/log.h"
#include "pal/services.h"

namespace platform {

namespace {

class Ps3Audio : public pal::AudioOut {
public:
    bool start(Render render) override {
        if (open_) return true;
        render_ = render;
        const s32 module = sysModuleLoad(SYSMODULE_AUDIO);
        if (module != 0) LOG("audio: loading the audio module: 0x%08x", (unsigned)module);
        s32 r = audioInit();
        if (r != 0) {
            LOG("audio: audioInit 0x%08x", (unsigned)r);
            return false;
        }
        audioPortParam param{};
        param.numChannels = AUDIO_PORT_2CH;
        param.numBlocks = AUDIO_BLOCK_8;
        param.attrib = 0;
        param.level = 1.0f;
        if ((r = audioPortOpen(&param, &port_)) != 0) {
            LOG("audio: audioPortOpen 0x%08x", (unsigned)r);
            audioQuit();
            return false;
        }
        audioGetPortConfig(port_, &config_);
        if ((r = audioCreateNotifyEventQueue(&queue_, &key_)) != 0 || (r = audioSetNotifyEventQueue(key_)) != 0) {
            LOG("audio: event queue 0x%08x", (unsigned)r);
            audioPortClose(port_);
            audioQuit();
            return false;
        }
        sysEventQueueDrain(queue_);
        float* data = (float*)(uintptr_t)config_.audioDataStart;
        for (u64 i = 0; i < config_.numBlocks * 2 * AUDIO_BLOCK_SAMPLES; ++i) data[i] = 0;
        audioPortStart(port_);
        open_ = true;
        sys_ppu_thread_t self;
        s32 priority = 1000;
        if (sysThreadGetId(&self) == 0) sysThreadGetPriority(self, &priority);
        priority_ = priority > 1 ? priority - 1 : priority;
        running_ = true;
        exited_ = false;
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 64 * 1024);
        const bool started = pthread_create(&thread, &attr, &Ps3Audio::main, this) == 0;
        pthread_attr_destroy(&attr);
        if (!started) {
            LOG("audio: no thread");
            running_ = false;
            close();
            return false;
        }
        pthread_detach(thread);
        LOG("audio: port %u, %u blocks, thread priority %d", (unsigned)port_, (unsigned)config_.numBlocks, (int)priority_);
        return true;
    }

    void stop() override {
        if (!open_) return;
        running_ = false;
        for (int waited = 0; !exited_ && waited < 200; waited += 2) usleep(2000);
        if (!exited_) LOG("audio: the thread did not stop");
        close();
    }

private:
    static void* main(void* self) {
        static_cast<Ps3Audio*>(self)->run();
        return nullptr;
    }

    void run() {
        sys_ppu_thread_t self;
        if (sysThreadGetId(&self) == 0) sysThreadSetPriority(self, priority_);
        float* data = (float*)(uintptr_t)config_.audioDataStart;
        const u32 blocks = (u32)config_.numBlocks;
        while (running_) {
            sys_event_t event;
            if (sysEventQueueReceive(queue_, &event, 20 * 1000) != 0) continue;
            const u64 playing = *(volatile u64*)(uintptr_t)config_.readIndex;
            const u32 next = (u32)((playing + 1) % blocks);
            render_(data + (size_t)next * 2 * AUDIO_BLOCK_SAMPLES, AUDIO_BLOCK_SAMPLES);
        }
        exited_ = true;
    }

    void close() {
        audioPortStop(port_);
        audioRemoveNotifyEventQueue(key_);
        audioPortClose(port_);
        sysEventQueueDestroy(queue_, 0);
        audioQuit();
        open_ = false;
    }

    Render render_ = nullptr;
    bool open_ = false;
    u32 port_ = 0;
    audioPortConfig config_{};
    sys_event_queue_t queue_ = 0;
    sys_ipc_key_t key_ = 0;
    s32 priority_ = 0;
    std::atomic<bool> running_{false}, exited_{true};
};

Ps3Audio g_audio;

}

pal::AudioOut& ps3_audio() { return g_audio; }

}
