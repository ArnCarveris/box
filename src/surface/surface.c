/**
 * @file surface/surface.c
 * @brief Registers the box.surface module and turns Surface values into render targets.
 *
 * The main thread opens windows, measures surfaces and describes them as target resources in
 * the render packet; the backend creates the GPU objects on the thread that renders.
 */

#define BOX_SURFACE_IMPL
#include "surface.h"
#include "schedule.h"
#include "../render/render.h"
#include "../posix.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** Largest width or height of a surface and of its render size, in pixels */
#define BOX_SURFACE_MAX_SIZE (8192)

/** A released target whose window closes once the packet that releases it was rendered */
typedef struct box_surface_retired_t {
    uint32_t handle;        /**< Handle of the target */
    box_window_t *window;   /**< The window, NULL for an offscreen target */
    int32_t packet;         /**< Packet that releases the target, 0 until it is extracted */
} box_surface_retired_t;

/** State of the box.surface module shared by its hooks and systems */
typedef struct box_surface_state_t {
    uint32_t last_handle;   /**< Last handle given to a target */
    ecs_vec_t retired;      /**< box_surface_retired_t */
} box_surface_state_t;

/** Engine side of a surface: its target, its window and what the backend was told */
typedef struct SurfaceImpl {
    bool opened;                    /**< The target was opened by the first frame */
    uint32_t handle;                /**< Handle of the target, 0 before it was created */
    box_window_t *window;           /**< The window, NULL for an offscreen target */
    int32_t window_width;           /**< Width in points the window was given */
    int32_t window_height;          /**< Height in points the window was given */
    box_render_target_desc_t desc;  /**< Description the backend last received */
    int32_t generation;             /**< Generation of the backend that received it */
    char *write_to_file;            /**< Surface.write_to_file the capture path was made from */
    char *capture;                  /**< Path the frames are written to */
    ecs_vec_t captures;             /**< char*, files of one frame each that are written next,
                                     *   in place of the write_to_file path */
    float schedule_wait;            /**< Seconds before a SurfaceSchedule is due again */
} SurfaceImpl;

ECS_COMPONENT_DECLARE(SurfaceImpl);

/** Hand the target of a surface to the retired list and empty the surface.
 *
 * @param state The module state
 * @param impl The engine side of the surface
 */
static void box_surface_retire(
    box_surface_state_t *state,
    SurfaceImpl *impl)
{
    int32_t i;
    if (impl->handle) {
        box_surface_retired_t *r = ecs_vec_append_t(
            NULL, &state->retired, box_surface_retired_t);
        r->handle = impl->handle;
        r->window = impl->window;
        r->packet = 0;
    }

    for (i = 0; i < ecs_vec_count(&impl->captures); i ++) {
        ecs_os_free(ecs_vec_get_t(&impl->captures, char*, i)[0]);
    }

    ecs_vec_fini_t(NULL, &impl->captures, char*);
    ecs_os_free(impl->write_to_file);
    ecs_os_free(impl->capture);
    ecs_os_memset_t(impl, 0, SurfaceImpl);
}

/** Retire the targets of destroyed surfaces.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose hook context is the module state
 */
static void box_surface_impl_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SurfaceImpl *impl = ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_surface_retire(ti->hooks.ctx, &impl[i]);
    }
}

/** Move the engine side of surfaces, retiring what the destination held.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info, whose hook context is the module state
 */
static void box_surface_impl_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SurfaceImpl *d = dst;
    SurfaceImpl *s = src;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (&d[i] != &s[i]) {
            box_surface_retire(ti->hooks.ctx, &d[i]);
            d[i] = s[i];
            ecs_os_memset_t(&s[i], 0, SurfaceImpl);
        }
    }
}

/** Copy surfaces: a copy gets a target of its own, so the destination starts empty.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info, whose hook context is the module state
 */
static void box_surface_impl_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SurfaceImpl *d = dst;
    int32_t i;
    (void)src;
    for (i = 0; i < count; i ++) {
        box_surface_retire(ti->hooks.ctx, &d[i]);
    }
}

/** Close the windows that are left and free the module state.
 *
 * The state is the hook context of SurfaceImpl, which the world frees after it destroyed every
 * component, so every SurfaceImpl dtor has retired its target by then and the render thread
 * and backend are gone.
 *
 * @param ctx The module state
 */
