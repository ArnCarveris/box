/**
 * @file Portal.c
 * @brief Tests for the portal commands on a rendered world of test/assets/portal/rooms.flecs:
 * the traversal of the view they set, and the lines they draw, checked on the captured image,
 * and the water a capture of the view keeps out of the rooms by its stencil.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../src/posix.h"
#include "render.h"
#include "captures.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Width and height of the capture */
#define PORTAL_GPU_SIZE (128)

/** File the surface writes every frame to, in the temporary folder of the app */
#define PORTAL_GPU_FILE "portal_commands.png"

/** What a test world holds */
typedef struct portal_gpu_t {
    ecs_world_t *world;     /**< The world */
    ecs_entity_t camera;    /**< The camera, in the hall looking at the side room */
    ecs_entity_t view;      /**< The view that renders it */
    ecs_entity_t session;   /**< The shell session */
} portal_gpu_t;

/** Create the world of a portal script, a camera at the place of the hall of the rooms that
 * looks at the door to the side room and the view that culls by portals.
 *
 * @param t Receives the world
 * @param script The script, from the root of the repository
 */
static void portal_gpu_init_from(
    portal_gpu_t *t,
    const char *script)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);

    char *path = box_app_locate(script);
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);

    t->world = world;
    t->camera = ecs_entity(world, { .name = "eye" });
    ecs_set(world, t->camera, Position, {0, 1.6f, 4});
    ecs_set(world, t->camera, Rotation, {0, GLM_PIf, 0});
    ecs_set(world, t->camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    t->view = ecs_entity(world, { .name = "main_view" });
    ecs_set(world, t->view, View, {
        .camera = t->camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .culling = {.enabled = true, .portals = true}
    });
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {
        .width = PORTAL_GPU_SIZE, .height = PORTAL_GPU_SIZE, .resolution_scale = 1,
        .write_to_file = ECS_CONST_CAST(char*, PORTAL_GPU_FILE)});
    t->session = ecs_shell_session_init(world, NULL);

    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
}

/** Create the world of the rooms of test/assets/portal/rooms.flecs, a camera in the hall that
 * looks at the door to the side room and the view that culls by portals.
 *
 * @param t Receives the world
 */
static void portal_gpu_init(
    portal_gpu_t *t)
{
    portal_gpu_init_from(t, "test/assets/portal/rooms.flecs");
}

/** Run a command line that has to succeed.
 *
 * @param t The world
 * @param line The command line
 * @return The output, which the caller frees
 */
static char* portal_gpu_run(
    portal_gpu_t *t,
    const char *line)
{
    bool error = true;
    char *out = box_command_run(t->world, t->session, line, &error);
    test_bool(error, false);

    return out;
}

/** Run frames so that the traversal the commands changed is extracted and set.
 *
 * @param t The world
 */
static void portal_gpu_frames(
    portal_gpu_t *t)
{
    ecs_progress(t->world, 0.1f);
    ecs_progress(t->world, 0.1f);
    ecs_progress(t->world, 0.1f);
}

/** Render the view and count the pixels of its image that are lit in any channel.
 *
 * @param t The world
 * @return Lit pixels: the background is black
 */
static int32_t portal_gpu_count(
    portal_gpu_t *t)
{
    int w = 0, h = 0, n = 0, i, k, result = 0;

    portal_gpu_frames(t);
    box_render_sync(t->world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(t->world, AppStatus)->tmp_dir,
        PORTAL_GPU_FILE);
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, PORTAL_GPU_SIZE);
    test_int(h, PORTAL_GPU_SIZE);

    for (i = 0; i < w * h; i ++) {
        bool lit = false;

        for (k = 0; k < 3; k ++) {
            lit = lit || px[i * 4 + k] > 120;
        }

        result += lit;
    }

    stbi_image_free(px);
    ecs_os_free(path);

    return result;
}

/** Render the view and get the mean brightness of its image: the brightest channel of each
 * pixel, 0 to 255.
 *
 * @param t The world
 * @return The mean brightness
 */
static float portal_gpu_brightness(
    portal_gpu_t *t)
{
    int w = 0, h = 0, n = 0, i;
    double sum = 0;

    portal_gpu_frames(t);
    box_render_sync(t->world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(t->world, AppStatus)->tmp_dir,
        PORTAL_GPU_FILE);
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);

    for (i = 0; i < w * h; i ++) {
        unsigned char r = px[i * 4], g = px[i * 4 + 1], b = px[i * 4 + 2];
        unsigned char m = r > g ? r : g;

        m = m > b ? m : b;
        sum += m;
    }

    stbi_image_free(px);
    ecs_os_free(path);

    return (float)(sum / (double)(w * h));
}

/** Fill the rooms and the outdoors with water up to y 1: green water over a black floor.
 *
 * @param t The world
 */
static void portal_gpu_flood(
    portal_gpu_t *t)
{
    ecs_world_t *world = t->world;
    ecs_set(world, ecs_new(world), MeshShader, {.surfaces = true});
    ecs_set(world, ecs_new(world), MeshShader, {.water = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255},
        .ground = {255, 255, 255}, .intensity = 1});

    ecs_entity_t sea = ecs_entity(world, { .name = "sea" });
    ecs_set(world, sea, Position, {0, 1, 0});
    ecs_set(world, sea, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, sea, Quad, {200, 200});
    ecs_set(world, sea, Rgb, {255, 0, 255});
    ecs_set(world, sea, PbrMaterial, {.metallic = 0, .roughness = 0.3f});
    ecs_set(world, sea, Water, {
        .shallow_color = {0, 255, 0},
        .deep_color = {0, 255, 0},
        .depth = 3,
        .visibility = 0.001f,
        .foam_color = {255, 255, 255},
        .foam_scale = 1
    });
}

/** What the ray of a pixel of a look through the entry of the hall meets */
typedef enum portal_gpu_ray_t {
    PortalGpuRayOther = 0,  /**< Something else, or too close to an edge to tell */
    PortalGpuRayHall,       /**< The water in the hall, through the entry */
    PortalGpuRayOutdoors,   /**< The water outdoors, before the entry */
    PortalGpuRays           /**< Kinds of rays */
} portal_gpu_ray_t;

