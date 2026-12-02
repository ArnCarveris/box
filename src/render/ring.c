/**
 * @file render/ring.c
 * @brief Packet ring: the main thread fills packets in order, the consumer renders them in order.
 *
 * Packets are handed out by sequence number, so a packet goes from acquired to submitted to
 * taken to released. The consumer is the render thread, or the main thread inside submit.
 */

#include "render.h"
#include "../app/load.h"
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
#include <pthread.h>
#include <sys/qos.h>
#endif

/** State of the packet ring and its consumer */
struct box_render_ring_t {
    box_render_packet_t packets[BOX_RENDER_IN_FLIGHT_MAX]; /**< Packet storage */
    int32_t count;                  /**< Packets in use, at most BOX_RENDER_IN_FLIGHT_MAX */
    bool main_thread;               /**< The main thread renders in submit */
    RenderSettings settings;        /**< Settings to apply before the next acquire */
    bool dirty;                     /**< The settings changed since they were applied */
    box_render_backend_t backend;   /**< The backend */
    bool backend_set;               /**< The backend was replaced since the ring was created */
    bool backend_ready;             /**< The backend ran init and not yet fini */
    bool backend_failed;            /**< The init of the backend failed */
    bool running;                   /**< The render thread exists */
    ecs_os_thread_t thread;         /**< The render thread */
    ecs_os_mutex_t lock;            /**< Protects the sequence numbers and the flags below */
    ecs_os_cond_t can_write;        /**< Signalled when a packet is released */
    ecs_os_cond_t can_read;         /**< Signalled when a packet is submitted or on stop */
    int64_t base;                   /**< Sequence number of the first slot of the ring */
    int64_t acquired;               /**< Packets handed to the main thread */
    int64_t submitted;              /**< Packets handed to the consumer */
    int64_t taken;                  /**< Packets the consumer started on */
    int64_t released;               /**< Packets the consumer finished */
    int32_t stalls;                 /**< Acquires that waited for a free packet */
    bool stop;                      /**< The render thread exits once it took every packet */
    bool paused;                    /**< The render thread takes no packets */
    bool flushing;                  /**< A drain ignores the pause */
    int64_t flushes;                /**< Drains that asked the backend to flush */
    int64_t flushed;                /**< Flushes the render thread completed */
    bool vsync;                     /**< The last submitted packet presents with vsync */
    float refresh;                  /**< Refresh rate of the display of the last packet */
    double last_present;            /**< Time the last packet was presented, 0 for none */
    double planned;                 /**< Seconds 1 / box_app_fps of the last presented packet,
                                     *   0 without a cap */
    int32_t presented;              /**< Packets presented */
    double present_ms;              /**< Interval between the last two presented packets */
    int32_t presents_late;          /**< Present intervals over 1.1 frame intervals */
    int32_t presents_early;         /**< Present intervals under 0.9 frame intervals */
    int32_t device_losses;          /**< Backend restarts after the device was lost */
    int32_t generation;             /**< Generation of the backend state, which the acquire
                                     *   publishes in backend.generation for the extract */
    box_render_transition_table_t transitions; /**< Transition resolver of the consumer, not
                                     *   backend state */
    box_load_clock_t clock;         /**< Seconds the consumer rendered and waited on the GPU */
};

/** Read the clock the frame loop measures with.
 *
 * @return Seconds on the clock of ecs_os_get_time
 */
static double box_render_now(void)
{
    ecs_time_t t;
    ecs_os_get_time(&t);

    return (double)t.sec + (double)t.nanosec * 1e-9;
}

/** Get the packet of a sequence number.
 *
 * @param ring The ring
 * @param seq The sequence number
 * @return The packet
 */
static box_render_packet_t* box_render_ring_slot(
    box_render_ring_t *ring,
    int64_t seq)
{
    return &ring->packets[(seq - ring->base) % ring->count];
}

/** Count a presented packet and check its interval against the cap interval of the frame
 * before it.
 *
 * @param ring The ring
 * @param planned Seconds 1 / box_app_fps of the packet, the expected interval to the next, 0
 *        without a cap
 * @param shown Seconds when the packet was presented
 */