static void box_surface_state_free(
    void *ctx)
{
    box_surface_state_t *state = ctx;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&state->retired); i ++) {
        box_surface_retired_t *r = ecs_vec_get_t(&state->retired, box_surface_retired_t, i);
        if (r->window) {
            box_window_free(r->window);
        }
    }

    ecs_vec_fini_t(NULL, &state->retired, box_surface_retired_t);
    ecs_os_free(state);
}

/** Check whether a surface renders offscreen.
 *
 * @param world The world
 * @param s The surface
 * @return Whether the run is headless or the surface renders to a texture
 */
static bool box_surface_offscreen(
    const ecs_world_t *world,
    const Surface *s)
{
    const App *app = ecs_singleton_get(world, App);

    return !app || app->headless || s->texture;
}

/** Clamp a size in points to the sizes a surface supports.
 *
 * @param value The size of the Surface
 * @return The size, between 1 and BOX_SURFACE_MAX_SIZE
 */
static int32_t box_surface_points(
    int32_t value)
{
    int32_t result = value > 1 ? value : 1;

    return result < BOX_SURFACE_MAX_SIZE ? result : BOX_SURFACE_MAX_SIZE;
}

/** Divide a size in pixels by the resolution scale.
 *
 * @param pixels The size
 * @param scale The resolution scale, a scale of 0 or less renders at the largest size
 * @return The render size, between 1 and BOX_SURFACE_MAX_SIZE
 */
static int32_t box_surface_scaled(
    int32_t pixels,
    float scale)
{
    float value = scale > 0 ? (float)pixels / scale : (float)BOX_SURFACE_MAX_SIZE;
    int32_t result = value < (float)BOX_SURFACE_MAX_SIZE
        ? (int32_t)(value + 0.5f)
        : BOX_SURFACE_MAX_SIZE;
    if (result < 1) {
        result = 1;
    }

    return result;
}

/** Construct Surface values with the documented defaults.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_surface_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Surface *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        values[i] = (Surface){
            .width = BOX_SURFACE_WIDTH,
            .height = BOX_SURFACE_HEIGHT,
            .resolution_scale = 1.0f,
            .pixel_ratio = 1.0f
        };
    }
}

/** Give a surface its target handle and, unless it renders offscreen, its window.
 *
 * In the browser the canvas is the window; box_window_new returns NULL without a canvas (node),
 * which is not a failure, so only glfw warns when it cannot open a window.
 *
 * @param world The world
 * @param e The surface entity
 * @param s The surface
 * @param impl The engine side of the surface
 * @param state The module state
 */
static void box_surface_open(
    ecs_world_t *world,
    ecs_entity_t e,
    const Surface *s,
    SurfaceImpl *impl,
    box_surface_state_t *state)
{
    impl->opened = true;
    if (!impl->handle) {
        impl->handle = ++ state->last_handle;
    }

    if (box_surface_offscreen(world, s)) {
        goto done;
    }

    impl->window_width = box_surface_points(s->width);
    impl->window_height = box_surface_points(s->height);
    impl->window = box_window_new(
        world, e, impl->window_width, impl->window_height, "box");
#ifdef BOX_PLATFORM_GLFW
    if (!impl->window) {
        ecs_warn("cannot open a window, the surface renders offscreen");
    }
#endif

done:
    return;
}

/** Check whether the world runs a benchmark (App.benchmark), whose surfaces present without
 * vertical sync and whose surfaces that are not a texture render at the benchmark size.
 *
 * @param world The world
 * @return Whether the world runs a benchmark
 */
static bool box_surface_benchmark(
    const ecs_world_t *world)
{
    const App *app = ecs_id(App) ? ecs_singleton_get(world, App) : NULL;

    return app && app->benchmark;
}

/** Get the pixels per point of a surface: those its window reports, else its pixel_ratio.
 *
 * @param s The surface
 * @param impl The engine side of the surface
 * @return The pixels per point
 */