/** Tell what the ray of a pixel of a camera meets: the water at y 1 in the hall through the
 * entry, x -1 to 1 and y 0 to 2.4 at z 0, or outdoors away from the entry. The camera has a
 * vertical field of view of 60 degrees and a square image.
 *
 * Water outdoors on the way to the entry does not count: the mark of the entry tests the depth
 * of what is opaque, which the water is not.
 *
 * @param at Position of the camera
 * @param pitch Pitch of the camera
 * @param yaw Yaw of the camera
 * @param x Column of the pixel
 * @param y Row of the pixel, 0 at the top
 * @return What the ray meets
 */
static portal_gpu_ray_t portal_gpu_ray(
    const vec3 at,
    float pitch,
    float yaw,
    int32_t x,
    int32_t y)
{
    portal_gpu_ray_t result = PortalGpuRayOther;
    float spread = tanf(GLM_PIf / 6.0f);
    float u = (2.0f * ((float)x + 0.5f) / PORTAL_GPU_SIZE - 1.0f) * spread;
    float v = (1.0f - 2.0f * ((float)y + 0.5f) / PORTAL_GPU_SIZE) * spread;
    float dy = v * cosf(pitch) + sinf(pitch);
    float dz0 = v * sinf(pitch) - cosf(pitch);
    float dx = u * cosf(yaw) + dz0 * sinf(yaw);
    float dz = -u * sinf(yaw) + dz0 * cosf(yaw);
    if (dy >= -0.05f || dz <= 0) {
        goto done;
    }

    float k = (1.0f - at[1]) / dy;
    float hit_x = at[0] + dx * k;
    float hit_z = at[2] + dz * k;
    float door = -at[2] / dz;
    float door_x = at[0] + dx * door;
    float door_y = at[1] + dy * door;
    bool near = fabsf(door_x) < 1.2f && door_y > -0.2f && door_y < 2.6f;
    bool through = fabsf(door_x) < 0.8f && door_y > 0.2f && door_y < 2.2f;
    if (!near && hit_z < -0.3f && k < 20.0f) {
        result = PortalGpuRayOutdoors;
    } else if (through && hit_z > 0.3f && hit_z < 9.5f && fabsf(hit_x) < 4.5f) {
        result = PortalGpuRayHall;
    }

done:
    return result;
}

/** Place a camera, capture it and count the pixels the water colors.
 *
 * @param t The world
 * @param camera The camera
 * @param at Position of the camera
 * @param pitch Pitch of the camera
 * @param yaw Yaw of the camera, 0 looking towards -z and pi towards +z
 * @param file Name of the PNG in the temporary folder of the app
 * @param rays Receives per portal_gpu_ray_t its pixels, NULL for none
 * @param water Receives per portal_gpu_ray_t its pixels the water colors, NULL for none
 * @return Pixels whose green outweighs red and blue
 */
static int32_t portal_gpu_water_at(
    portal_gpu_t *t,
    ecs_entity_t camera,
    const vec3 at,
    float pitch,
    float yaw,
    const char *file,
    int32_t *rays,
    int32_t *water)
{
    int w = 0, h = 0, n = 0, i, result = 0;
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(t->world, AppStatus)->tmp_dir, file);

    ecs_set(t->world, camera, Position, {at[0], at[1], at[2]});
    ecs_set(t->world, camera, Rotation, {pitch, yaw, 0});
    portal_gpu_frames(t);
    test_int(box_render_capture(t->world, &(box_render_capture_desc_t){
        .camera = camera,
        .width = PORTAL_GPU_SIZE,
        .height = PORTAL_GPU_SIZE,
        .path = path
    }), 0);
    portal_gpu_frames(t);
    box_render_sync(t->world);

    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, PORTAL_GPU_SIZE);

    for (i = 0; i < w * h; i ++) {
        const unsigned char *c = &px[i * 4];
        bool wet = c[1] > 60 && c[1] > 2 * c[0] && c[1] > 2 * c[2];
        result += wet;
        if (rays && water) {
            portal_gpu_ray_t ray = portal_gpu_ray(at, pitch, yaw, i % w, i / w);
            rays[ray] ++;
            water[ray] += wet;
        }
    }

    stbi_image_free(px);
    ecs_os_free(path);

    return result;
}

/** Look down from a point with the camera of the view, capture it and count the pixels the
 * water colors.
 *
 * @param t The world
 * @param x X of the camera
 * @param z Z of the camera
 * @param file Name of the PNG in the temporary folder of the app
 * @return Pixels whose green outweighs red and blue
 */
static int32_t portal_gpu_water(
    portal_gpu_t *t,
    float x,
    float z,
    const char *file)
{
    vec3 at = {x, 2.5f, z};

    return portal_gpu_water_at(t, t->camera, at, -1.2f, 0, file, NULL, NULL);
}

/** Run 10 frames and get the batches the shadow cascades of the view skipped in the last.
 *
 * @param t The world
 * @return The skipped casters of the last status, -1 for none
 */
static int32_t portal_gpu_casters_skipped(
    portal_gpu_t *t)
{
    int32_t i;

    for (i = 0; i < 10; i ++) {
        ecs_progress(t->world, 0.1f);
        box_render_sync(t->world);
    }

    const CullStatus *st = ecs_get(t->world, t->view, CullStatus);

    return st && st->instances ? st->casters_skipped : -1;
}

/** Give the world an Atmosphere lit by a sun toward -z, and light the view with its sky and the
 * environment of the Atmosphere as its background.
 *
 * @param t The world
 * @param aerial Whether the scene has aerial perspective, which reads the sky view LUT
 */
