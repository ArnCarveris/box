/**
 * @file fps/commands.c
 * @brief The fps, load, gpu_stats and frames commands: the fps, load and GPU stats panels, the
 * frame rate cap and the timing of the recent frames.
 *
 * fps toggles FpsPanel.open, box.fps opens and closes the panel from that change, and fps <rate>
 * sets App.fps. load toggles LoadPanel.open, opening every load panel, and load <thread> one load
 * panel. gpu_stats toggles GpuPanel.open.
 *
 * frames prints FrameTiming and RenderStatus in a few lines: the rate, the cap, vsync, the delta
 * against the wall time, the presents and the late and dropped frames.
 */

#include "commands.h"
#include "../command/command.h"
#include <float.h>
#include <stddef.h>
#include <math.h>

/** Flip the bool open of a panel singleton, adding the singleton when the world has none.
 *
 * @param world The world
 * @param panel The panel component, FpsPanel, LoadPanel or GpuPanel
 * @param size Size of the component
 * @param offset Offset of the open member in the component
 * @return Whether the panel is now open
 */
static bool box_cmd_panel_flip(
    ecs_world_t *world,
    ecs_entity_t panel,
    size_t size,
    size_t offset)
{
    bool *open = ECS_OFFSET(ecs_ensure_id(world, panel, panel, size), offset);
    open[0] = !open[0];
    ecs_modified_id(world, panel, panel);

    return open[0];
}

/** Names of the threads of the load panels, in the order of LoadSamples and LoadThreads */
static const char *box_cmd_load_threads[] = { "main", "render", "gpu", "audio", "jobs" };

/** Get the closed flag of a load panel.
 *
 * @param closed The closed load panels
 * @param thread Index of the thread in the order of LoadThreads
 * @return The flag
 */
static bool* box_cmd_load_closed(
    LoadThreads *closed,
    int32_t thread)
{
    bool *flags[BOX_LOAD_ROWS] = {
        &closed->main, &closed->render, &closed->gpu, &closed->audio, &closed->jobs
    };

    return flags[thread];
}

/** Show or hide the load panel of one thread. With the load panels closed it opens them with
 * only this one shown; closing the last one shown closes the load panels.
 *
 * @param panel The LoadPanel singleton
 * @param thread Index of the thread
 * @return Whether the panel of the thread is now shown
 */
static bool box_cmd_load_flip(
    LoadPanel *panel,
    int32_t thread)
{
    bool *closed = box_cmd_load_closed(&panel->closed, thread);
    bool result, any = false;
    int32_t i;
    if (!panel->open) {
        for (i = 0; i < BOX_LOAD_ROWS; i ++) {
            *box_cmd_load_closed(&panel->closed, i) = i != thread;
        }

        panel->open = true;
        result = true;
        goto done;
    }

    *closed = !*closed;
    result = !*closed;
    for (i = 0; i < BOX_LOAD_ROWS; i ++) {
        any = any || !*box_cmd_load_closed(&panel->closed, i);
    }

    if (!any) {
        panel->open = false;
        ecs_os_memset_t(&panel->closed, 0, LoadThreads);
    }

done:
    return result;
}

/** The load command: show or hide the load panels, or the load panel of one thread.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The thread: main, render, gpu, audio or jobs
 * @param result Receives whether the panels, or the panel of the thread, are now shown
 */
static void box_cmd_load(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *name = argc > 0 ? *(const char**)argv[0].ptr : NULL;
    LoadPanel *panel;
    int32_t thread = -1, i;
    for (i = 0; name && i < BOX_LOAD_ROWS; i ++) {
        thread = ecs_os_strcmp(name, box_cmd_load_threads[i]) ? thread : i;
    }

    if (name && thread < 0) {
        ecs_err("unknown thread '%s', expected main, render, gpu, audio or jobs", name);
        goto done;
    }

    panel = ecs_singleton_ensure(ctx->world, LoadPanel);
    if (thread < 0) {
        panel->open = !panel->open;
        ecs_os_memset_t(&panel->closed, 0, LoadThreads);
        *(bool*)result->ptr = panel->open;
    } else {
        *(bool*)result->ptr = box_cmd_load_flip(panel, thread);
    }

    ecs_singleton_modified(ctx->world, LoadPanel);
done:
    return;
}

/** The gpu_stats command: show or hide the GPU stats panel.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param result Receives whether the panel is now open
 */
static void box_cmd_gpu_stats(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    (void)argv;
    *(bool*)result->ptr = box_cmd_panel_flip(ctx->world, ecs_id(GpuPanel),
        sizeof(GpuPanel), offsetof(GpuPanel, open));
}

/** Append the line of a range of frame times.
 *
 * @param buf The output
 * @param name Name of the range, padded to one width
 * @param last The last value
 * @param range The range of the recent frames
 */
static void box_cmd_frames_range(
    ecs_strbuf_t *buf,
    const char *name,
    double last,
    const FrameRange *range)
{
    ecs_strbuf_append(buf, "%-9s%7.2f ms  min %.2f  mean %.2f  max %.2f\n",
        name, last, range->min, range->mean, range->max);
}

/** Append the rate of the frames, the cap and whether they present with vsync.
 *
 * @param buf The output
 * @param timing The frame timing
 * @param render The render status, NULL before the renderer wrote it
 */
