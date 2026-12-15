/**
 * @file startup/startup.c
 * @brief Registers the box.startup module: the StartupOverlay singleton, the system that opens
 * it while a task of InProgressTask blocks, and the extract that sends the tasks to the renderer.
 *
 * The renderer draws the overlay itself (render/gpu_progress.c), with a shader and a font of its
 * own, so the progress shows before any shader, font or script of the engine is loaded.
 */

#define BOX_STARTUP_IMPL
#include <box.h>
#include "../render/render.h"

/** State of the startup overlay of a world, owned by the module */
typedef struct box_startup_t {
    int32_t idle;               /**< Frames in a row without a blocking task */
} box_startup_t;

/** Whether the overlay may open in a world: enabled, or a run of box_app_run with a window
 * that writes no capture, and not disabled.
 *
 * @param world The world
 * @param overlay The overlay singleton
 * @return Whether it may open
 */
static bool box_startup_eligible(
    const ecs_world_t *world,
    const StartupOverlay *overlay)
{
    const App *app = ecs_singleton_get(world, App);
    const AppStatus *status = ecs_singleton_get(world, AppStatus);
    bool run = app && status && status->running && !app->headless &&
        !(app->out && app->out[0]);

    return !overlay->disabled && (overlay->enabled || run);
}

/** Decide whether the overlay is open: it opens while a task blocks, and once BOX_STARTUP_FRAMES
 * frames in a row had none, the startup is over. The frames bridge the gap between one blocking
 * task and the next, such as a font that loaded and the glyph fields it needs.
 *
 * @param world The world
 * @param st The overlay state
 * @param value The overlay singleton, updated
 */
static void box_startup_decide(
    ecs_world_t *world,
    box_startup_t *st,
    StartupOverlay *value)
{
    const InProgressTask *tasks = ecs_singleton_get(world, InProgressTask);
    int32_t blocking = tasks ? tasks->blocking : 0;
    if (value->finished || !box_startup_eligible(world, value)) {
        value->open = false;
        goto done;
    }

    st->idle = blocking > 0 ? 0 : st->idle + 1;
    if (blocking > 0) {
        value->open = true;
    } else if (st->idle > BOX_STARTUP_FRAMES) {
        value->open = false;
        value->finished = true;
    }

done:
    return;
}

/** Open and close the overlay from the tasks in progress.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxStartupUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_startup_t *st = it->ctx;
    const StartupOverlay *cur = ecs_singleton_get(world, StartupOverlay);
    StartupOverlay value = cur ? *cur : (StartupOverlay){0};
    box_startup_decide(world, st, &value);
    if (!cur || cur->open != value.open || cur->finished != value.finished) {
        ecs_singleton_set_ptr(world, StartupOverlay, &value);
    }
}

/** Send the tasks of InProgressTask to the renderer while the overlay is open.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxStartupExtract(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const StartupOverlay *overlay = ecs_singleton_get(world, StartupOverlay);
    const InProgressTask *tasks = ecs_singleton_get(world, InProgressTask);
    box_render_packet_t *p;
    int32_t i, count = tasks ? tasks->count : 0;
    if (!overlay || !overlay->open) {
        goto done;
    }

    p = box_render_packet(it->stage);
    p->startup = true;
    for (i = 0; i < count; i ++) {
        const InProgressTaskItem *task = &tasks->tasks[i];
        box_render_progress_t *out = ecs_vec_append_t(NULL, &p->progress,
            box_render_progress_t);
        ecs_os_memset_t(out, 0, box_render_progress_t);
        if (task->name) {
            ecs_os_strncpy(out->name, task->name, BOX_RENDER_PROGRESS_NAME - 1);
        }

        out->done = task->done;
        out->total = task->total;
        out->blocking = task->blocking;
    }

done:
    return;
}

/** Free the overlay state when its system is deleted.
 *
 * @param ctx The overlay state
 */
static void box_startup_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

void BoxStartupImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxStartup);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxRender);

    ecs_set_name_prefix(world, "Startup");
    ECS_META_COMPONENT(world, StartupOverlay);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, StartupOverlay, { .ctor = flecs_default_ctor });
    ecs_singleton_add(world, StartupOverlay);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsOnLoad,
        .run = BoxStartupUpdate,
        .ctx = ecs_os_calloc_t(box_startup_t),
        .ctx_free = box_startup_free,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Extract" }),
        .phase = RenderExtract,
        .run = BoxStartupExtract
    });
}