static void portal_gpu_atmosphere(
    portal_gpu_t *t,
    bool aerial)
{
    ecs_world_t *world = t->world;
    ecs_singleton_set(world, Scene, {.environment = true, .aerial_perspective = aerial});

    ecs_entity_t sun = ecs_entity(world, { .name = "sun" });
    ecs_set(world, sun, Rotation, {(float)GLM_PI_4, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_singleton_add(world, Atmosphere);
    ecs_singleton_get_mut(world, Atmosphere)->sun = sun;
    ecs_singleton_modified(world, Atmosphere);

    View *view = ecs_get_mut(world, t->view, View);
    view->lighting.enabled = true;
    view->lighting.atmosphere = true;
    view->lighting.environment.source = ecs_id(Atmosphere);
    view->lighting.environment.intensity = 1;
    view->lighting.environment.background = true;
    ecs_modified(world, t->view, View);
}

/** Run 10 frames and count the sky view LUTs the GPU rendered in all of them and the
 * environment backgrounds in the last 5, after the first ones let the Atmosphere and its
 * environment get ready. A sky view LUT renders again only when its uniforms change, such as
 * when the camera turns or the Atmosphere gets ready, so a still view renders it once.
 *
 * @param t The world
 * @return The sky view LUTs of the 10 frames and the backgrounds of the last 5
 */
static box_render_gpu_stats_t portal_gpu_sky(
    portal_gpu_t *t)
{
    box_render_gpu_stats_t first = {0}, before = {0}, after = {0}, result = {0};
    int32_t i;

    test_assert(box_render_gpu_stats(t->world, &first));
    for (i = 0; i < 10; i ++) {
        if (i == 5) {
            test_assert(box_render_gpu_stats(t->world, &before));
        }

        ecs_progress(t->world, 0.1f);
        box_render_sync(t->world);
    }

    test_assert(box_render_gpu_stats(t->world, &after));
    result.count.sky_views = after.count.sky_views - first.count.sky_views;
    result.count.backgrounds = after.count.backgrounds - before.count.backgrounds;

    return result;
}

/** Run frames until the CullStatus of the view has a number of skipped batches, or 50 frames.

 *
 * @param t The world
 * @param skipped The skipped batches to wait for, -1 to run 10 frames
 * @return The skipped batches of the last status, -1 for none
 */
static int32_t portal_gpu_skipped(
    portal_gpu_t *t,
    int32_t skipped)
{
    int32_t frames = skipped < 0 ? 10 : 50, i;

    for (i = 0; i < frames; i ++) {
        const CullStatus *st = ecs_get(t->world, t->view, CullStatus);
        if (skipped >= 0 && st && st->instances && st->batches_skipped == skipped) {
            break;
        }

        ecs_progress(t->world, 0.1f);
        box_render_sync(t->world);
    }

    const CullStatus *st = ecs_get(t->world, t->view, CullStatus);

    return st && st->instances ? st->batches_skipped : -1;
}

/** Free a world.
 *
 * @param t The world
 */
static void portal_gpu_fini(
    portal_gpu_t *t)
{
    ecs_fini(t->world);
}

void Portal_status_follows_camera(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    char *out = portal_gpu_run(&t, "portal.cull on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    const PortalStatus *status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status != NULL);
    test_assert(status->sector == ecs_lookup(t.world, "rooms.hall"));
    test_assert(status->entries >= 2);
    test_bool(status->culling, true);
    test_bool(status->frozen, false);

    out = portal_gpu_run(&t, "portal");
    test_assert(strstr(out, "camera sector hall") != NULL);
    ecs_os_free(out);

    out = portal_gpu_run(&t, "portal.tree");
    test_assert(strstr(out, "PORTAL TREE") != NULL);
    test_assert(strstr(out, "\nhall") != NULL);
    test_assert(strstr(out, "- door side") != NULL);
    ecs_os_free(out);

    ecs_set(t.world, t.camera, Position, {0, 1.6f, 15});
    portal_gpu_frames(&t);
    status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status->sector == ecs_lookup(t.world, "rooms.side"));
    out = portal_gpu_run(&t, "portal");
    test_assert(strstr(out, "camera sector side") != NULL);
    ecs_os_free(out);

    portal_gpu_fini(&t);
}

void Portal_freeze_keeps_traversal(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    portal_gpu_frames(&t);
    char *out = portal_gpu_run(&t, "portal.freeze on");
    test_str(out, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    ecs_set(t.world, t.camera, Position, {0, 1.6f, 15});
    portal_gpu_frames(&t);
    const PortalStatus *status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status != NULL);
    test_bool(status->frozen, true);
    test_assert(status->sector == ecs_lookup(t.world, "rooms.hall"));
    test_assert(status->current_sector == ecs_lookup(t.world, "rooms.side"));
    out = portal_gpu_run(&t, "portal");
    test_assert(strstr(out, "camera sector hall  [frozen]  now in side\n") != NULL);
    ecs_os_free(out);

    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    status = ecs_get(t.world, t.view, PortalStatus);
    test_bool(status->frozen, false);
    test_assert(status->sector == ecs_lookup(t.world, "rooms.side"));

    portal_gpu_fini(&t);
}

void Portal_freeze_ignores_doors(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    portal_gpu_frames(&t);
    const PortalStatus *status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status != NULL);
    int32_t entries = status->entries;
    int32_t closed = status->portals_closed;

    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    ecs_entity_t door = ecs_lookup(t.world, "rooms.hall_side");
    test_assert(door != 0);
    PortalCover *portal = ecs_get_mut(t.world, door, PortalCover);
    portal->open = 0;
    ecs_modified(t.world, door, PortalCover);
    portal_gpu_frames(&t);

    status = ecs_get(t.world, t.view, PortalStatus);
    test_bool(status->frozen, true);
    test_int(status->entries, entries);
    test_int(status->portals_closed, closed);

    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    status = ecs_get(t.world, t.view, PortalStatus);
    test_bool(status->frozen, false);
    test_int(status->portals_closed, closed + 1);
    test_assert(status->entries < entries);

    portal_gpu_fini(&t);
}

void Portal_commands_use_window_view(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    ecs_entity_t screen = ecs_entity(t.world, { .name = "screen" });
    ecs_entity_t texture = ecs_entity(t.world, { .name = "texture", .parent = screen });
    ecs_entity_t views = ecs_entity(t.world, { .name = "views", .parent = screen });
    ecs_entity_t view = ecs_entity(t.world, { .name = "view", .parent = views });
    ecs_set(t.world, view, View, {
        .camera = t.camera,
        .order = -1,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .culling = {.enabled = true, .portals = true}
    });
    ecs_set(t.world, screen, Surface, {
        .width = 32, .height = 32, .resolution_scale = 1,
        .texture = texture, .view_root = views});
    portal_gpu_frames(&t);

    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    test_bool(ecs_get(t.world, t.view, View)->culling.freeze_portals, true);
    test_bool(ecs_get(t.world, view, View)->culling.freeze_portals, false);

    out = portal_gpu_run(&t, "portal");
    test_assert(strstr(out, "portal view main_view") != NULL);
    ecs_os_free(out);

    portal_gpu_fini(&t);
}

void Portal_freeze_draws_frustum(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    portal_gpu_frames(&t);
    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    ecs_set(t.world, t.camera, Position, {0, 1.6f, 0});
    int32_t frozen = portal_gpu_count(&t);

    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    int32_t live = portal_gpu_count(&t);

    test_assert(frozen > live + 20);

    portal_gpu_fini(&t);
}

void Portal_freeze_draws_unseen_sectors(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    portal_gpu_frames(&t);
    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    /* Above the vault, looking down: the hall the camera froze in never reached it */
    ecs_set(t.world, t.camera, Position, {20, 12, 5});
    ecs_set(t.world, t.camera, Rotation, {-GLM_PI_2f, 0, 0});
    int32_t base = portal_gpu_count(&t);

    out = portal_gpu_run(&t, "portal.sectors on");
    ecs_os_free(out);
    int32_t sectors = portal_gpu_count(&t);
    test_assert(sectors > base + 20);

    out = portal_gpu_run(&t, "portal.sectors off");
    ecs_os_free(out);
    out = portal_gpu_run(&t, "portal.lines on");
    ecs_os_free(out);
    test_assert(portal_gpu_count(&t) > base + 10);

    /* A live traversal from up here does not reach the vault: it draws neither */
    out = portal_gpu_run(&t, "portal.lines off");
    ecs_os_free(out);
    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    base = portal_gpu_count(&t);
    out = portal_gpu_run(&t, "portal.sectors on");
    ecs_os_free(out);
    test_int(portal_gpu_count(&t), base);

    portal_gpu_fini(&t);
}

void Portal_freeze_without_culling(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    char *out = portal_gpu_run(&t, "portal.cull off");
    ecs_os_free(out);
    out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    ecs_set(t.world, t.camera, Position, {0, 1.6f, 15});
    portal_gpu_frames(&t);
    const PortalStatus *status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status != NULL);
    test_bool(status->frozen, true);
    test_bool(status->culling, false);
    test_assert(status->sector == ecs_lookup(t.world, "rooms.hall"));

    portal_gpu_fini(&t);
}