static void box_render_count_present(
    box_render_ring_t *ring,
    double planned,
    double shown)
{
    double expected = ring->planned;
    ecs_os_mutex_lock(ring->lock);
    if (ring->last_present > 0) {
        double interval = shown - ring->last_present;
        ring->present_ms = interval * 1000.0;
        if (expected > 0 && interval > expected * (1.0 + BOX_RENDER_PRESENT_TOLERANCE)) {
            ring->presents_late ++;
        } else if (expected > 0 && interval < expected * (1.0 - BOX_RENDER_PRESENT_TOLERANCE)) {
            ring->presents_early ++;
        }
    }

    ring->presented ++;
    ring->last_present = shown;
    ring->planned = planned;
    ecs_os_mutex_unlock(ring->lock);
}

/** Resolve the transitions of a packet, then hand it to the backend, which presents it, and
 * count the present.
 *
 * The transition records of a packet built for an older generation of the backend still apply,
 * as the transition table is not backend state and the extract does not send them again.
 *
 * @param ring The ring
 * @param p The packet
 * @param current Whether the packet was built for the current generation, else it is dropped
 */
static void box_render_consume(
    box_render_ring_t *ring,
    box_render_packet_t *p,
    bool current)
{
    box_render_transition_resolve(&ring->transitions, p);
    if (!current) {
        goto done;
    }

    if (ring->backend_ready && ring->backend.render) {
        ring->backend.render(ring->backend.ctx, p);
    }

    box_render_count_present(ring, p->fps > 0 ? 1.0 / (double)p->fps : 0, box_render_now());
done:
    return;
}

/** Run the init of the backend on the calling thread.
 *
 * @param ring The ring
 */
static void box_render_backend_start(
    box_render_ring_t *ring)
{
    if (ring->backend.init && ring->backend.init(ring->backend.ctx)) {
        ecs_err("render backend failed to initialize, packets are dropped");
        ring->backend_failed = true;
        goto done;
    }

    ring->backend_ready = true;
done:
    return;
}

/** Flush the backend and run its fini on the calling thread when its init ran.
 *
 * A stop after an init, whether it succeeded or failed, bumps the generation of the backend:
 * the next acquire publishes it, so its extract sends everything again, and packets built for
 * the previous generation are dropped instead of rendered.
 *
 * @param ring The ring
 */
static void box_render_backend_stop(
    box_render_ring_t *ring)
{
    if (ring->backend_ready && ring->backend.flush) {
        ring->backend.flush(ring->backend.ctx);
    }

    if (ring->backend_ready && ring->backend.fini) {
        ring->backend.fini(ring->backend.ctx);
    }

    if (ring->backend_ready || ring->backend_failed) {
        ecs_os_mutex_lock(ring->lock);
        ring->generation ++;
        ecs_os_mutex_unlock(ring->lock);
    }

    ring->backend_ready = false;
    ring->backend_failed = false;
}

/** Restart a backend that lost its device on the thread that renders, before its next packet,
 * as wgpu and Dawn applications do from the device lost callback: the stop bumps the
 * generation, so the extract sends the whole scene to the new device.
 *
 * A failed init drops the packets that follow, as a failed first init does.
 *
 * @param ring The ring
 */
static void box_render_backend_recover(
    box_render_ring_t *ring)
{
    if (!ring->backend_ready || !ring->backend.lost || !ring->backend.lost(ring->backend.ctx)) {
        goto done;
    }

    box_render_backend_stop(ring);
    box_render_backend_start(ring);
    ecs_os_mutex_lock(ring->lock);
    ring->device_losses += ring->backend_ready;
    ecs_os_mutex_unlock(ring->lock);
done:
    return;
}

/** Recover a lost backend and render a packet unless it was built for an older generation of
 * the backend, whose resources the backend no longer has.
 *
 * @param ring The ring
 * @param p The packet
 */
