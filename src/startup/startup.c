/**
 * @file startup/startup.c
 * @brief Registers the box.startup module: the StartupOverlay singleton and the system that
 * opens the startup overlay while a task of InProgressTask blocks, a scene and view of its own
 * whose panel is an instance of the template of etc/startup/startup.flecs.
 *
 * The script draws everything the panel shows from InProgressTask, which box.task writes. The
 * module decides when the overlay is open; its Overlay of box.ui creates the scene, camera and
 * view, places the panel in the middle of the surface and loads the script.
 */

#define BOX_STARTUP_IMPL
#include <box.h>

/** State of the startup overlay of a world, owned by the module */
typedef struct box_startup_t {
    ecs_entity_t overlay;       /**< Entity of the Overlay of box.ui that shows the panel */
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

/** Open and close the overlay from the tasks in progress. box.ui shows it.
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
    const Overlay *overlay;
    box_startup_decide(world, st, &value);
    if (!cur || cur->open != value.open || cur->finished != value.finished) {
        ecs_singleton_set_ptr(world, StartupOverlay, &value);
    }

    overlay = ecs_get(world, st->overlay, Overlay);
    if (overlay && overlay->open != value.open) {
        ecs_get_mut(world, st->overlay, Overlay)->open = value.open;
        ecs_modified(world, st->overlay, Overlay);
    }
}

void box_startup_script(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t overlay = ecs_lookup(world, "box.startup.overlay");
    Overlay *o = overlay ? ecs_get_mut(world, overlay, Overlay) : NULL;
    if (o) {
        ecs_os_free(o->script);
        o->script = ecs_os_strdup(path ? path : BOX_STARTUP_SCRIPT_PATH);
        ecs_modified(world, overlay, Overlay);
    }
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
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxSurface);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxMaterial);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxText);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxUi);
    ECS_IMPORT(world, BoxSpatial);

    ecs_set_name_prefix(world, "Startup");
    ECS_META_COMPONENT(world, StartupOverlay);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, StartupOverlay, { .ctor = flecs_default_ctor });

    box_startup_t *st = ecs_os_calloc_t(box_startup_t);
    ecs_singleton_add(world, StartupOverlay);
    st->overlay = ecs_entity(world, { .name = "overlay" });
    ecs_set(world, st->overlay, Overlay, {
        .scope = ECS_CONST_CAST(char*, BOX_STARTUP_SCOPE),
        .script = ECS_CONST_CAST(char*, BOX_STARTUP_SCRIPT_PATH),
        .panel = ECS_CONST_CAST(char*, BOX_STARTUP_TEMPLATE),
        .layout = { .direction = DirectionRow, .h = AlignCenter, .v = VAlignMiddle },
        .order = BOX_VIEW_ORDER_STARTUP,
        .pass_through = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsOnLoad,
        .run = BoxStartupUpdate,
        .ctx = st,
        .ctx_free = box_startup_free,
        .immediate = true
    });
}