void Portal_freeze_keeps_lights_of_unseen_sectors_off(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);
    ecs_world_t *world = t.world;

    View *view = ecs_get_mut(world, t.view, View);
    view->lighting.enabled = true;
    ecs_modified(world, t.view, View);
    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    ecs_entity_t sun = ecs_entity(world, { .name = "sun" });
    ecs_set(world, sun, DirectionalLight, {.intensity = 0});

    // A post through the south wall of the vault, outdoors while frozen, and a lamp of the
    // vault in front of it
    ecs_entity_t post = ecs_entity(world, { .name = "post" });
    ecs_set(world, post, Position, {20, 1.5f, 0});
    ecs_set(world, post, Box, {2, 3, 1});
    ecs_set(world, post, Rgb, {128, 128, 128});
    ecs_set(world, post, PbrMaterial, {.metallic = 0, .roughness = 1});

    ecs_entity_t lamp = ecs_entity(world, { .name = "lamp" });
    ecs_set(world, lamp, Position, {20, 1.5f, 3});
    ecs_set(world, lamp, PointLight, {.intensity = 6, .range = 10});
    ecs_add_pair(world, lamp, InSector, ecs_lookup(world, "rooms.vault"));

    // Freeze outdoors, looking away from the rooms: the traversal sees the outdoors only
    ecs_set(world, t.camera, Position, {0, 1.6f, -10});
    ecs_set(world, t.camera, Rotation, {0, 0, 0});
    portal_gpu_frames(&t);
    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    // Stand in the vault facing the post, which the frozen traversal draws with the outdoors
    ecs_set(world, t.camera, Position, {20, 1.6f, 2});
    float frozen = portal_gpu_brightness(&t);

    ecs_set(world, lamp, PointLight, {.intensity = 0, .range = 10});
    float dark = portal_gpu_brightness(&t);

    // Live in the vault, with the post owned by the vault, the lamp lights it
    ecs_set(world, lamp, PointLight, {.intensity = 6, .range = 10});
    ecs_add_pair(world, post, InSector, ecs_lookup(world, "rooms.vault"));
    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    float live = portal_gpu_brightness(&t);

    test_assert(live > dark + 20);
    test_assert(frozen < dark + 2);

    portal_gpu_fini(&t);
}