static void box_render_take(
    box_render_ring_t *ring,
    box_render_packet_t *p)
{
    bool current;
    box_render_backend_recover(ring);
    ecs_os_mutex_lock(ring->lock);
    current = p->generation == ring->generation;
    ecs_os_mutex_unlock(ring->lock);
    box_render_consume(ring, p, current);
}

/** Check whether the render thread may take a packet, called with the lock held.
 *
 * @param ring The ring
 * @return Whether a packet is submitted and the ring is not held
 */
static bool box_render_ring_readable(
    const box_render_ring_t *ring)
{
    bool held = ring->paused && !ring->stop && !ring->flushing;

    return ring->taken < ring->submitted && !held;
}

/** Render packets until the ring stops and every submitted packet is rendered, and flush the
 * backend when a drain waits for it after the last packet. On macOS the thread runs at the user
 * interactive QoS, as Apple recommends for threads that render frames.
 *
 * @param arg The ring
 * @return NULL
 */
static void* box_render_thread_main(
    void *arg)
{
    box_render_ring_t *ring = arg;
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    box_load_bind(&ring->clock);
    box_load_clock_enter(&ring->clock, BOX_LOAD_BUSY);
    box_render_backend_start(ring);
    box_load_clock_enter(&ring->clock, BOX_LOAD_IDLE);
    ecs_os_mutex_lock(ring->lock);
    while (true) {
        while (!box_render_ring_readable(ring) && !(ring->taken == ring->submitted &&
            (ring->stop || ring->flushed < ring->flushes)))
        {
            ecs_os_cond_wait(ring->can_read, ring->lock);
        }

        if (ring->taken == ring->submitted && ring->flushed < ring->flushes) {
            int64_t flush = ring->flushes;
            ecs_os_mutex_unlock(ring->lock);
            box_load_clock_enter(&ring->clock, BOX_LOAD_BUSY);
            if (ring->backend_ready && ring->backend.flush) {
                ring->backend.flush(ring->backend.ctx);
            }

            box_load_clock_enter(&ring->clock, BOX_LOAD_IDLE);
            ecs_os_mutex_lock(ring->lock);
            ring->flushed = flush;
            ecs_os_cond_broadcast(ring->can_write);
            continue;
        }

        if (ring->taken == ring->submitted) {
            break;
        }

        box_render_packet_t *p = box_render_ring_slot(ring, ring->taken ++);
        ecs_os_mutex_unlock(ring->lock);
        box_load_clock_enter(&ring->clock, BOX_LOAD_BUSY);
        box_render_take(ring, p);
        box_load_clock_enter(&ring->clock, BOX_LOAD_IDLE);
        ecs_os_mutex_lock(ring->lock);
        ring->released ++;
        ecs_os_cond_broadcast(ring->can_write);
    }

    ecs_os_mutex_unlock(ring->lock);
    box_render_backend_stop(ring);
    box_load_bind(NULL);

    return NULL;
}

/** Start the render thread when the packets go to one and it is not running.
 *
 * @param ring The ring
 */
static void box_render_ring_start(
    box_render_ring_t *ring)
{
    if (ring->main_thread || ring->running) {
        goto done;
    }

    ring->stop = false;
    ring->running = true;
    ring->thread = ecs_os_thread_new(box_render_thread_main, ring);
done:
    return;
}

/** Render every submitted packet, join the render thread and run the fini of the backend.
 *
 * @param ring The ring
 */
static void box_render_ring_stop(
    box_render_ring_t *ring)
{
    if (!ring->running) {
        box_render_backend_stop(ring);
        goto done;
    }

    ecs_os_mutex_lock(ring->lock);
    ring->stop = true;
    ecs_os_cond_broadcast(ring->can_read);
    ecs_os_mutex_unlock(ring->lock);
    ecs_os_thread_join(ring->thread);
    ring->running = false;
    ring->stop = false;
done:
    return;
}

/** Wait until every submitted packet is rendered and the backend flushed, also while the
 * ring is held.
 *
 * @param ring The ring
 */