static float box_surface_ratio(
    const Surface *s,
    SurfaceImpl *impl)
{
    int32_t pixels = 0, points = 0, height = 0;
    float result = s->pixel_ratio > 0 ? s->pixel_ratio : 1.0f;
    if (impl->window) {
        box_window_size(impl->window, &pixels, &height);
        box_window_points(impl->window, &points, &height);
        result = pixels > 0 && points > 0 ? (float)pixels / (float)points : 1.0f;
    }

    return result;
}

/** Describe the target of a surface: its size in pixels and points, render size and window
 * layer. Offscreen a point is pixel_ratio pixels; a window reports both, so a retina window has two
 * pixels per point.
 *
 * A benchmark surface asks for BOX_APP_BENCHMARK_WIDTH by BOX_APP_BENCHMARK_HEIGHT pixels and
 * renders at that size, also when the window it gets is smaller, which its views are scaled to.
 *
 * @param s The surface
 * @param impl The engine side of the surface, whose window follows the requested size
 * @param vsync The window presents with vertical sync
 * @param benchmark The surface renders at the benchmark size
 * @param desc The description, zeroed first so it can be compared bytewise
 */
static void box_surface_measure(
    const Surface *s,
    SurfaceImpl *impl,
    bool vsync,
    bool benchmark,
    box_render_target_desc_t *desc)
{
    float ratio = box_surface_ratio(s, impl);
    int32_t width = box_surface_points(benchmark
        ? (int32_t)((float)BOX_APP_BENCHMARK_WIDTH / ratio + 0.5f) : s->width);
    int32_t height = box_surface_points(benchmark
        ? (int32_t)((float)BOX_APP_BENCHMARK_HEIGHT / ratio + 0.5f) : s->height);
    ecs_os_memset_t(desc, 0, box_render_target_desc_t);
    desc->width = box_surface_points((int32_t)((float)width * ratio + 0.5f));
    desc->height = box_surface_points((int32_t)((float)height * ratio + 0.5f));
    desc->point_width = width;
    desc->point_height = height;
    desc->vsync = vsync;
    desc->texture = s->texture != 0;
    if (impl->window) {
        if (width != impl->window_width || height != impl->window_height) {
            box_window_resize(impl->window, width, height);
            impl->window_width = width;
            impl->window_height = height;
        }

        box_window_size(impl->window, &desc->width, &desc->height);
        box_window_points(impl->window, &desc->point_width, &desc->point_height);
        desc->layer = box_window_layer(impl->window);
        desc->refresh = vsync ? box_window_refresh(impl->window) : 0;
    }

    if (desc->width > 0 && desc->height > 0 && benchmark) {
        desc->render_width = BOX_APP_BENCHMARK_WIDTH;
        desc->render_height = BOX_APP_BENCHMARK_HEIGHT;
    } else if (desc->width > 0 && desc->height > 0) {
        desc->render_width = box_surface_scaled(desc->width, s->resolution_scale);
        desc->render_height = box_surface_scaled(desc->height, s->resolution_scale);
    }
}

/** Get the file the frames of a surface are written to.
 *
 * @param world The world
 * @param s The surface
 * @param impl The engine side of the surface, which keeps the path
 * @return The path, NULL when the surface is not captured
 */
static const char* box_surface_capture(
    const ecs_world_t *world,
    const Surface *s,
    SurfaceImpl *impl)
{
    const char *file = s->write_to_file;
    const AppStatus *status;
    if (!file || !file[0]) {
        goto done;
    }

    if (impl->write_to_file && !strcmp(impl->write_to_file, file)) {
        goto done;
    }

    ecs_os_free(impl->write_to_file);
    ecs_os_free(impl->capture);
    impl->write_to_file = ecs_os_strdup(file);
    status = ecs_singleton_get(world, AppStatus);
    if (!BOX_POSIX_ABSOLUTE(file) && status && status->tmp_dir) {
        impl->capture = flecs_asprintf("%s/%s", status->tmp_dir, file);
    } else {
        impl->capture = ecs_os_strdup(file);
    }

done:
    return file && file[0] ? impl->capture : NULL;
}

/** Convert a display encoded channel to linear light.
 *
 * @param value The channel
 * @return The linear value
 */
