/* Parallel execution with deterministic ordered emission, shared by the games' converters. */
#ifndef ZOHAR_ZGC_PARALLEL_H
#define ZOHAR_ZGC_PARALLEL_H

#include "zohar/zbase.h"

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace zgc {

/* Resolves the worker thread count from an option (0 means one per hardware thread, clamped to 1..64). */
inline unsigned worker_threads(unsigned requested) {
    unsigned threads = requested ? requested : std::thread::hardware_concurrency();
    return std::max(1u, std::min(threads, 64u));
}

/* Runs work(i) for every i below count on several threads, and emit(i) on the calling thread in the order of i. The
 * threads go on with later items while earlier ones are emitted, up to a few for each thread, so that only the results
 * of those are in memory at a time. So work(i) can run at the same time as emit(k) of a smaller k and must not touch
 * what that writes. The calling thread works too when the next item to emit is not ready. emit returns a ZError and
 * stops the run when it is not Z_OK: no emit comes after it, and all work has ended when this returns. */
template <typename Work, typename Emit>
int run_ordered(size_t count, unsigned threads, const std::function<bool()> &stop_requested, Work work, Emit emit) {
    threads = std::max(1u, threads);
    if (threads == 1 || count < 2) {
        for (size_t i = 0; i < count; i++) {
            if (stop_requested && stop_requested())
                return Z_ERROR_BUSY;
            work(i);
            if (const int result = emit(i); result != Z_OK)
                return result;
        }
        return Z_OK;
    }
    const size_t ahead = static_cast<size_t>(threads) * 4;
    std::mutex mutex;
    std::condition_variable room, ready;
    std::vector<char> done(count, 0);
    size_t next = 0, emitted = 0; /* the next item to work on, and the items emitted */
    bool stop = false;
    auto may_take = [&] { return next < count && next < emitted + ahead; };
    auto worker = [&] {
        std::unique_lock<std::mutex> lock(mutex);
        for (;;) {
            room.wait(lock, [&] { return stop || next >= count || may_take(); });
            if (stop || next >= count)
                return;
            const size_t i = next++;
            lock.unlock();
            work(i);
            lock.lock();
            done[i] = 1;
            if (i == emitted)
                ready.notify_one();
        }
    };
    std::vector<std::thread> pool;
    for (size_t t = 1; t < threads && t < count; t++)
        pool.emplace_back(worker);
    int result = Z_OK;
    std::unique_lock<std::mutex> lock(mutex);
    while (emitted < count && result == Z_OK) {
        if (done[emitted]) {
            const size_t i = emitted;
            lock.unlock();
            result = stop_requested && stop_requested() ? static_cast<int>(Z_ERROR_BUSY) : emit(i);
            lock.lock();
            emitted++;
            room.notify_all();
        } else if (may_take()) {
            const size_t i = next++;
            lock.unlock();
            work(i);
            lock.lock();
            done[i] = 1;
        } else {
            ready.wait(lock, [&] { return done[emitted] != 0; });
        }
    }
    stop = true;
    lock.unlock();
    room.notify_all();
    for (std::thread &t : pool)
        t.join();
    return result;
}

} // namespace zgc

#endif