void Portal_owned_shape_hidden_when_sector_unseen(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);
    ecs_world_t *world = t.world;

    // A crate of the vault in front of the camera, standing in the vault
    ecs_entity_t crate = ecs_entity(world, { .name = "crate" });
    ecs_set(world, crate, Position, {20, 1.5f, 1});
    ecs_set(world, crate, Box, {2, 2, 1});
    ecs_set(world, crate, Rgb, {200, 200, 200});
    ecs_add_pair(world, crate, InSector, ecs_lookup(world, "rooms.vault"));

    // Freeze outdoors, looking away from the rooms: the traversal sees the outdoors only
    ecs_set(world, t.camera, Position, {0, 1.6f, -10});
    ecs_set(world, t.camera, Rotation, {0, 0, 0});
    portal_gpu_frames(&t);
    char *out = portal_gpu_run(&t, "portal.freeze on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    // In the vault facing the crate: its sector is not seen, so it is not drawn
    ecs_set(world, t.camera, Position, {20, 1.6f, 4});
    int32_t owned = portal_gpu_count(&t);

    // Unowned it is outdoors, which the frozen traversal sees
    ecs_remove_pair(world, crate, InSector, EcsWildcard);
    int32_t unowned = portal_gpu_count(&t);

    // Owned by the vault again and seen live from the vault
    ecs_add_pair(world, crate, InSector, ecs_lookup(world, "rooms.vault"));
    out = portal_gpu_run(&t, "portal.freeze off");
    ecs_os_free(out);
    int32_t live = portal_gpu_count(&t);

    test_assert(unowned > owned + 100);
    test_assert(live > owned + 100);

    portal_gpu_fini(&t);
}

void Portal_unseen_sector_skips_batch(void) {
    // command/portal: the batch of a sector that the traversal does not see is skipped as a
    // whole, while the same batch owned by the sector of the camera is culled by instance
    portal_gpu_t t;
    portal_gpu_init(&t);
    ecs_world_t *world = t.world;
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");
    ecs_entity_t vault = ecs_lookup(world, "rooms.vault");
    test_assert(hall != 0);
    test_assert(vault != 0);

    // A crate in the hall in front of the camera, a batch of its own
    ecs_entity_t crate = ecs_entity(world, { .name = "crate" });
    ecs_set(world, crate, Position, {0, 1.5f, 7});
    ecs_set(world, crate, Box, {1, 1, 1});
    ecs_set(world, crate, Rgb, {200, 200, 200});
    ecs_add_pair(world, crate, InSector, hall);
    int32_t seen = portal_gpu_skipped(&t, -1);
    test_assert(seen >= 0);

    // Owned by the vault, which the hall does not see
    ecs_remove_pair(world, crate, InSector, EcsWildcard);
    ecs_add_pair(world, crate, InSector, vault);
    test_int(portal_gpu_skipped(&t, seen + 1), seen + 1);

    // Owned by the hall again
    ecs_remove_pair(world, crate, InSector, EcsWildcard);
    ecs_add_pair(world, crate, InSector, hall);
    test_int(portal_gpu_skipped(&t, seen), seen);

    portal_gpu_fini(&t);
}

void Portal_sunless_sector_skips_casters(void) {
    // command/portal: the sun cascades of a view that does not see the outdoors skip the casters
    // of a sector the sun does not light, but keep them once the view sees the outdoors
    portal_gpu_t t;
    portal_gpu_init(&t);
    ecs_world_t *world = t.world;
    ecs_entity_t hall = ecs_lookup(world, "rooms.hall");
    ecs_entity_t vault = ecs_lookup(world, "rooms.vault");
    test_assert(hall != 0);
    test_assert(vault != 0);

    View *view = ecs_get_mut(world, t.view, View);
    view->lighting.enabled = true;
    view->shadows = (ShadowSettings){.enabled = true, .cascades = 2, .resolution = 512,
        .max_distance = 50, .filter_size = 1};
    ecs_modified(world, t.view, View);

    // A sun toward -z that shines into the hall through its entry
    ecs_entity_t sun = ecs_entity(world, { .name = "sun" });
    ecs_set(world, sun, Rotation, {(float)GLM_PI_4, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});

    // A crate in the hall in front of the camera, a batch of its own
    ecs_entity_t crate = ecs_entity(world, { .name = "crate" });
    ecs_set(world, crate, Position, {0, 1.5f, 7});
    ecs_set(world, crate, Box, {1, 1, 1});
    ecs_set(world, crate, Rgb, {200, 200, 200});
    // The cascades cache static casters and only test dynamic ones in every frame
    ecs_add(world, crate, DynamicTransform);
    ecs_add_pair(world, crate, InSector, hall);
    int32_t lit = portal_gpu_casters_skipped(&t);
    test_assert(lit >= 0);

    // Owned by the vault, which the sun does not reach
    ecs_remove_pair(world, crate, InSector, EcsWildcard);
    ecs_add_pair(world, crate, InSector, vault);
    test_assert(portal_gpu_casters_skipped(&t) > lit);

    // Facing the entry the view sees the outdoors, whose ground every sector shadows
    ecs_set(world, t.camera, Rotation, {0, 0, 0});
    int32_t outdoors = portal_gpu_casters_skipped(&t);
    ecs_remove_pair(world, crate, InSector, EcsWildcard);
    ecs_add_pair(world, crate, InSector, hall);
    test_int(portal_gpu_casters_skipped(&t), outdoors);

    portal_gpu_fini(&t);
}

void Portal_unseen_outdoors_skips_sky(void) {
    // command/portal: a view that faces the entry renders the sky view LUT and draws the
    // environment background, and once it turns away from the outdoors renders neither
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_atmosphere(&t, false);

    ecs_set(t.world, t.camera, Rotation, {0, 0, 0});
    box_render_gpu_stats_t outdoors = portal_gpu_sky(&t);
    test_assert(outdoors.count.sky_views > 0);
    test_assert(outdoors.count.backgrounds > 0);

    ecs_set(t.world, t.camera, Rotation, {0, GLM_PIf, 0});
    box_render_gpu_stats_t indoors = portal_gpu_sky(&t);
    test_int(indoors.count.sky_views, 0);
    test_int(indoors.count.backgrounds, 0);


    portal_gpu_fini(&t);
}

void Portal_unseen_outdoors_keeps_aerial_sky(void) {
    // command/portal: the aerial perspective of the surfaces indoors reads the sky view LUT, so a
    // view with it keeps the LUT where it does not see the outdoors
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_atmosphere(&t, true);

    box_render_gpu_stats_t indoors = portal_gpu_sky(&t);
    test_assert(indoors.count.sky_views > 0);
    test_int(indoors.count.backgrounds, 0);

    portal_gpu_fini(&t);
}