static void box_render_ring_drain(
    box_render_ring_t *ring)
{
    if (!ring->running) {
        goto done;
    }

    ecs_os_mutex_lock(ring->lock);
    ring->flushing = true;
    int64_t flush = ++ ring->flushes;
    int32_t prev = box_load_wait();
    ecs_os_cond_broadcast(ring->can_read);
    while (ring->released < ring->submitted || ring->flushed < flush) {
        ecs_os_cond_wait(ring->can_write, ring->lock);
    }

    box_load_resume(prev);
    ring->flushing = false;
    ecs_os_mutex_unlock(ring->lock);
done:
    return;
}

/** Apply changed settings while no packet is acquired.
 *
 * A new packet count drains the ring and keeps the backend, and releases the storage of the
 * slots a lower count no longer uses; moving the rendering to or from the main thread also
 * restarts the backend on its new thread.
 *
 * @param ring The ring
 */
static void box_render_ring_apply(
    box_render_ring_t *ring)
{
    int32_t i, count = ring->settings.in_flight;
    bool main_thread = ring->settings.main_thread || !ecs_os_has_threading();
    if (count < 1) {
        count = 1;
    }

    if (count > BOX_RENDER_IN_FLIGHT_MAX) {
        count = BOX_RENDER_IN_FLIGHT_MAX;
    }

    if (main_thread != ring->main_thread) {
        box_render_ring_stop(ring);
    } else {
        box_render_ring_drain(ring);
    }

    for (i = count; i < ring->count; i ++) {
        box_render_packet_fini(&ring->packets[i]);
        box_render_packet_init(&ring->packets[i]);
    }

    ecs_os_mutex_lock(ring->lock);
    ring->base = ring->released;
    ring->count = count;
    ecs_os_mutex_unlock(ring->lock);
    ring->main_thread = main_thread;
    ring->dirty = false;
}

box_render_ring_t* box_render_ring_new(void)
{
    box_render_ring_t *result = ecs_os_calloc_t(box_render_ring_t);
    int32_t i;
    for (i = 0; i < BOX_RENDER_IN_FLIGHT_MAX; i ++) {
        box_render_packet_init(&result->packets[i]);
    }

    result->count = BOX_RENDER_IN_FLIGHT;
    result->generation = 1;
    box_render_transition_table_init(&result->transitions);
    box_load_clock_init(&result->clock);
    result->main_thread = !ecs_os_has_threading();
    result->lock = ecs_os_mutex_new();
    result->can_write = ecs_os_cond_new();
    result->can_read = ecs_os_cond_new();
    box_render_null_t *null = box_render_null_new();
    result->backend = box_render_null_backend(null);
    result->backend.free = box_render_null_free;
    result->backend.generation = result->generation;

    return result;
}

void box_render_ring_free(
    box_render_ring_t *ring)
{
    int32_t i;
    box_render_ring_stop(ring);
    if (ring->backend.free) {
        ring->backend.free(ring->backend.ctx);
    }

    for (i = 0; i < BOX_RENDER_IN_FLIGHT_MAX; i ++) {
        box_render_packet_fini(&ring->packets[i]);
    }

    box_render_transition_table_fini(&ring->transitions);
    box_load_clock_fini(&ring->clock);
    ecs_os_cond_free(ring->can_read);
    ecs_os_cond_free(ring->can_write);
    ecs_os_mutex_free(ring->lock);
    ecs_os_free(ring);
}

void box_render_ring_configure(
    box_render_ring_t *ring,
    const RenderSettings *settings)
{
    ring->settings = *settings;
    ring->dirty = true;
}

box_render_packet_t* box_render_ring_acquire(
    box_render_ring_t *ring)
{
    box_render_packet_t *result;
    if (ring->dirty) {
        box_render_ring_apply(ring);
    }

    box_render_ring_start(ring);
    ecs_os_mutex_lock(ring->lock);
    if (ring->acquired - ring->released >= ring->count) {
        int32_t prev = box_load_wait();
        ring->stalls ++;
        while (ring->acquired - ring->released >= ring->count) {
            ecs_os_cond_wait(ring->can_write, ring->lock);
        }

        box_load_resume(prev);
    }

    result = box_render_ring_slot(ring, ring->acquired ++);
    ring->backend.generation = ring->generation;
    ecs_os_mutex_unlock(ring->lock);
    box_render_packet_reset(result);
    result->generation = ring->backend.generation;

    return result;
}