static float box_surface_linear(
    uint8_t value)
{
    float c = (float)value / 255.0f;

    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

/** Find the clear color of a surface: the color of its first view that clears, skipping the
 * views of captures and, without a view_root, the views other surfaces claim.
 *
 * @param world The world
 * @param s The surface
 * @param p The packet with the views of the frame
 * @param out Receives the linear color, opaque black when no view clears
 */
static void box_surface_clear(
    const ecs_world_t *world,
    const Surface *s,
    const box_render_packet_t *p,
    float *out)
{
    rgba color = { 0, 0, 0, 255 };
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        if (v->target) {
            continue;
        }

        if (s->view_root ? v->parent != s->view_root : v->claimed) {
            continue;
        }

        if (v->clear.enabled) {
            color = v->clear.color;
            break;
        }
    }

    out[0] = box_surface_linear(color.r);
    out[1] = box_surface_linear(color.g);
    out[2] = box_surface_linear(color.b);
    out[3] = (float)color.a / 255.0f;
}

/** Bring the target of a surface up to date and add it to the packet.
 *
 * @param world The stage of the system
 * @param e The surface entity
 * @param s The surface
 * @param impl The engine side of the surface
 * @param state The module state
 * @param delta_time Seconds since the last frame, for a SurfaceSchedule
 */
static void box_surface_frame(
    ecs_world_t *world,
    ecs_entity_t e,
    const Surface *s,
    SurfaceImpl *impl,
    box_surface_state_t *state,
    float delta_time)
{
    box_render_packet_t *p = box_render_packet(world);
    box_render_resource_op_t op = BOX_RENDER_UPDATE;
    box_render_target_desc_t desc;
    float clear[4];
    int32_t generation = box_render_get_backend(world)->generation;
    bool benchmark = box_surface_benchmark(world);
    bool vsync = s->vsync && !benchmark;
    if (!impl->opened) {
        box_surface_open(world, e, s, impl, state);
        op = BOX_RENDER_CREATE;
    } else if (impl->generation != generation) {
        op = BOX_RENDER_CREATE;
    }

    box_surface_measure(s, impl, vsync, benchmark && !s->texture, &desc);
    if (!desc.render_width) {
        goto done;
    }

    if (op == BOX_RENDER_CREATE || memcmp(&desc, &impl->desc, sizeof(desc))) {
        void *dst = box_render_packet_resource(
            p, BOX_RENDER_TARGET, op, impl->handle, sizeof(desc));
        ecs_os_memcpy_t(dst, &desc, box_render_target_desc_t);
        impl->desc = desc;
        impl->generation = generation;
        ecs_set(world, e, SurfaceStatus, {
            .width = desc.width,
            .height = desc.height,
            .point_width = desc.point_width,
            .point_height = desc.point_height,
            .render_width = desc.render_width,
            .render_height = desc.render_height,
            .window = impl->window != NULL
        });
    }

    if (vsync && !box_surface_offscreen(world, s)) {
        p->vsync = true;
        p->refresh = p->refresh > 0 ? p->refresh : desc.refresh;
    }

    if (s->texture && !ecs_vec_count(&impl->captures) &&
        !box_surface_schedule_due(world, e, p, delta_time, &impl->schedule_wait))
    {
        box_render_texture_target(world, s->texture, impl->handle);
        goto done;
    }

    box_surface_clear(world, s, p, clear);
    char *once = NULL;
    if (ecs_vec_count(&impl->captures)) {
        once = ecs_vec_first_t(&impl->captures, char*)[0];
        ecs_vec_remove_ordered_t(&impl->captures, char*, 0);
        box_surface_schedule_captures(world, e, ecs_vec_count(&impl->captures));
    }

    box_render_target_t *target = box_render_packet_target(
        p, impl->handle, once ? once : box_surface_capture(world, s, impl));
    ecs_os_free(once);
    ecs_os_memcpy_n(target->clear, clear, float, 4);
    target->view_root = s->view_root;
    if (s->texture) {
        box_render_texture_target(world, s->texture, impl->handle);
    }

done:
    return;
}

/** Release the targets of removed surfaces and close their windows once that rendered.
 *
 * @param world The world
 * @param state The module state
 */