void Portal_lines_are_drawn(void) {

    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    portal_gpu_frames(&t);
    int32_t base = portal_gpu_count(&t);

    char *out = portal_gpu_run(&t, "portal.lines on");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    test_assert(portal_gpu_count(&t) > base + 20);

    out = portal_gpu_run(&t, "portal.lines off");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    test_int(portal_gpu_count(&t), base);

    portal_gpu_fini(&t);
}

void Portal_lines_without_culling(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    char *out = portal_gpu_run(&t, "portal.cull off");
    test_str(out, "portal.cull off");
    ecs_os_free(out);
    out = portal_gpu_run(&t, "portal.lines on");
    ecs_os_free(out);
    portal_gpu_frames(&t);

    const PortalStatus *status = ecs_get(t.world, t.view, PortalStatus);
    test_assert(status != NULL);
    test_bool(status->culling, false);
    int32_t lit = portal_gpu_count(&t);

    out = portal_gpu_run(&t, "portal.lines off");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    test_assert(portal_gpu_count(&t) + 20 < lit);
    test_assert(!ecs_has(t.world, t.view, PortalStatus));
    out = portal_gpu_run(&t, "portal");
    test_assert(strstr(out, "no traversal") != NULL);
    ecs_os_free(out);

    portal_gpu_fini(&t);
}

void Portal_sectors_and_occluders_are_drawn(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);

    ecs_entity_t screen = ecs_entity(t.world, { .name = "rooms.screen" });
    ecs_set(t.world, screen, Position, {0, 1.5f, 6});
    ecs_add_id(t.world, screen, Occluder);
    ecs_set(t.world, screen, AreaRect, {.size = {1, 1}, .normal = {0, 0, -1}});
    portal_gpu_frames(&t);
    int32_t base = portal_gpu_count(&t);

    char *out = portal_gpu_run(&t, "portal.sectors on");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    int32_t sectors = portal_gpu_count(&t);
    test_assert(sectors > base + 20);

    out = portal_gpu_run(&t, "portal.sectors off");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    test_int(portal_gpu_count(&t), base);

    out = portal_gpu_run(&t, "portal.occluders on");
    test_str(out, "portal.occluders on");
    ecs_os_free(out);
    portal_gpu_frames(&t);
    test_assert(portal_gpu_count(&t) > base + 10);

    portal_gpu_fini(&t);
}

void Portal_capture_keeps_water_out_of_rooms(void) {
    // command/portal
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_flood(&t);

    int32_t outdoors = portal_gpu_water(&t, 0, -6, "portal_water_out.png");
    int32_t hall = portal_gpu_water(&t, 0, 5, "portal_water_hall.png");
    printf("water pixels: outdoors %d, hall %d\n", outdoors, hall);
    test_assert(outdoors > PORTAL_GPU_SIZE * PORTAL_GPU_SIZE / 2);
    test_int(hall, 0);

    portal_gpu_fini(&t);
}

/** Look into the hall from outdoors through its entry, capture it and check that the water
 * colors the pixels whose rays meet it outdoors and none of those that meet it in the hall.
 *
 * @param t The world
 * @param camera The camera
 * @param file Name of the PNG in the temporary folder of the app
 */
static void portal_gpu_entry_dry(
    portal_gpu_t *t,
    ecs_entity_t camera,
    const char *file)
{
    vec3 at = {0, 2.2f, -4};
    int32_t rays[PortalGpuRays] = {0};
    int32_t water[PortalGpuRays] = {0};

    portal_gpu_water_at(t, camera, at, -0.3f, GLM_PIf, file, rays, water);
    printf("%s: hall %d of %d wet, outdoors %d of %d wet\n", file, water[PortalGpuRayHall],
        rays[PortalGpuRayHall], water[PortalGpuRayOutdoors], rays[PortalGpuRayOutdoors]);
    test_assert(rays[PortalGpuRayHall] > 200);
    test_assert(rays[PortalGpuRayOutdoors] > 1000);
    test_int(water[PortalGpuRayHall], 0);
    test_assert(water[PortalGpuRayOutdoors] * 10 > rays[PortalGpuRayOutdoors] * 9);
}

void Portal_bare_camera_capture_keeps_water_out_of_rooms(void) {
    // command/portal: a camera that no view renders sees through the portals itself, so its
    // capture keeps the water out of the hall, seen from outdoors through the entry, as the
    // capture of a view does
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_flood(&t);
    ecs_entity_t bare = ecs_entity(t.world, { .name = "bare" });
    ecs_set(t.world, bare, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});

    portal_gpu_entry_dry(&t, t.camera, "portal_water_view_entry.png");
    portal_gpu_entry_dry(&t, bare, "portal_water_bare_entry.png");

    vec3 above = {0, 2.5f, 5};
    test_int(portal_gpu_water_at(&t, bare, above, -1.2f, 0, "portal_water_bare_hall.png", NULL,
        NULL), 0);

    portal_gpu_fini(&t);
}

/** A color a test counts the pixels of */
typedef enum portal_gpu_hue_t {
    PortalGpuRed,           /**< Red well above green and blue */
    PortalGpuGreen,         /**< Green well above red and blue */
    PortalGpuBlue           /**< Blue well above red and green */
} portal_gpu_hue_t;

/** A rectangle of pixels of the capture, rows from the top */
typedef struct portal_gpu_rect_t {
    int32_t x0;             /**< First column */
    int32_t y0;             /**< First row */
    int32_t x1;             /**< Column past the last */
    int32_t y1;             /**< Row past the last */
} portal_gpu_rect_t;

/** Check whether a pixel has a hue.
 *
 * @param px The pixel, RGBA
 * @param hue The hue
 * @return Whether its brightest channel is the one of the hue, well above the others
 */