box_render_packet_t* box_render_ring_current(
    box_render_ring_t *ring)
{
    box_render_packet_t *result = NULL;
    if (ring->acquired > ring->submitted) {
        result = box_render_ring_slot(ring, ring->submitted);
    }

    return result;
}

void box_render_ring_submit(
    box_render_ring_t *ring)
{
    box_render_packet_t *p = box_render_ring_current(ring);
    if (!p) {
        goto done;
    }

    ring->vsync = p->vsync;
    ring->refresh = p->refresh;
    if (!ring->main_thread) {
        box_render_ring_start(ring);
        ecs_os_mutex_lock(ring->lock);
        ring->submitted ++;
        ecs_os_cond_signal(ring->can_read);
        ecs_os_mutex_unlock(ring->lock);
        goto done;
    }

    box_load_bound_t prev = box_load_bind(&ring->clock);
    box_load_clock_enter(&ring->clock, BOX_LOAD_BUSY);
    if (!ring->backend_ready && !ring->backend_failed) {
        box_render_backend_start(ring);
    }

    ecs_os_mutex_lock(ring->lock);
    ring->submitted ++;
    ring->taken ++;
    ecs_os_mutex_unlock(ring->lock);
    box_render_take(ring, p);
    ecs_os_mutex_lock(ring->lock);
    ring->released ++;
    ecs_os_mutex_unlock(ring->lock);
    box_load_clock_enter(&ring->clock, BOX_LOAD_IDLE);
    box_load_restore(prev);
done:
    return;
}

void box_render_ring_set_backend(
    box_render_ring_t *ring,
    const box_render_backend_t *backend)
{
    box_render_ring_stop(ring);
    if (ring->backend.free) {
        ring->backend.free(ring->backend.ctx);
    }

    ecs_os_mutex_lock(ring->lock);
    ring->generation ++;
    ring->backend = *backend;
    ring->backend.generation = ring->generation;
    ecs_os_mutex_unlock(ring->lock);
    ring->backend_set = true;
}

const box_render_backend_t* box_render_ring_backend(
    const box_render_ring_t *ring)
{
    return &ring->backend;
}

bool box_render_ring_is_default(
    const box_render_ring_t *ring)
{
    return !ring->backend_set;
}

void box_render_ring_pause(
    box_render_ring_t *ring,
    bool paused)
{
    ecs_os_mutex_lock(ring->lock);
    ring->paused = paused;
    ecs_os_cond_broadcast(ring->can_read);
    ecs_os_mutex_unlock(ring->lock);
}

void box_render_ring_sync(
    box_render_ring_t *ring)
{
    box_render_ring_drain(ring);
    if (ring->main_thread && ring->backend_ready && ring->backend.flush) {
        ring->backend.flush(ring->backend.ctx);
    }
}

void box_render_ring_status(
    box_render_ring_t *ring,
    RenderStatus *status)
{
    ecs_os_mutex_lock(ring->lock);
    status->submitted = (int32_t)ring->submitted;
    status->rendered = (int32_t)ring->released;
    status->in_flight = (int32_t)(ring->acquired - ring->released);
    status->stalls = ring->stalls;
    status->threaded = !ring->main_thread;
    status->vsync = ring->vsync;
    status->refresh_rate = ring->refresh;
    status->presented = ring->presented;
    status->present_ms = ring->present_ms;
    status->presents_late = ring->presents_late;
    status->presents_early = ring->presents_early;
    status->device_losses = ring->device_losses;
    ecs_os_mutex_unlock(ring->lock);
}

void box_render_ring_load(
    box_render_ring_t *ring,
    double *busy,
    double *wait)
{
    box_load_clock_read(&ring->clock, busy, wait);
}

box_render_transition_table_t* box_render_ring_transitions(
    box_render_ring_t *ring)
{
    return &ring->transitions;
}