static void box_surface_release(
    ecs_world_t *world,
    box_surface_state_t *state)
{
    const RenderStatus *status = ecs_singleton_get(world, RenderStatus);
    box_render_packet_t *p = box_render_packet(world);
    int32_t i;
    for (i = ecs_vec_count(&state->retired) - 1; i >= 0; i --) {
        box_surface_retired_t *r = ecs_vec_get_t(&state->retired, box_surface_retired_t, i);
        if (!r->packet) {
            box_render_packet_resource(p, BOX_RENDER_TARGET, BOX_RENDER_DESTROY, r->handle, 0);
            r->packet = status->submitted + 1;
        } else if (status->rendered >= r->packet) {
            if (r->window) {
                box_window_free(r->window);
            }

            ecs_vec_remove_t(&state->retired, box_surface_retired_t, i);
        }
    }
}

/** Mark the views of the packet whose parent is the view_root of a surface, which surfaces
 * without a view_root then skip.
 *
 * @param world The world
 * @param p The packet
 */
static void box_surface_claim(
    ecs_world_t *world,
    box_render_packet_t *p)
{
    int32_t i, v, count = ecs_vec_count(&p->views);
    ecs_iter_t it = ecs_each(world, Surface);
    while (ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        for (i = 0; i < it.count; i ++) {
            for (v = 0; s[i].view_root && v < count; v ++) {
                box_render_view_t *view = ecs_vec_get_t(&p->views, box_render_view_t, v);
                view->claimed |= view->parent == s[i].view_root;
            }
        }
    }
}

/** Describe every surface in the packet of the frame and release removed ones.
 *
 * @param it The iterator of the system
 */
static void BoxSurfaceExtract(
    ecs_iter_t *it)
{
    box_surface_state_t *state = it->ctx;
    box_surface_release(it->world, state);
    box_render_texture_targets_clear(it->world);
    box_surface_claim(it->world, box_render_packet(it->world));
    while (ecs_iter_next(it)) {
        const Surface *s = ecs_field(it, Surface, 0);
        SurfaceImpl *impl = ecs_field(it, SurfaceImpl, 1);
        int32_t i;
        for (i = 0; i < it->count; i ++) {
            box_surface_frame(
                it->stage, it->entities[i], &s[i], &impl[i], state, it->delta_time);
        }
    }
}

/** Process window events and stop the world when a window is closed.
 *
 * @param it The iterator of the system
 */
static void BoxSurfacePoll(
    ecs_iter_t *it)
{
    box_window_poll();
    while (ecs_iter_next(it)) {
        const SurfaceImpl *impl = ecs_field(it, SurfaceImpl, 0);
        int32_t i;
        for (i = 0; i < it->count; i ++) {
            if (impl[i].window && box_window_closed(impl[i].window)) {
                ecs_quit(it->world);
            }
        }
    }
}

/** Find the first Surface that presents itself, one without a texture, the one --out uses.
 *
 * @param world The world
 * @return The surface entity, 0 if there is none
 */
static ecs_entity_t box_surface_first_window(
    const ecs_world_t *world)
{
    ecs_entity_t result = 0;
    int32_t i;
    ecs_iter_t it = ecs_each(world, Surface);
    while (!result && ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        for (i = 0; i < it.count && !result; i ++) {
            if (!s[i].texture) {
                result = it.entities[i];
            }
        }
    }

    if (result) {
        ecs_iter_fini(&it);
    }

    return result;
}

/** Give the first window surface the size of the --surface option, when the run has one.
 *
 * @param world The world
 * @param e The surface entity
 * @param s The surface, written in place
 * @return Whether the size of the surface changed
 */
static bool box_surface_apply_app_size(
    const ecs_world_t *world,
    ecs_entity_t e,
    Surface *s)
{
    bool result = false;
    const App *app = ecs_singleton_get(world, App);
    if (app && app->surface_width > 0 && app->surface_height > 0 && !s->texture &&
        (s->width != app->surface_width || s->height != app->surface_height) &&
        box_surface_first_window(world) == e)
    {
        s->width = app->surface_width;
        s->height = app->surface_height;
        result = true;
    }

    return result;
}

/** Give a set surface its engine side and make the world render with the GPU.
 *
 * @param it The iterator of the observer
 */
