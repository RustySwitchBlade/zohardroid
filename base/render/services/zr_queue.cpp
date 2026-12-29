#include "zr_queue.h"

#include "zohar/zp.h"
#include "zohar/zrt.h"

#include "zp_perf_hint.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace zr_queue {
namespace {

/* The calls lie one after another in chunks. A chunk ends with a call without run, which names the next one. */
struct alignas(kAlign) Header {
    void (*run)(void *memory);
    size_t bytes; /* of what follows the header, aligned */
};
struct Chunk {
    uint8_t *memory = nullptr;
    size_t size = 0;
};
constexpr size_t kChunk = 256 * 1024;
constexpr size_t kEnd = aligned(sizeof(Header)) + aligned(sizeof(Chunk));
constexpr uint32_t kWorthACall = 48; /* the weight of the calls that a sleeping thread is woken for */

thread_local bool t_queue_thread = false, t_never_waits = false, t_directly = false;
std::atomic<bool> g_on{false};

class Queue {
  public:
    void *open(size_t bytes, void (*run)(void *)) {
        const size_t need = aligned(sizeof(Header)) + aligned(bytes);
        if (!write_.memory || used_ + need + kEnd > write_.size) {
            Chunk next = take_chunk(need + kEnd);
            if (write_.memory) {
                Header *end = reinterpret_cast<Header *>(write_.memory + used_);
                *end = {nullptr, 0};
                *reinterpret_cast<Chunk *>(write_.memory + used_ + aligned(sizeof(Header))) = next;
            } else {
                read_ = next;
            }
            write_ = next;
            used_ = 0;
        }
        Header *h = reinterpret_cast<Header *>(write_.memory + used_);
        *h = {run, aligned(bytes)};
        used_ += need;
        return reinterpret_cast<uint8_t *>(h) + aligned(sizeof(Header));
    }

    void close(uint32_t weight) {
        added_.store(added_.load(std::memory_order_relaxed) + 1, std::memory_order_seq_cst);
        if (!asleep_.load(std::memory_order_seq_cst)) {
            weight_ = 0;
            return;
        }
        weight_ += weight;
        if (weight_ >= kWorthACall && !called_.load(std::memory_order_relaxed))
            wake();
    }

    void finish() {
        wait_for(calls_, added_.load(std::memory_order_seq_cst));
    }

    void handed_over() {
        const uint64_t before = frames_added_++;
        wake();
        wait_for(frames_, before);
    }

    void start() {
        stop_ = false;
        thread_ = std::thread([this] { run(); });
        g_on.store(true, std::memory_order_seq_cst);
    }

    void stop() {
        finish();
        g_on.store(false, std::memory_order_seq_cst);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        wake_.notify_one();
        thread_.join();
    }

    /* On the queue's thread, after a frame's hand-over. */
    void frame_done() {
        const uint64_t now = zp_time_ns();
        worked_ += now - work_from_;
        zp_perf_hint_beside(worked_ - std::min(worked_, waited_));
        worked_ = waited_ = 0;
        work_from_ = now;
        count(frames_);
    }

    void waited(uint64_t ns) {
        waited_ += ns;
    }

  private:
    /* How many calls, or handed over frames, are done, and the least number that somebody waits for. */
    struct Count {
        std::atomic<uint64_t> done{0}, goal{UINT64_MAX};
    };

    /* The thread looks at the calls again before it sleeps, or wakes up. */
    void wake() {
        weight_ = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            called_.store(true, std::memory_order_relaxed);
        }
        wake_.notify_one();
    }

    void wait_for(Count &c, uint64_t least) {
        if (c.done.load(std::memory_order_acquire) >= least)
            return;
        ZpPerfWait wait;
        std::unique_lock<std::mutex> lock(mutex_);
        called_.store(true, std::memory_order_relaxed);
        wake_.notify_one();
        for (;;) {
            if (least < c.goal.load(std::memory_order_relaxed))
                c.goal.store(least, std::memory_order_seq_cst);
            if (c.done.load(std::memory_order_seq_cst) >= least)
                break;
            reached_.wait(lock);
        }
        /* Whoever else waits says so again. */
        c.goal.store(UINT64_MAX, std::memory_order_seq_cst);
        lock.unlock();
        reached_.notify_all();
    }