static void box_cmd_frames_rate(
    ecs_strbuf_t *buf,
    const FrameTiming *timing,
    const RenderStatus *render)
{
    double fps = timing->interval.mean > 0 ? 1000.0 / timing->interval.mean : 0;
    double cap = timing->target_ms > 0 ? 1000.0 / timing->target_ms : 0;
    ecs_strbuf_append(buf, "%.1f fps", fps);
    if (cap > 0) {
        ecs_strbuf_append(buf, ", cap %.0f", cap);
    } else {
        ecs_strbuf_appendstr(buf, ", no cap");
    }

    if (render && render->vsync && render->refresh_rate > 0) {
        ecs_strbuf_append(buf, ", vsync %.0f Hz", (double)render->refresh_rate);
    } else if (render && render->vsync) {
        ecs_strbuf_appendstr(buf, ", vsync");
    } else {
        ecs_strbuf_appendstr(buf, ", no vsync");
    }

    ecs_strbuf_appendch(buf, '\n');
}

/** Print the timing of the recent frames.
 *
 * @param ctx The call context
 * @param result Receives the output
 */
static void box_cmd_frames_print(
    const ecs_function_ctx_t *ctx,
    ecs_value_t *result)
{
    const FrameTiming *timing = ecs_singleton_get(ctx->world, FrameTiming);
    const RenderStatus *render = ecs_singleton_get(ctx->world, RenderStatus);
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    if (!timing || !timing->frames) {
        ecs_err("no frame timing yet, run a frame first");
        goto done;
    }

    box_cmd_frames_rate(&buf, timing, render);
    box_cmd_frames_range(&buf, "delta", timing->delta_ms, &timing->delta);
    box_cmd_frames_range(&buf, "interval", timing->interval_ms, &timing->interval);
    box_cmd_frames_range(&buf, "error", timing->error.mean, &timing->error);
    if (timing->present.max > 0) {
        box_cmd_frames_range(&buf, "present", render ? render->present_ms : 0, &timing->present);
    }

    ecs_strbuf_append(&buf,
        "last %d frames: %d late (|delta - interval| > %.1f ms), %d dropped (> %.1f ms); "
        "since start %lld frames, %lld late, %lld dropped\n",
        timing->frames, timing->late, BOX_FRAME_TOLERANCE_MS, timing->dropped,
        timing->target_ms * BOX_FRAME_DROPPED, (long long)timing->total,
        (long long)timing->total_late, (long long)timing->total_dropped);
    if (render && render->threaded) {
        ecs_strbuf_append(&buf, "packets: %d in flight, %d frames waited for a free one\n",
            render->in_flight, render->stalls);
    }

    *(char**)result->ptr = ecs_strbuf_get(&buf);
done:
    return;
}

/** The frames command: print the timing of the recent frames.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param result Receives the output
 */
static void box_cmd_frames(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    (void)argv;
    box_cmd_frames_print(ctx, result);
}

/** The fps command: set App.fps, which overrides FpsTarget, when given a rate and print the
 * cap, else toggle the fps panel.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The rate
 * @param result Receives the output
 */
static void box_cmd_fps(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    double fps;
    App *app;
    if (argc < 1) {
        bool open = box_cmd_panel_flip(ctx->world, ecs_id(FpsPanel), sizeof(FpsPanel),
            offsetof(FpsPanel, open));
        *(char**)result->ptr = ecs_os_strdup(open ? "true" : "false");
        goto done;
    }

    fps = *(ecs_f64_t*)argv[0].ptr;
    if (!isfinite(fps) || fps < 0 || fps > FLT_MAX) {
        ecs_err("invalid rate %g, expected a number >= 0", fps);
        goto done;
    }

    app = ecs_singleton_ensure(ctx->world, App);
    app->fps = (float)fps;
    ecs_singleton_modified(ctx->world, App);
    fps = box_app_fps(ctx->world);
    if (fps > 0) {
        *(char**)result->ptr = flecs_asprintf("cap %g fps\n", fps);
    } else {
        *(char**)result->ptr = ecs_os_strdup("no cap\n");
    }

done:
    return;
}

void box_fps_commands_init(
    ecs_world_t *world)
{
    box_command_register(world,
        "Show or hide the fps panel, or set the frame rate cap, 0 for none",
        (ecs_function_desc_t){
            .name = "fps",
            .return_type = ecs_id(ecs_string_t),
            .params = {
                { .name = "rate", .type = ecs_id(ecs_f64_t), .optional = true,
                  .brief = "Frame rate cap, 0 for none (default: toggle the panel)" }
            },
            .callback = box_cmd_fps
        });

    box_command_register(world,
        "Show or hide the load panels: the time per frame of every thread",
        (ecs_function_desc_t){
            .name = "load",
            .return_type = ecs_id(ecs_bool_t),
            .params = {
                { .name = "thread", .type = ecs_id(ecs_string_t), .optional = true,
                  .brief = "Show or hide one panel: main, render, gpu, audio or jobs "
                    "(default: every panel)" }
            },
            .callback = box_cmd_load
        });

    box_command_register(world,
        "Show or hide the GPU stats panel: instances, triangles, draw calls, pipeline and bind "
        "group switches, commands, texture and mesh graph work, grass blades, memory and GPU time "
        "per frame",
        (ecs_function_desc_t){
            .name = "gpu_stats",
            .return_type = ecs_id(ecs_bool_t),
            .callback = box_cmd_gpu_stats
        });

    box_command_register(world,
        "Show the frame rate and timing: delta against wall time, presents, late, dropped",
        (ecs_function_desc_t){
            .name = "frames",
            .return_type = ecs_id(ecs_string_t),
            .callback = box_cmd_frames
        });
}