static void BoxSurfaceOnSet(
    ecs_iter_t *it)
{
    box_surface_state_t *state = it->ctx;
    Surface *s = ecs_field(it, Surface, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_entity_t texture = s[i].texture;
        if (!texture) {
            box_surface_apply_app_size(it->world, it->entities[i], &s[i]);
        }

        SurfaceImpl *impl = ecs_ensure(it->stage, it->entities[i], SurfaceImpl);
        if (texture) {
            if (!impl->handle) {
                impl->handle = ++ state->last_handle;
            }

            box_render_texture_target(it->world, texture, impl->handle);
        }
    }

    box_render_use_gpu(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world)));
}

/** Release the target of a surface removed from a live entity.
 *
 * @param it The iterator of the observer
 */
static void BoxSurfaceOnRemove(
    ecs_iter_t *it)
{
    int32_t i;
    if (it->other_table && ecs_table_get_type(it->other_table)->count) {
        for (i = 0; i < it->count; i ++) {
            ecs_remove(it->stage, it->entities[i], SurfaceImpl);
        }
    }
}

/** Test whether a world has a Surface that presents itself, one without a texture.
 *
 * @param world The world
 * @return Whether such a surface exists
 */
static bool box_surface_has_window(
    ecs_world_t *world)
{
    bool found = false;
    int32_t i;
    ecs_iter_t it = ecs_each(world, Surface);
    while (ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        for (i = 0; i < it.count && !found; i ++) {
            found = s[i].texture == 0;
        }
    }

    return found;
}

/** Create the Surface the command line asks for when the world has none that presents itself
 * after its scene loaded, or else give the first such surface the size of the command line.
 * The system then disables itself: it decides once, on the first frame.
 *
 * Later writes of the Surface keep the size of the command line through BoxSurfaceOnSet.
 *
 * @param it The iterator of the system
 */
static void BoxSurfaceFromApp(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const App *app = ecs_singleton_get(world, App);
    ecs_entity_t window = box_surface_first_window(world);
    if (window && app && app->surface_width > 0 && app->surface_height > 0) {
        const Surface *cur = ecs_get(world, window, Surface);
        if (cur->width != app->surface_width || cur->height != app->surface_height) {
            Surface *s = ecs_ensure(world, window, Surface);
            s->width = app->surface_width;
            s->height = app->surface_height;
            ecs_modified(world, window, Surface);
        }
    } else if (app && app->surface_width > 0 && app->surface_height > 0 &&
        !box_surface_has_window(world))
    {
        ecs_entity_t e = ecs_new(world);
        Surface *s = ecs_ensure(world, e, Surface);
        s->width = app->surface_width;
        s->height = app->surface_height;
        s->vsync = true;
        ecs_modified(world, e, Surface);
    }

    ecs_enable(world, it->system, false);
}

void box_surface_point_size(
    const Surface *surface,
    const SurfaceStatus *status,
    float *width,
    float *height)
{
    if (status && status->window && status->point_width > 0 && status->point_height > 0) {
        *width = (float)status->point_width;
        *height = (float)status->point_height;
    } else if (surface) {
        *width = (float)box_surface_points(surface->width);
        *height = (float)box_surface_points(surface->height);
    } else {
        *width = *height = 0;
    }
}

bool box_surface_texture_size(
    const ecs_world_t *world,
    ecs_entity_t texture,
    int32_t *width,
    int32_t *height)
{
    bool found = false;
    *width = *height = 0;
    if (!texture || !ecs_id(Surface) || !ecs_id(SurfaceStatus)) {
        goto done;
    }

    ecs_iter_t it = ecs_each(world, Surface);
    while (!found && ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        int32_t i;
        for (i = 0; i < it.count && !found; i ++) {
            if (s[i].texture == texture) {
                const SurfaceStatus *status = ecs_get(world, it.entities[i], SurfaceStatus);
                *width = status ? status->width : 0;
                *height = status ? status->height : 0;
                found = true;
            }
        }
    }

    if (found) {
        ecs_iter_fini(&it);
    }

done:
    return *width > 0 && *height > 0;
}

