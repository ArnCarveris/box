/**
 * @file render/gpu_exit.c
 * @brief Waiting for the GPU when the process exits, see box_gpu_exit_add.
 *
 * A process that exits with queued GPU work, such as a test whose assertion failed between two
 * frames, can leave a thread in the driver and never finish exiting; at exit each listed device
 * gets a bounded wait for its submitted work first.
 *
 * Only exit runs the wait: an abort runs on the thread that aborted, which may hold its locks.
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Backends the exit waits for, at most */
#define BOX_GPU_EXIT_MAX (16)

/** The listed backends, NULL for a free slot */
static box_gpu_t *box_gpu_exit_list[BOX_GPU_EXIT_MAX];

/** Whether the submitted work of the device of each slot finished, set by the callback; static,
 * as a callback may come after a wait that gave up */
static bool box_gpu_exit_done[BOX_GPU_EXIT_MAX];

/** Guards the list, made with the first listing */
static ecs_os_mutex_t box_gpu_exit_lock;

/** Whether the wait is registered with atexit */
static bool box_gpu_exit_hooked;

/** Run the wait at exit.
 */
static void box_gpu_exit_atexit(void)
{
    box_gpu_exit_wait();
}

void box_gpu_exit_add(
    box_gpu_t *gpu)
{
    int32_t i, free = -1;
    bool listed = false;

    if (!box_gpu_exit_lock) {
        box_gpu_exit_lock = ecs_os_mutex_new();
    }

    ecs_os_mutex_lock(box_gpu_exit_lock);

    for (i = 0; i < BOX_GPU_EXIT_MAX; i ++) {
        listed |= box_gpu_exit_list[i] == gpu;

        if (!box_gpu_exit_list[i] && free < 0) {
            free = i;
        }
    }

    if (!listed && free >= 0) {
        box_gpu_exit_list[free] = gpu;
    }

    if (!box_gpu_exit_hooked) {
        box_gpu_exit_hooked = true;
        atexit(box_gpu_exit_atexit);
    }

    ecs_os_mutex_unlock(box_gpu_exit_lock);
}

void box_gpu_exit_remove(
    box_gpu_t *gpu)
{
    int32_t i;

    if (!box_gpu_exit_lock) {
        goto done;
    }

    ecs_os_mutex_lock(box_gpu_exit_lock);

    for (i = 0; i < BOX_GPU_EXIT_MAX; i ++) {
        if (box_gpu_exit_list[i] == gpu) {
            box_gpu_exit_list[i] = NULL;
        }
    }

    ecs_os_mutex_unlock(box_gpu_exit_lock);
done:
    return;
}

#ifndef __EMSCRIPTEN__

/** Note that the submitted work of a device finished or failed.
 *
 * @param status Outcome
 * @param message Error text
 * @param userdata1 The done flag of its slot
 * @param userdata2 Unused
 */
static void box_gpu_exit_on_done(
    WGPUQueueWorkDoneStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)status;
    (void)message;
    (void)userdata2;
    *(bool*)userdata1 = true;
}

/** Wait for the submitted work of the device of a slot, at most BOX_GPU_EXIT_WAIT_SECONDS.
 *
 * @param gpu The backend
 * @param slot Its slot
 */
static void box_gpu_exit_device(
    box_gpu_t *gpu,
    int32_t slot)
{
    ecs_time_t start = {0};

    box_gpu_exit_done[slot] = false;
    wgpuQueueOnSubmittedWorkDone(gpu->queue, (WGPUQueueWorkDoneCallbackInfo){
        .mode = WGPUCallbackMode_AllowSpontaneous,
        .callback = box_gpu_exit_on_done,
        .userdata1 = &box_gpu_exit_done[slot]
    });
    ecs_time_measure(&start);

    while (!box_gpu_exit_done[slot]) {
        wgpuDevicePoll(gpu->device, false, NULL);

        if (box_gpu_exit_done[slot]) {
            break;
        }

        ecs_time_t now = start;

        if (ecs_time_measure(&now) > BOX_GPU_EXIT_WAIT_SECONDS) {
            break;
        }

        ecs_os_sleep(0, 1000000);
    }
}

#endif

int32_t box_gpu_exit_wait(void)
{
    int32_t i, result = 0;

    if (!box_gpu_exit_lock) {
        goto done;
    }

    ecs_os_mutex_lock(box_gpu_exit_lock);

    for (i = 0; i < BOX_GPU_EXIT_MAX; i ++) {
        box_gpu_t *gpu = box_gpu_exit_list[i];
        box_gpu_exit_list[i] = NULL;

        if (!gpu || gpu->lost || !gpu->device || !gpu->queue) {
            continue;
        }

#ifndef __EMSCRIPTEN__
        box_gpu_exit_device(gpu, i);
#endif
        result ++;
    }

    ecs_os_mutex_unlock(box_gpu_exit_lock);
done:
    return result;
}

#endif