static bool portal_gpu_is(
    const unsigned char *px,
    portal_gpu_hue_t hue)
{
    int32_t r = px[0], g = px[1], b = px[2];
    bool result = false;

    if (hue == PortalGpuRed) {
        result = r > 60 && r > g * 2 + 30 && r > b * 2 + 30;
    } else if (hue == PortalGpuGreen) {
        result = g > 60 && g > r * 2 + 30 && g > b * 2 + 30;
    } else {
        result = b > 60 && b > r * 2 + 30 && b > g * 2 + 30;
    }

    return result;
}

/** Render the view twice, so the pipelines it asks for exist, and count the pixels of a hue in
 * rectangles of its image.
 *
 * @param t The world
 * @param hue The hue
 * @param rects The rectangles
 * @param count Rectangles
 * @param out Receives per rectangle its pixels of the hue
 */
static void portal_gpu_hues(
    portal_gpu_t *t,
    portal_gpu_hue_t hue,
    const portal_gpu_rect_t *rects,
    int32_t count,
    int32_t *out)
{
    int w = 0, h = 0, n = 0;
    int32_t i, x, y;

    portal_gpu_frames(t);
    portal_gpu_frames(t);
    box_render_sync(t->world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(t->world, AppStatus)->tmp_dir,
        PORTAL_GPU_FILE);
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, PORTAL_GPU_SIZE);
    test_int(h, PORTAL_GPU_SIZE);

    for (i = 0; i < count; i ++) {
        const portal_gpu_rect_t *r = &rects[i];

        out[i] = 0;
        for (y = r->y0; y < r->y1; y ++) {
            for (x = r->x0; x < r->x1; x ++) {
                out[i] += portal_gpu_is(&px[(y * w + x) * 4], hue);
            }
        }
    }

    stbi_image_free(px);
    ecs_os_free(path);
}

/** Lay a red outdoor slab through the entry of the hall, from y 0.1 to 0.3, z -10 to 8, and
 * place the camera in the hall at z 4, eye height 1, looking at the entry.
 *
 * Seen from the camera the entry spans columns 36 to 92 and rows 25 to 92 of the capture; the
 * slab beyond the entry shows in its rows 70 to 83, the slab in the hall below and beside it.
 *
 * @param t The world
 * @param lit Whether the view is lit, so it draws a depth prepass
 */
static void portal_gpu_slab(
    portal_gpu_t *t,
    bool lit)
{
    ecs_world_t *world = t->world;

    if (lit) {
        View *view = ecs_get_mut(world, t->view, View);
        view->lighting.enabled = true;
        ecs_modified(world, t->view, View);
        ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255},
            .ground = {255, 255, 255}, .intensity = 1});
    }

    ecs_entity_t slab = ecs_entity(world, { .name = "slab" });
    ecs_set(world, slab, Position, {0, 0.2f, -1});
    ecs_set(world, slab, Box, {8, 0.2f, 18});
    ecs_set(world, slab, Rgb, {255, 0, 0});
    ecs_set(world, slab, PbrMaterial, {.metallic = 0, .roughness = 1});

    ecs_set(world, t->camera, Position, {0, 1, 4});
    ecs_set(world, t->camera, Rotation, {0, 0, 0});
}

/** Check that the outdoor slab shows through the entry and nowhere beside it.
 *
 * @param lit Whether the view is lit, so it draws a depth prepass
 */
static void portal_gpu_slab_through_entry(
    bool lit)
{
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_slab(&t, lit);

    portal_gpu_rect_t rects[3] = {
        {.x0 = 0, .y0 = 60, .x1 = 30, .y1 = PORTAL_GPU_SIZE},
        {.x0 = 98, .y0 = 60, .x1 = PORTAL_GPU_SIZE, .y1 = PORTAL_GPU_SIZE},
        {.x0 = 44, .y0 = 71, .x1 = 84, .y1 = 82}
    };
    int32_t red[3];
    portal_gpu_hues(&t, PortalGpuRed, rects, 3, red);
    printf("slab pixels: left %d, right %d, through the entry %d of %d\n", red[0], red[1],
        red[2], 40 * 11);

    test_int(red[0], 0);
    test_int(red[1], 0);
    test_assert(red[2] > 40 * 11 * 9 / 10);

    portal_gpu_fini(&t);
}

void Portal_outdoors_drawn_only_through_portal(void) {
    // command/portal: an outdoor slab that runs from outdoors into the hall is drawn from the
    // hall only where its pixels are seen through the entry, not in the hall beside it
    portal_gpu_slab_through_entry(false);
}

void Portal_outdoors_drawn_only_through_portal_lit(void) {
    // command/portal: the same with a lit view, whose depth prepass draws the hall, then the
    // mark of the entry, then the outdoors
    portal_gpu_slab_through_entry(true);
}

/** Check that a blue box of the hall between the camera and the entry keeps its pixels in
 * front of the entry, and the slab shows beside it through the entry. The box glows, as the
 * outdoor ambient does not light the hall.
 *
 * @param lit Whether the view is lit, so it draws a depth prepass
 */