    void count(Count &c) {
        const uint64_t done = c.done.fetch_add(1, std::memory_order_seq_cst) + 1;
        if (done < c.goal.load(std::memory_order_seq_cst))
            return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            c.goal.store(UINT64_MAX, std::memory_order_seq_cst);
        }
        reached_.notify_all();
    }

    Chunk take_chunk(size_t least) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (size_t i = 0; i < free_.size(); i++) {
                if (free_[i].size < least)
                    continue;
                Chunk c = free_[i];
                free_.erase(free_.begin() + static_cast<std::ptrdiff_t>(i));
                return c;
            }
        }
        Chunk c;
        c.size = std::max(kChunk, aligned(least));
        c.memory = static_cast<uint8_t *>(::operator new(c.size, std::align_val_t(kAlign)));
        return c;
    }

    void give_back(Chunk c) {
        if (c.size == kChunk) {
            std::lock_guard<std::mutex> lock(mutex_);
            free_.push_back(c);
            return;
        }
        ::operator delete(c.memory, std::align_val_t(kAlign));
    }

    void run_next() {
        Header *h = reinterpret_cast<Header *>(read_.memory + read_at_);
        if (!h->run) {
            const Chunk next = *reinterpret_cast<Chunk *>(read_.memory + read_at_ + aligned(sizeof(Header)));
            give_back(read_);
            read_ = next;
            read_at_ = 0;
            h = reinterpret_cast<Header *>(read_.memory);
        }
        h->run(reinterpret_cast<uint8_t *>(h) + aligned(sizeof(Header)));
        read_at_ += aligned(sizeof(Header)) + h->bytes;
    }

    bool left() const {
        return calls_.done.load(std::memory_order_relaxed) != added_.load(std::memory_order_acquire);
    }

    void run() {
        t_queue_thread = true;
        zp_thread_set_name("drawing");
        zp_perf_hint_thread(ZP_PERF_GAME);
        zrt_float_mode_enter();
        zrt_float_trap_enter();
        work_from_ = zp_time_ns();
        for (;;) {
            while (left()) {
                run_next();
                count(calls_);
            }
            worked_ += zp_time_ns() - work_from_;
            std::unique_lock<std::mutex> lock(mutex_);
            asleep_.store(true, std::memory_order_seq_cst);
            wake_.wait(lock, [&] { return called_.load(std::memory_order_relaxed) || stop_; });
            asleep_.store(false, std::memory_order_seq_cst);
            called_.store(false, std::memory_order_relaxed);
            if (stop_ && !left())
                return;
            lock.unlock();
            work_from_ = zp_time_ns();
        }
    }

    /* Of the threads that queue. */
    Chunk write_;
    size_t used_ = 0;
    uint32_t weight_ = 0;
    uint64_t frames_added_ = 0;
    /* Of the queue's thread. */
    Chunk read_;
    size_t read_at_ = 0;
    uint64_t worked_ = 0, waited_ = 0, work_from_ = 0; /* ns, for the present picture (zp_perf_hint_beside) */

    std::atomic<uint64_t> added_{0};
    Count calls_, frames_;
    std::atomic<bool> asleep_{false}, called_{false};
    std::mutex mutex_;
    std::condition_variable wake_, reached_;
    bool stop_ = false;
    std::vector<Chunk> free_;
    std::thread thread_;
};

/* One for each session, never destroyed: a game's threads are left where they stand when a session ends, and what they
 * may have begun to queue then is nothing that the next session carries out. */
std::atomic<Queue *> g_queue{nullptr};
Queue &queue() {
    return *g_queue.load(std::memory_order_acquire);
}

uint64_t g_scene_logic = 0; /* of the queue's thread */

} // namespace

bool takes() {
    return g_on.load(std::memory_order_relaxed) && !t_queue_thread && !t_directly && zrt_coop_current() >= 0;
}

Directly::Directly() : before_(t_directly) {
    t_directly = true;
}
Directly::~Directly() {
    t_directly = before_;
}

bool on_thread() {
    return t_queue_thread;
}

void *open(size_t bytes, void (*run)(void *)) {
    return queue().open(bytes, run);
}

void close(uint32_t weight) {
    queue().close(weight);
}

void finish() {
    if (g_on.load(std::memory_order_acquire) && !t_queue_thread && !t_never_waits)
        queue().finish();
}

void never_waits() {
    t_never_waits = true;
}

void waited(uint64_t ns) {
    queue().waited(ns);
}

void handed_over() {
    queue().handed_over();
}

void frame_done() {
    queue().frame_done();
}

void start() {
    if (g_on.load(std::memory_order_acquire))
        return;
    g_queue.store(new Queue, std::memory_order_release);
    queue().start();
}

void stop() {
    if (g_on.load(std::memory_order_acquire))
        queue().stop();
}

uint64_t scene_logic() {
    return g_scene_logic;
}

void set_scene_logic(uint64_t logic) {
    g_scene_logic = logic;
}

} // namespace zr_queue
