/* A thread that carries out the drawing calls of a game, in their order, while the game goes on.
 *
 * The game's threads take turns: what draws a picture (the vertex stage and all that turns draws into the frame's
 * commands) held up the logic of the next one, one after the other on one core. With the queue on
 * (zr_context_set_draw_thread) a drawing call of a game's thread copies what it was given and returns, and the queue's
 * own thread makes the same call a little later. That thread is the only one then that touches the frames, the scenes
 * and what the renderer keeps from picture to picture, and it sees the calls the game made in the order it made them:
 * the picture is the same.
 *
 * So a function that a game calls does one of these first:
 *   - it is queued (takes, add), when it returns nothing;
 *   - it waits for the calls before it (finish), when its answer depends on them;
 *   - it answers from what never changes while a frame is built.
 *
 * Only the cooperative threads (zrt.h) queue. They run one at a time, so one call is queued at a time. */
#ifndef ZOHAR_ZR_QUEUE_H
#define ZOHAR_ZR_QUEUE_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <new>
#include <type_traits>

namespace zr_queue {

/* What a queued call reads beside its values: copied when it is queued. data may be null, and is null again then. */
struct Part {
    const void *data;
    size_t bytes;
};
constexpr size_t kMostParts = 6;
constexpr size_t kAlign = 16;
constexpr size_t aligned(size_t bytes) {
    return (bytes + kAlign - 1) & ~(kAlign - 1);
}

/* Whether the queue is on and the calling thread's drawing calls go into it. */
bool takes();
/* While one of these lives, the calling thread's drawing calls are carried out at once though the queue is on: for work
 * of the renderer's own on a game's thread, after finish. */
class Directly {
  public:
    Directly();
    ~Directly();
    Directly(const Directly &) = delete;
    Directly &operator=(const Directly &) = delete;

  private:
    bool before_;
};
/* Whether the calling thread is the queue's. */
bool on_thread();

/* Room for the next call, which run carries out: the caller fills the bytes, then calls close. weight says how much
 * work it is; a sleeping queue is woken when enough has come together. */
void *open(size_t bytes, void (*run)(void *memory));
void close(uint32_t weight);

/* Queues call(parts), with parts[i] the copy of the i-th part. */
template <typename F> void add(const F &call, std::initializer_list<Part> parts = {}, uint32_t weight = 1) {
    static_assert(std::is_trivially_copyable_v<F> && alignof(F) <= kAlign);
    struct Call {
        F call;
        const void *parts[kMostParts];
    };
    size_t bytes = aligned(sizeof(Call));
    for (const Part &p : parts)
        bytes += p.data ? aligned(p.bytes) : 0;
    uint8_t *memory = static_cast<uint8_t *>(open(bytes, [](void *m) {
        const Call *c = static_cast<const Call *>(m);
        c->call(c->parts);
    }));
    Call *c = new (memory) Call{call, {}};
    size_t at = aligned(sizeof(Call)), i = 0;
    for (const Part &p : parts) {
        if (p.data) {
            if (p.bytes)
                std::memcpy(memory + at, p.data, p.bytes);
            c->parts[i] = memory + at;
            at += aligned(p.bytes);
        }
        i++;
    }
    close(weight);
}

/* Waits until every call queued so far was carried out. Returns at once with the queue off, and on a thread that the
 * calls themselves wait for: the queue's own, and the render thread (never_waits). */
void finish();
/* The calling thread, the render thread, is one that queued calls wait for. */
void never_waits();

/* After the call that hands a frame over was queued: waits for the hand-over before it, so that the game is never more
 * than one picture ahead of the queue. */
void handed_over();

/* On the queue's thread, after it handed a frame over. */
void frame_done();
/* On the queue's thread: it waited this long for the render thread, which is no work of its own. */
void waited(uint64_t ns);

/* Starts and ends the thread. Not from a cooperative thread. */
void start();
void stop();

/* The logic frames counted (zrt_clock_frame_count) when the first scene call of the frame now drawn was queued. */
uint64_t scene_logic();
void set_scene_logic(uint64_t logic);

} // namespace zr_queue

#endif