ecs_entity_t box_surface_of_view(
    ecs_world_t *world,
    ecs_query_t *surfaces,
    ecs_entity_t view)
{
    ecs_query_t *q = surfaces;
    ecs_entity_t parent = view ? ecs_get_parent(world, view) : 0;
    ecs_entity_t result = 0, fallback = 0;
    if (!q) {
        q = ecs_query(world, {
            .terms = {
                { .id = ecs_id(Surface), .inout = EcsIn },
                { .id = ecs_id(SurfaceStatus), .inout = EcsIn, .oper = EcsOptional }
            }
        });
    }

    ecs_iter_t it = ecs_query_iter(world, q);
    while (!result && ecs_query_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        int32_t i;
        for (i = 0; i < it.count && !result; i ++) {
            if (s[i].view_root && s[i].view_root == parent) {
                result = it.entities[i];
            } else if (!s[i].view_root && !fallback) {
                fallback = it.entities[i];
            }
        }
    }

    if (result) {
        ecs_iter_fini(&it);
    }

    if (q != surfaces) {
        ecs_query_fini(q);
    }

    return result ? result : fallback;
}

bool box_surface_view_size(
    ecs_world_t *world,
    ecs_query_t *surfaces,
    ecs_entity_t view,
    float *width,
    float *height)
{
    ecs_entity_t surface = box_surface_of_view(world, surfaces, view);
    *width = BOX_SURFACE_WIDTH;
    *height = BOX_SURFACE_HEIGHT;
    if (surface) {
        box_surface_point_size(ecs_get(world, surface, Surface),
            ecs_get(world, surface, SurfaceStatus), width, height);
    }

    return surface != 0;
}

int box_surface_capture_frame(
    ecs_world_t *world,
    ecs_entity_t surface,
    const char *path)
{
    SurfaceImpl *impl = surface && path ? ecs_get_mut(world, surface, SurfaceImpl) : NULL;
    if (impl) {
        *ecs_vec_append_t(NULL, &impl->captures, char*) = ecs_os_strdup(path);
        box_surface_schedule_captures(world, surface, ecs_vec_count(&impl->captures));
    }

    return impl ? 0 : -1;
}

void BoxSurfaceImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxSurface);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxRender);

    ECS_META_COMPONENT(world, Anisotropy);
    ECS_META_COMPONENT(world, TextureQuality);
    ECS_META_COMPONENT(world, Surface);
    box_owned_hooks(world, Surface, BOX_OWNED_STR(Surface, write_to_file));
    ecs_set_hooks(world, Surface, { .ctor = box_surface_ctor });
    ecs_set_name_prefix(world, "Surface");
    ECS_META_COMPONENT(world, SurfaceStatus);
    ECS_META_COMPONENT(world, SurfaceSchedule);
    ECS_META_COMPONENT(world, SurfaceScheduleStatus);
    ECS_COMPONENT_DEFINE(world, SurfaceImpl);
    ecs_set_name_prefix(world, NULL);

    box_surface_state_t *state = ecs_os_calloc_t(box_surface_state_t);
    ecs_vec_init_t(NULL, &state->retired, box_surface_retired_t, 0);

    ecs_set_hooks(world, SurfaceImpl, {
        .ctor = flecs_default_ctor,
        .dtor = box_surface_impl_dtor,
        .move = box_surface_impl_move,
        .copy = box_surface_impl_copy,
        .ctx = state,
        .ctx_free = box_surface_state_free
    });
    ecs_add_pair(world, ecs_id(SurfaceImpl), EcsOnInstantiate, EcsDontInherit);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(Surface) }},
        .events = { EcsOnSet },
        .callback = BoxSurfaceOnSet,
        .ctx = state
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove" }),
        .query.terms = {{ .id = ecs_id(Surface) }},
        .events = { EcsOnRemove },
        .callback = BoxSurfaceOnRemove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FromApp" }),
        .phase = EcsPreFrame,
        .immediate = true,
        .run = BoxSurfaceFromApp
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Poll" }),
        .phase = EcsPreFrame,
        .query.terms = {{ .id = ecs_id(SurfaceImpl), .inout = EcsIn }},
        .run = BoxSurfacePoll
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Extract" }),
        .phase = RenderExtract,
        .query.terms = {
            { .id = ecs_id(Surface), .inout = EcsIn },
            { .id = ecs_id(SurfaceImpl) }
        },
        .run = BoxSurfaceExtract,
        .ctx = state
    });
}