static void portal_gpu_box_over_entry(
    bool lit)
{
    portal_gpu_t t;
    portal_gpu_init(&t);
    portal_gpu_slab(&t, lit);

    ecs_entity_t box = ecs_entity(t.world, { .name = "crate" });
    ecs_set(t.world, box, Position, {0, 0.6f, 2});
    ecs_set(t.world, box, Box, {0.6f, 0.6f, 0.1f});
    ecs_set(t.world, box, Rgb, {0, 0, 255});
    ecs_set(t.world, box, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_set(t.world, box, Emissive, {.strength = 1, .color = {0, 0, 255}});
    ecs_add_pair(t.world, box, InSector, ecs_lookup(t.world, "rooms.hall"));

    portal_gpu_rect_t rects[2] = {
        {.x0 = 52, .y0 = 72, .x1 = 76, .y1 = 82},
        {.x0 = 44, .y0 = 71, .x1 = 84, .y1 = 82}
    };
    int32_t blue[2], red[2];
    portal_gpu_hues(&t, PortalGpuBlue, rects, 2, blue);
    portal_gpu_hues(&t, PortalGpuRed, rects, 2, red);
    printf("lit %d: box over the entry %d of %d, slab beside it %d\n", lit, blue[0],
        24 * 10, red[1]);

    test_int(blue[0], 24 * 10);
    test_int(red[0], 0);
    test_assert(red[1] > 50);

    portal_gpu_fini(&t);
}

void Portal_room_shape_covers_portal(void) {
    // command/portal: the mark of the entry does not take over the pixels of a shape of the
    // hall in front of it, with and without a depth prepass
    portal_gpu_box_over_entry(false);
    portal_gpu_box_over_entry(true);
}

/** Check that the outdoors, seen from the room of test/assets/portal/annex.flecs through its
 * door and one level further through the annex and its window, shows through both and nowhere
 * else: a red outdoor slab runs through the room, the outdoors and the annex at y 0.1 to 0.3,
 * a green outdoor box stands behind the window.
 *
 * The camera stands in the room at x -4, z 5, eye height 1.2, and looks along +x. The door spans
 * columns 15 to 39 and rows 49 to 79 of the capture, the inner door columns 89 to 113, the
 * window columns 93 to 105 and rows 57 to 71.
 *
 * @param lit Whether the view is lit, so it draws a depth prepass
 */
static void portal_gpu_two_chains(
    bool lit)
{
    portal_gpu_t t;
    portal_gpu_init_from(&t, "test/assets/portal/annex.flecs");
    ecs_world_t *world = t.world;

    if (lit) {
        View *view = ecs_get_mut(world, t.view, View);
        view->lighting.enabled = true;
        ecs_modified(world, t.view, View);
        ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255},
            .ground = {255, 255, 255}, .intensity = 1});
    }

    ecs_entity_t slab = ecs_entity(world, { .name = "slab" });
    ecs_set(world, slab, Position, {10, 0.2f, 0});
    ecs_set(world, slab, Box, {30, 0.2f, 30});
    ecs_set(world, slab, Rgb, {255, 0, 0});
    ecs_set(world, slab, PbrMaterial, {.metallic = 0, .roughness = 1});

    ecs_entity_t post = ecs_entity(world, { .name = "post" });
    ecs_set(world, post, Position, {20, 1.2f, 11});
    ecs_set(world, post, Box, {1, 2.4f, 4});
    ecs_set(world, post, Rgb, {0, 255, 0});
    ecs_set(world, post, PbrMaterial, {.metallic = 0, .roughness = 1});

    ecs_set(world, t.camera, Position, {-4, 1.2f, 5});
    ecs_set(world, t.camera, Rotation, {0, -GLM_PI_2f, 0});

    portal_gpu_rect_t rects[4] = {
        {.x0 = 0, .y0 = 82, .x1 = 12, .y1 = PORTAL_GPU_SIZE},
        {.x0 = 42, .y0 = 66, .x1 = 86, .y1 = PORTAL_GPU_SIZE},
        {.x0 = 89, .y0 = 72, .x1 = 113, .y1 = 79},
        {.x0 = 18, .y0 = 69, .x1 = 37, .y1 = 75}
    };
    portal_gpu_rect_t window = {.x0 = 94, .y0 = 59, .x1 = 102, .y1 = 67};
    int32_t red[4], green = 0;
    portal_gpu_hues(&t, PortalGpuRed, rects, 4, red);
    portal_gpu_hues(&t, PortalGpuGreen, &window, 1, &green);
    printf("lit %d: slab in the room %d and %d, in the annex %d, through the door %d of %d, "
        "post through the window %d of %d\n", lit, red[0], red[1], red[2], red[3], 19 * 6,
        green, 8 * 8);

    test_int(red[0], 0);
    test_int(red[1], 0);
    test_int(red[2], 0);
    test_assert(red[3] * 10 > 19 * 6 * 9);
    test_assert(green * 10 > 8 * 8 * 9);

    portal_gpu_fini(&t);
}

void Portal_outdoors_through_two_levels(void) {
    // command/portal: the outdoors seen from a room through its door and, one portal further,
    // through a window of the next room shows through both and is not drawn in either room,
    // with and without a depth prepass
    portal_gpu_two_chains(false);
    portal_gpu_two_chains(true);
}

/** Check that the blue frame of the window of test/assets/portal/porch.flecs, seen from the
 * outdoors through the door of the room, shows in front of the red back wall of the room.
 *
 * The camera stands outdoors at z -2, eye height 1.5, and looks along +z through the door. The
 * frame bars span columns 42 to 50 and 78 to 86 and rows 52 to 76 of the capture.
 *
 * @param lit Whether the view is lit, so it draws a depth prepass
 */
static void portal_gpu_window_frame(
    bool lit)
{
    portal_gpu_t t;
    portal_gpu_init_from(&t, "test/assets/portal/porch.flecs");
    ecs_world_t *world = t.world;

    if (lit) {
        View *view = ecs_get_mut(world, t.view, View);
        view->lighting.enabled = true;
        ecs_modified(world, t.view, View);
    }

    ecs_set(world, t.camera, Position, {0, 1.5f, -2});
    ecs_set(world, t.camera, Rotation, {0, GLM_PIf, 0});

    portal_gpu_rect_t rects[2] = {
        {.x0 = 44, .y0 = 56, .x1 = 48, .y1 = 72},
        {.x0 = 80, .y0 = 56, .x1 = 84, .y1 = 72}
    };
    int32_t blue[2];
    portal_gpu_hues(&t, PortalGpuBlue, rects, 2, blue);
    printf("lit %d: frame bars %d and %d of %d\n", lit, blue[0], blue[1], 4 * 16);

    test_int(blue[0], 4 * 16);
    test_int(blue[1], 4 * 16);

    portal_gpu_fini(&t);
}

void Portal_window_frame_seen_through_door(void) {
    // command/portal: the frame of a window, a member of its room and the outdoors, seen from
    // the outdoors through the door of the room and drawn before the mark of the door, is drawn
    // again behind that mark, so the room does not paint over it, with and without a depth
    // prepass
    portal_gpu_window_frame(false);
    portal_gpu_window_frame(true);
}
