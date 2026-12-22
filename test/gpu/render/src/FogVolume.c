/**
 * @file FogVolume.c
 * @brief Tests for the fog volumes a view lights in its froxel grid and applies in its forward
 * pass: transmittance, scattered light, clipping to the depth, the camera inside and behind,
 * edges, rotation, sun shafts, the phase, the order of overlapping volumes, glass, orthographic
 * cameras, resizes, several views, the fog distance, the passes they add, the captures, which
 * do not see them, and the history of the grid from frame to frame; checked on PNG captures.
 *
 * A 64 pixel capture has a grid of 8 by 8 cells: hard faces of a box land on the depth slices of
 * the grid, so the expected transmittance of a box follows from the share of the sample points
 * of each slice in it (fv_grid_transmittance), and shapes in the fog are a cell or more across.
 *
 * Most cases run in a lit view without a sun, from a camera at the origin looking down -Z with a
 * 60 degree field of view, over black walls that show their emission. Volumes have hard edges
 * and white color unless a case sets them. A case that compares a scene with and without a
 * change renders both in one world, each capture a frame without the history of the grid.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "render.h"
#include "atmosphere.h"
#include "reflect.h"
#include "packet_probe.h"
#include "render_test.h"
#include "gpu_probes.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Edge of the square captures */
#define FV_SIZE (64)

/** Emission of the walls, display encoded */
#define FV_WALL (200)

/** Create a headless world that renders on the main thread, with a white ambient of an
 * intensity and no directional light, whose scene has none of the optional shader features.
 *
 * @param ambient Intensity of the white ambient
 * @return The world
 */
static ecs_world_t* fv_world(
    float ambient)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = ambient});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});

    return world;
}

/** Add a perspective camera at a position, turned about +Y.
 *
 * @param world The world
 * @param z Z of the camera
 * @param yaw Rotation about +Y, 0 looks down -Z
 * @return The camera
 */
static ecs_entity_t fv_camera(
    ecs_world_t *world,
    float z,
    float yaw)
{
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, z});
    ecs_set(world, camera, Rotation, {0, yaw, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});

    return camera;
}

/** Add an orthographic camera at z 10 looking down -Z that shows 16 units, 4 pixels a unit.
 *
 * @param world The world
 * @return The camera
 */
static ecs_entity_t fv_ortho(
    ecs_world_t *world)
{
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 16, .near_ = 0.1f,
        .far_ = 100});

    return camera;
}

/** Add a lit view of a camera that clears to black and draws every instance.
 *
 * @param world The world
 * @param camera The camera
 * @param fog Whether the view renders the fog volumes of its scene
 * @return The view
 */
static ecs_entity_t fv_view(
    ecs_world_t *world,
    ecs_entity_t camera,
    bool fog)
{
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true, .fog_volumes = fog}});

    return view;
}

/** Add a wall of black albedo that shows its gray emission, facing the camera.
 *
 * @param world The world
 * @param x X of its center
 * @param z Z of its center
 * @param size Width and height
 * @param gray Emission, display encoded
 * @return The wall
 */
static ecs_entity_t fv_wall(
    ecs_world_t *world,
    float x,
    float z,
    float size,
    uint8_t gray)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {x, 0, z});
    ecs_set(world, e, Box, {size, size, 0.2f});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {gray, gray, gray}});

    return e;
}

/** Add a white fog volume with hard edges.
 *
 * @param world The world
 * @param pos Center
 * @param extent Half size
 * @param density Extinction per unit
 * @param absorption Share of the extinction that is absorbed
 * @return The volume
 */
static ecs_entity_t fv_volume(
    ecs_world_t *world,
    const float pos[3],
    const float extent[3],
    float density,
    float absorption)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {pos[0], pos[1], pos[2]});
    ecs_add(world, e, FogVolume);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    glm_vec3_copy(ECS_CONST_CAST(float*, extent), f->extent);
    f->density = density;
    f->absorption = absorption;
    f->edge_fade = 0;
    ecs_modified(world, e, FogVolume);

    return e;
}

/** Add a surface that renders the views into a PNG.
 *
 * @param world The world
 * @param width Width in pixels
 * @param height Height in pixels
 * @param file Name of the PNG in the temporary directory
 * @return The surface
 */
static ecs_entity_t fv_surface(
    ecs_world_t *world,
    int32_t width,
    int32_t height,
    const char *file)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = width, .height = height,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});

    return e;
}

/** Run frames and read the counters of the GPU backend after them.
 *
 * @param world The world
 * @param count Frames to run
 * @return The counters, all 0 before the first frame with a surface
 */
static box_render_gpu_stats_t fv_frames(
    ecs_world_t *world,
    int32_t count)
{
    box_render_gpu_stats_t stats = {0};
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &stats) || !count, true);

    return stats;
}

/** Load a capture of the temporary directory.
 *
 * @param world The world
 * @param file Name of the PNG
 * @param width Expected width
 * @param height Expected height
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* fv_load(
    ecs_world_t *world,
    const char *file,
    int32_t width,
    int32_t height)
{
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, width);
    test_int(h, height);
    ecs_os_free(path);

    return px;
}

/** Views fv_still resets at most */
#define FV_VIEWS (8)

/** Add HistoryReset to every view, so the next frame samples each cell of the froxel grids at its
 * center alone, as without the history, where a test measures the fog of one frame.
 *
 * @param world The world
 */
static void fv_still(
    ecs_world_t *world)
{
    ecs_entity_t views[FV_VIEWS];
    int32_t i, count = 0;
    ecs_iter_t it = ecs_each(world, View);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count && count < FV_VIEWS; i ++) {
            views[count ++] = it.entities[i];
        }
    }

    for (i = 0; i < count; i ++) {
        ecs_add(world, views[i], HistoryReset);
    }
}

/** Render a frame without the history of the views into a square capture, without new device
 * errors, and load it. The first call adds the surface; the later calls of a world render into
 * it again, so they pass the same file.
 *
 * @param world The world
 * @param file Name of the PNG
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* fv_render(
    ecs_world_t *world,
    const char *file)
{
    box_render_gpu_stats_t before = fv_frames(world, 0), after;
    if (!ecs_count_id(world, ecs_id(Surface))) {
        fv_surface(world, FV_SIZE, FV_SIZE, file);
    }

    fv_still(world);
    after = fv_frames(world, 1);
    test_int(after.count.errors, before.count.errors);

    return fv_load(world, file, FV_SIZE, FV_SIZE);
}

/** Convert a display encoded byte to linear light.
 *
 * @param c The byte
 * @return The linear value
 */
static float fv_lin(
    int32_t c)
{
    float v = (float)c / 255.0f;

    return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
}

/** Convert linear light to a display encoded byte.
 *
 * @param lin The linear value
 * @return The byte
 */
static int32_t fv_srgb(
    float lin)
{
    lin = lin < 0.0f ? 0.0f : (lin > 1.0f ? 1.0f : lin);
    float v = lin <= 0.0031308f ? lin * 12.92f : 1.055f * powf(lin, 1.0f / 2.4f) - 0.055f;

    return (int32_t)(v * 255.0f + 0.5f);
}

/** Get a pixel of a square capture.
 *
 * @param px The pixels
 * @param x Column
 * @param y Row
 * @return The pixel, RGBA
 */
static const unsigned char* fv_px(
    const unsigned char *px,
    int32_t x,
    int32_t y)
{
    return &px[(y * FV_SIZE + x) * 4];
}

/** Check the channels of a gray pixel against an expected value.
 *
 * @param p The pixel
 * @param want Expected value of every channel
 * @param tolerance Largest difference per channel
 */
static void fv_expect(
    const unsigned char *p,
    int32_t want,
    int32_t tolerance)
{
    int32_t c;
    for (c = 0; c < 3; c ++) {
        if (abs((int32_t)p[c] - want) > tolerance) {
            printf("channel %d: got %d, want %d (pixel %d %d %d)\n", c, p[c], want,
                p[0], p[1], p[2]);
        }

        test_assert(abs((int32_t)p[c] - want) <= tolerance);
    }
}

/** Near plane of the cameras of the cases */
#define FV_NEAR (0.1f)

/** Get the view depth at a share of the depth of a froxel grid, froxel_depth of froxel.wgsl:
 * exponential from the near plane for a perspective camera (BOX_FROXEL_EXPONENT), linear for an
 * orthographic one.
 *
 * @param share Share of the depth of the grid, 0 at the near plane and 1 at its far end
 * @param near_ View depth of the near plane
 * @param far_ View depth of the far end of the grid, near_ plus the fog distance
 * @param ortho Whether the camera is orthographic
 * @return The view depth
 */
static float fv_froxel_depth(
    float share,
    float near_,
    float far_,
    bool ortho)
{
    float x = share;
    if (!ortho) {
        x = (exp2f((float)BOX_FROXEL_EXPONENT * share) - 1.0f) /
            (exp2f((float)BOX_FROXEL_EXPONENT) - 1.0f);
    }

    return near_ + (far_ - near_) * x;
}

/** Get the share of the depth of a froxel grid of a view depth, the inverse of
 * fv_froxel_depth, clamped to 0..1; froxel_share of froxel.wgsl.
 *
 * @param depth The view depth
 * @param near_ View depth of the near plane
 * @param far_ View depth of the far end of the grid
 * @param ortho Whether the camera is orthographic
 * @return The share
 */
static float fv_froxel_share(
    float depth,
    float near_,
    float far_,
    bool ortho)
{
    float x = glm_clamp((depth - near_) / glm_max(far_ - near_, 1e-6f), 0.0f, 1.0f);
    if (!ortho) {
        x = log2f(1.0f + x * (exp2f((float)BOX_FROXEL_EXPONENT) - 1.0f)) /
            (float)BOX_FROXEL_EXPONENT;
    }

    return x;
}

/** Transmittance the froxel grid of a view gives at a view depth through the middle of the
 * image, for an absorbing volume with hard faces between two view depths.
 *
 * Each slice absorbs over its thickness times the share of its BOX_FROXEL_SAMPLES points in the
 * volume, accumulated to their far sides and interpolated as froxel_uvw of froxel.wgsl does.
 *
 * @param density Extinction per unit of the volume, times the length of the ray per unit of
 * view depth for a ray at an angle
 * @param z0 View depth of the near face of the volume
 * @param z1 View depth of the far face of the volume
 * @param depth View depth of the pixel, 0 or less for a pixel without depth
 * @param ortho Whether the camera is orthographic
 * @param distance LightSettings.fog_distance of the view
 * @return The transmittance
 */
static float fv_grid_transmittance(
    float density,
    float z0,
    float z1,
    float depth,
    bool ortho,
    float distance)
{
    const int32_t n = BOX_FROXEL_SLICES;
    const float far_ = FV_NEAR + distance;
    float t[BOX_FROXEL_SLICES], tau = 0, result;
    int32_t k;
    for (k = 0; k < n; k ++) {
        float lo = fv_froxel_depth((float)k / n, FV_NEAR, far_, ortho);
        float hi = fv_froxel_depth((float)(k + 1) / n, FV_NEAR, far_, ortho);
        int32_t j, inside = 0;
        for (j = 0; j < BOX_FROXEL_SAMPLES; j ++) {
            float c = lo + (hi - lo) * ((float)j + 0.5f) / BOX_FROXEL_SAMPLES;
            inside += c > z0 && c < z1;
        }

        tau += density * (hi - lo) * (float)inside / BOX_FROXEL_SAMPLES;

        t[k] = expf(-tau);
    }

    float share = depth > 0
        ? fv_froxel_share(depth, FV_NEAR, far_, ortho) * (float)n
        : (float)n;
    if (share <= 1) {
        result = 1 + (t[0] - 1) * share;
    } else {
        float i = share - 1;
        int32_t k0 = (int32_t)floorf(i);
        result = k0 >= n - 1 ? t[n - 1] : t[k0] + (t[k0 + 1] - t[k0]) * (i - (float)k0);
    }

    return result;
}

/** Shadow settings of the views of the sun cases: two cascades over 60 units */
static const ShadowSettings fv_shadows = {
    .enabled = true, .cascades = 2, .resolution = 1024, .max_distance = 60,
    .split_lambda = 0.7f, .depth_bias = 2, .normal_offset = 2, .filter_size = 3,
    .fade = 0.2f, .blend = 0.1f
};

/** Add a clear transmissive panel 0.2 thick facing the camera: black albedo with a gray
 * emission, ior 1, no thickness and no absorption, so it adds its emission to what it shows.
 *
 * @param world The world
 * @param z Z of its center
 * @param size Width and height
 * @param gray Emission, display encoded
 * @return The panel
 */
static ecs_entity_t fv_glass_panel(
    ecs_world_t *world,
    float z,
    float size,
    uint8_t gray)
{
    ecs_entity_t e = fv_wall(world, 0, z, size, gray);
    ecs_set(world, e, Rgb, {255, 255, 255});
    ecs_set(world, e, PbrMaterial, {.metallic = 0, .roughness = 0});
    ecs_set(world, e, Transmission, {.transmission_factor = 1, .ior = 1,
        .thickness_factor = 0, .attenuation_distance = 1e10f,
        .attenuation_color = {255, 255, 255}});

    return e;
}

/** Add a blended panel 0.2 thick facing the camera: black albedo with a gray emission, drawn at
 * opacity 0.5.
 *
 * @param world The world
 * @param z Z of its center
 * @param size Width and height
 * @param gray Emission, display encoded
 * @return The panel
 */
static ecs_entity_t fv_blended_panel(
    ecs_world_t *world,
    float z,
    float size,
    uint8_t gray)
{
    ecs_entity_t e = fv_wall(world, 0, z, size, gray);
    ecs_set(world, e, Opacity, {0.5f});

    return e;
}

/** Add an additive or alpha pool of gray particles at rest in a box around z -10, all of them
 * emitted in the first frame.
 *
 * @param world The world
 * @param blend The ParticleBlend
 * @return The emitter
 */
static ecs_entity_t fv_particles(
    ecs_world_t *world,
    ParticleBlend blend)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, -10});
    ecs_add(world, e, ParticleEmitter);
    ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
    p->rate = 24000;
    p->max = 200;
    p->shape = EmitterBox;
    glm_vec3_copy((vec3){2, 2, 0.5f}, p->extents);
    glm_vec3_zero(p->direction);
    p->lifetime = (ParticleRange){100, 100};
    p->size = (ParticleRange){0.6f, 0.6f};
    p->opacity = (ParticleRange){0.5f, 0.5f};
    p->color = (rgb){160, 160, 160};
    ecs_modified(world, e, ParticleEmitter);
    ecs_set(world, e, ParticleAppearance, {.blend = blend});

    return e;
}

/** Add a point light.
 *
 * @param world The world
 * @param pos Position
 * @param intensity Intensity
 * @param range Range
 * @param shadows Whether it casts shadows
 * @return The light
 */
static ecs_entity_t fv_point(
    ecs_world_t *world,
    const float pos[3],
    float intensity,
    float range,
    bool shadows)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {pos[0], pos[1], pos[2]});
    ecs_set(world, e, PointLight, {.intensity = intensity, .range = range,
        .shadows = shadows, .shadow_resolution = 512});

    return e;
}

/** Add a spot light shining straight down with an inner angle 5 degrees under its outer one.
 *
 * @param world The world
 * @param pos Position
 * @param intensity Intensity
 * @param range Range
 * @param outer Outer half angle in degrees
 * @param shadows Whether it casts shadows
 * @return The light
 */
static ecs_entity_t fv_spot(
    ecs_world_t *world,
    const float pos[3],
    float intensity,
    float range,
    float outer,
    bool shadows)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {pos[0], pos[1], pos[2]});
    ecs_set(world, e, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, e, SpotLight, {.intensity = intensity, .range = range,
        .inner_angle = outer - 5, .outer_angle = outer, .shadows = shadows,
        .shadow_resolution = 512});

    return e;
}

/** Turn on the shadows of a view, and the shadows of the spot and point lights of the scene.
 *
 * @param world The world
 * @param view The view
 */
static void fv_view_shadows(
    ecs_world_t *world,
    ecs_entity_t view)
{
    View *v = ecs_get_mut(world, view, View);
    v->shadows = fv_shadows;
    ecs_modified(world, view, View);
    ecs_singleton_set(world, Scene, {.punctual_shadows = true});
}

/** The passes a view spends on fog volumes, each counted over one frame: a view without volumes
 * draws the same pixels in as many forward passes with fog_volumes on or off; a volume ends the
 * forward pass once for its apply draw and lights the grid in dispatches of its own; a second,
 * overlapping volume, lights in the volumes and blended draws add no dispatch, and the blended
 * draws, which write no depth, no pass: they draw in the pass of the apply draw; with glass in
 * view an unbounded volume adds the passes and dispatches a bounded one does; and a view with
 * fog_volumes off draws neither and none of their fog. */
void FogVolume_pass_contract(void) {
    // fog_volume/draw
    const char *file = "fog_passes.png";
    ecs_world_t *world = fv_world(0.3f);
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    fv_view_shadows(world, view);
    ecs_singleton_set(world, Scene, {.punctual_shadows = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    fv_wall(world, 0, -20, 40, FV_WALL);
    ecs_entity_t cube = ecs_new(world);
    ecs_set(world, cube, Position, {1, 0, -8});
    ecs_set(world, cube, Box, {2, 2, 2});
    ecs_set(world, cube, Rgb, {180, 90, 40});

    unsigned char *on = fv_render(world, file);
    box_render_gpu_stats_t a = fv_frames(world, 0), b = fv_frames(world, 1);
    int32_t none = b.count.forward_passes - a.count.forward_passes;
    test_int(b.count.fog_volumes - a.count.fog_volumes, 0);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, 0);

    View *v = ecs_get_mut(world, view, View);
    v->lighting.fog_volumes = false;
    ecs_modified(world, view, View);
    unsigned char *off = fv_render(world, file);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, none);
    test_assert(!memcmp(on, off, FV_SIZE * FV_SIZE * 4));
    stbi_image_free(on);
    stbi_image_free(off);

    v = ecs_get_mut(world, view, View);
    v->lighting.fog_volumes = true;
    ecs_modified(world, view, View);
    ecs_entity_t first = fv_volume(world, (float[]){0, 0, -10}, (float[]){8, 8, 3}, 0.1f, 0);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    int32_t passes = b.count.forward_passes - a.count.forward_passes;
    int32_t draws = b.count.draws - a.count.draws;
    int32_t dispatches = b.count.fog_dispatches - a.count.fog_dispatches;
    printf("passes without a volume %d, with one %d, dispatches %d\n", none, passes, dispatches);
    test_int(passes, none + 1);
    test_assert(dispatches > 0);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 1);

    ecs_entity_t second = fv_volume(world, (float[]){1, 0, -9}, (float[]){6, 6, 3}, 0.1f, 0);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, passes);
    test_int(b.count.draws - a.count.draws, draws);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, dispatches);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 2);

    int32_t i;
    for (i = 0; i < 16; i ++) {
        float pos[3] = {(float)(i % 4) * 4 - 6, (float)(i / 4) * 2 - 3, -10};
        if (i % 2) {
            fv_spot(world, pos, GLM_PIf, 5, 30, i % 4 == 1);
        } else {
            fv_point(world, pos, GLM_PIf, 4, i % 8 == 0);
        }
    }

    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, passes);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, dispatches);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 2);

    ecs_entity_t panel = fv_blended_panel(world, -10, 3, FV_WALL);
    ecs_entity_t particles = fv_particles(world, ParticleAlpha);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, passes);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, dispatches);

    ecs_delete(world, first);
    ecs_delete(world, second);
    ecs_delete(world, panel);
    ecs_delete(world, particles);
    fv_glass_panel(world, -10, 3, 0);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    int32_t glass = b.count.forward_passes - a.count.forward_passes;
    test_int(b.count.fog_volumes - a.count.fog_volumes, 0);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, 0);

    ecs_entity_t bounded = fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    int32_t glass_fog = b.count.forward_passes - a.count.forward_passes;
    int32_t glass_dispatches = b.count.fog_dispatches - a.count.fog_dispatches;
    printf("passes with glass %d, with glass and a volume %d\n", glass, glass_fog);
    test_assert(glass_fog > glass);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 1);

    ecs_delete(world, bounded);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){1, 1, 1}, 0.05f, 1);
    ecs_get_mut(world, e, FogVolume)->shape = FogVolumeUnbounded;
    ecs_modified(world, e, FogVolume);
    fv_frames(world, 1);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, glass_fog);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, glass_dispatches);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 1);

    v = ecs_get_mut(world, view, View);
    v->lighting.fog_volumes = false;
    ecs_modified(world, view, View);
    unsigned char *px = fv_render(world, file);
    a = fv_frames(world, 0);
    b = fv_frames(world, 1);
    test_int(b.count.forward_passes - a.count.forward_passes, glass);
    test_int(b.count.fog_volumes - a.count.fog_volumes, 0);
    test_int(b.count.fog_dispatches - a.count.fog_dispatches, 0);
    test_int(b.count.errors, a.count.errors);
    fv_expect(fv_px(px, 4, 4), FV_WALL, 1);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A purely absorbing volume 4 units deep in front of a wall passes exp(-density * 4) of its
 * light, over the slices of the grid in it. */
void FogVolume_density_transmittance(void) {
    // fog_volume/march
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){20, 20, 2}, 0.2f, 1);
    unsigned char *px = fv_render(world, "fog_transmittance.png");
    int32_t want = fv_srgb(fv_lin(FV_WALL) *
        fv_grid_transmittance(0.2f, 8, 12, 19.9f, false, 100));
    test_assert(abs(want - fv_srgb(fv_lin(FV_WALL) * expf(-0.2f * 4.0f))) <= 12);
    fv_expect(fv_px(px, 32, 32), want, 4);
    fv_expect(fv_px(px, 40, 24), want, 6);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A very dense volume that scatters all it extinguishes, lit by a white ambient alone, shows
 * the ambient times its color. */
void FogVolume_scatter_albedo(void) {
    // fog_volume/march
    ecs_world_t *world = fv_world(0.5f);
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -10}, (float[]){20, 20, 2}, 20, 0);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->color = (rgb){255, 128, 64};
    ecs_modified(world, e, FogVolume);
    unsigned char *px = fv_render(world, "fog_albedo.png");
    const unsigned char *p = fv_px(px, 32, 32);
    test_assert(abs((int32_t)p[0] - fv_srgb(0.5f)) <= 4);
    test_assert(abs((int32_t)p[1] - fv_srgb(0.5f * fv_lin(128))) <= 4);
    test_assert(abs((int32_t)p[2] - fv_srgb(0.5f * fv_lin(64))) <= 4);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A box inside the volume is fogged over the part of the volume in front of it, less than a
 * box behind the volume, which is fogged over its whole depth. */
void FogVolume_clips_to_depth(void) {
    // fog_volume/depth
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 5, 4}, 0.3f, 1);
    fv_wall(world, -2, -10, 1.5f, FV_WALL);
    fv_wall(world, 4, -20, 3, FV_WALL);
    unsigned char *px = fv_render(world, "fog_depth.png");
    int32_t near_ = fv_px(px, 21, 32)[1], far_ = fv_px(px, 43, 32)[1];
    printf("inside %d, behind %d\n", near_, far_);
    test_assert(near_ > far_ + 20);
    test_assert(near_ < FV_WALL - 20);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A camera inside a volume sees it fog the wall over the distance from the camera to the
 * face of the box. */
void FogVolume_camera_inside(void) {
    // fog_volume/draw
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, 0}, (float[]){10, 10, 10}, 0.1f, 1);
    unsigned char *px = fv_render(world, "fog_inside.png");
    int32_t center = fv_px(px, 32, 32)[1];
    int32_t want = fv_srgb(fv_lin(FV_WALL) * expf(-0.1f * 10.0f));
    printf("camera inside: got %d, analytic %d\n", center, want);
    test_assert(abs(center - want) <= 12);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A volume behind the camera, whose bounding sphere reaches into the frustum but whose box does
 * not, is culled and draws nothing. */
void FogVolume_not_behind_camera(void) {
    // fog_volume/draw
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, 6}, (float[]){5, 5, 5}, 1, 1);
    unsigned char *px = fv_render(world, "fog_behind.png");
    fv_expect(fv_px(px, 32, 32), FV_WALL, 1);
    fv_expect(fv_px(px, 4, 4), FV_WALL, 1);
    fv_expect(fv_px(px, 60, 60), FV_WALL, 1);
    stbi_image_free(px);
    box_render_gpu_stats_t before = fv_frames(world, 0);
    box_render_gpu_stats_t after = fv_frames(world, 1);
    test_int(after.count.fog_volumes - before.count.fog_volumes, 0);

    ecs_fini(world);
}

/** With an edge fade the fog thins smoothly toward the faces of the box: the wall brightens
 * from the center of an orthographic view toward a face without a jump, and shows unfogged
 * beyond it. */
void FogVolume_edge_fade(void) {
    // fog_volume/edge
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){4, 4, 4}, 0.5f, 1);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->edge_fade = 2;
    ecs_modified(world, e, FogVolume);
    unsigned char *px = fv_render(world, "fog_edge.png");
    int32_t x, last = fv_px(px, 32, 32)[1];
    test_assert(last < FV_WALL - 60);
    for (x = 33; x < 48; x ++) {
        int32_t value = fv_px(px, x, 32)[1];
        test_assert(value >= last - 2);
        test_assert(value - last < 60);
        last = value;
    }

    test_assert(fv_px(px, 46, 32)[1] > fv_px(px, 32, 32)[1] + 40);
    fv_expect(fv_px(px, 52, 32), FV_WALL, 1);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A long box turned a quarter about Z fogs the column above the center instead of the row to
 * its right. The box is 4 units, two cells, across, so the cell centers next to the middle of
 * the image are inside it. */
void FogVolume_rotated_box(void) {
    // fog_volume/edge
    const char *file = "fog_rotated.png";
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){6, 2, 2}, 0.25f, 1);
    int32_t k;
    for (k = 0; k < 2; k ++) {
        ecs_set(world, e, Rotation, {0, 0, k ? (float)GLM_PI_2 : 0.0f});
        unsigned char *px = fv_render(world, file);
        const unsigned char *right = fv_px(px, 48, 32), *above = fv_px(px, 32, 16);
        const unsigned char *fogged = k ? above : right, *clear = k ? right : above;
        printf("rotated %d: fogged %d, clear %d\n", k, fogged[1], clear[1]);
        test_assert(fogged[1] < FV_WALL - 30);
        fv_expect(clear, FV_WALL, 1);
        stbi_image_free(px);
    }

    ecs_fini(world);
}

/** A caster between the sun and the volume leaves a dark shape in the fog under it. */
void FogVolume_shadow_shaft(void) {
    // fog_volume/light
    const char *file = "fog_shaft.png";
    int32_t out[2][2], k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    View *v = ecs_get_mut(world, view, View);
    v->shadows = fv_shadows;
    ecs_modified(world, view, View);
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -15}, (float[]){8, 4, 6}, 0.2f, 0);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->asymmetry = 0;
    ecs_modified(world, e, FogVolume);
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_entity_t roof = ecs_new(world);
            ecs_set(world, roof, Position, {-5, 8, -15});
            ecs_set(world, roof, Box, {10, 0.5f, 20});
        }

        unsigned char *px = fv_render(world, file);
        out[k][0] = fv_px(px, 16, 32)[1];
        out[k][1] = fv_px(px, 48, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("shaft: open %d %d, shaded %d %d\n", out[0][0], out[0][1], out[1][0], out[1][1]);
    test_assert(out[0][0] > 40);
    test_assert(abs(out[0][0] - out[0][1]) <= 6);
    test_assert(out[1][0] * 2 < out[0][0]);
    test_assert(abs(out[1][1] - out[0][1]) <= 6);
    test_assert(out[1][0] * 2 < out[1][1]);
}

/** With g 0.7 the fog is brighter looking toward the sun than away from it. */
void FogVolume_asymmetry_toward_sun(void) {
    // fog_volume/light
    const char *file = "fog_phase.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, DirectionalLight, {.intensity = 0.25f * GLM_PIf});
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -10}, (float[]){4, 4, 4}, 0.2f, 0);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->asymmetry = 0.7f;
    ecs_modified(world, e, FogVolume);
    for (k = 0; k < 2; k ++) {
        ecs_set(world, sun, Rotation, {0, k ? (float)GLM_PI : 0.0f, 0});
        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("toward %d, away %d\n", got[0], got[1]);
    test_assert(got[1] > 2);
    test_assert(got[0] > got[1] + 60);
}

/** Overlapping volumes blend the nearer over the further, from either side. */
void FogVolume_overlap_order(void) {
    // fog_volume/order
    const char *file = "fog_overlap.png";
    unsigned char out[2][4];
    int32_t k;
    ecs_world_t *world = fv_world(1);
    ecs_entity_t camera = fv_camera(world, 0, 0);
    fv_view(world, camera, true);
    ecs_entity_t red = fv_volume(world, (float[]){0, 0, -6}, (float[]){3, 3, 2}, 0.5f, 0);
    ecs_entity_t blue = fv_volume(world, (float[]){0, 0, -14}, (float[]){3, 3, 2}, 0.5f, 0);
    ecs_get_mut(world, red, FogVolume)->color = (rgb){255, 0, 0};
    ecs_modified(world, red, FogVolume);
    ecs_get_mut(world, blue, FogVolume)->color = (rgb){0, 0, 255};
    ecs_modified(world, blue, FogVolume);
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {0, 0, k ? -20.0f : 0.0f});
        ecs_set(world, camera, Rotation, {0, k ? (float)GLM_PI : 0.0f, 0});
        unsigned char *px = fv_render(world, file);
        ecs_os_memcpy(out[k], fv_px(px, 32, 32), 4);
        stbi_image_free(px);
    }

    ecs_fini(world);

    test_assert(out[0][0] > 2 * out[0][2]);
    test_assert(out[0][2] > 20);
    test_assert(out[1][2] > 2 * out[1][0]);
    test_assert(out[1][0] > 20);
}

/** Glass in front of a volume shows it through the opaque snapshot. */
void FogVolume_in_transmission_snapshot(void) {
    // fog_volume/order
    const char *file = "fog_glass.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0.5f);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t glass = ecs_new(world);
    ecs_set(world, glass, Position, {0, 0, -4});
    ecs_set(world, glass, Box, {3, 3, 0.2f});
    ecs_set(world, glass, Rgb, {255, 255, 255});
    ecs_set(world, glass, PbrMaterial, {.metallic = 0, .roughness = 0});
    ecs_set(world, glass, Transmission, {.transmission_factor = 1, .ior = 1,
        .thickness_factor = 0, .attenuation_distance = 1e10f,
        .attenuation_color = {255, 255, 255}});
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){4, 4, 4}, 1, 0);
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("glass without fog %d, with fog %d\n", got[0], got[1]);
    test_assert(got[0] < 60);
    test_assert(got[1] > got[0] + 80);
}

/** A transmissive panel inside a volume, with nothing behind it, is fogged over the part of the
 * volume in front of it, like an opaque panel at the same place. */
void FogVolume_transmissive_inside_fogged(void) {
    // fog_volume/order
    const char *file = "fog_panel_inside.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t panel = fv_wall(world, 0, -10, 3, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_set(world, panel, Transmission, {.transmission_factor = 1, .ior = 1,
                .thickness_factor = 0, .attenuation_distance = 1e10f,
                .attenuation_color = {255, 255, 255}});
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("opaque %d, transmissive %d\n", got[0], got[1]);
    test_assert(got[0] < FV_WALL - 30);
    test_assert(abs(got[1] - got[0]) <= 6);
}

/** A transmissive panel in front of a volume, with nothing behind it, is not fogged by it: its
 * own light reaches the camera unattenuated, as without the volume. */
void FogVolume_transmissive_in_front_not_fogged(void) {
    // fog_volume/order
    const char *file = "fog_front.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_glass_panel(world, -4, 2, FV_WALL);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    test_assert(abs(got[0] - FV_WALL) <= 4);
    test_assert(abs(got[1] - got[0]) <= 3);
}

/** A clear transmissive panel inside a volume, in front of a wall behind the volume, shows the
 * wall fogged over the whole depth of the volume once, the part behind the panel through the
 * snapshot and the part in front of it over the panel, as without the panel. */
void FogVolume_transmissive_inside_fogged_once(void) {
    // fog_volume/order
    const char *file = "fog_panel_once.png";
    int32_t got[2][2], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true});
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    ecs_entity_t panel = fv_glass_panel(world, -10, 3, 0);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_delete(world, panel);
        }

        unsigned char *px = fv_render(world, file);
        got[k][0] = fv_px(px, 32, 32)[1];
        got[k][1] = fv_px(px, 4, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("panel %d %d, without %d %d\n", got[0][0], got[0][1], got[1][0], got[1][1]);
    test_assert(got[1][0] < FV_WALL - 40);
    test_assert(abs(got[0][0] - got[1][0]) <= 6);
    test_assert(abs(got[0][1] - got[1][1]) <= 6);
}

/** An orthographic camera has parallel rays through the volume and even slices. */
void FogVolume_orthographic(void) {
    // fog_volume/views
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, 0}, (float[]){4, 4, 2}, 0.25f, 1);
    unsigned char *px = fv_render(world, "fog_ortho.png");
    int32_t want = fv_srgb(fv_lin(FV_WALL) *
        fv_grid_transmittance(0.25f, 8, 12, 19.9f, true, 100));
    fv_expect(fv_px(px, 32, 32), want, 4);
    fv_expect(fv_px(px, 24, 40), want, 4);
    fv_expect(fv_px(px, 4, 4), FV_WALL, 1);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A resized surface draws the volume at its new size, in a grid of the new size. */
void FogVolume_resize(void) {
    // fog_volume/views
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){20, 20, 2}, 0.2f, 1);
    ecs_entity_t s = fv_surface(world, FV_SIZE, FV_SIZE, "fog_resize_a.png");
    box_render_gpu_stats_t before = fv_frames(world, 1);
    unsigned char *px = fv_load(world, "fog_resize_a.png", FV_SIZE, FV_SIZE);
    int32_t small = fv_px(px, 32, 32)[1];
    stbi_image_free(px);
    test_int(before.gauge.fog_grid[0], 8);
    test_int(before.gauge.fog_grid[1], 8);

    ecs_set(world, s, Surface, {.width = 96, .height = 48,
        .write_to_file = "fog_resize_b.png", .resolution_scale = 1});
    box_render_gpu_stats_t after = fv_frames(world, 1);
    px = fv_load(world, "fog_resize_b.png", 96, 48);
    int32_t large = px[(24 * 96 + 48) * 4 + 1];
    stbi_image_free(px);
    printf("resize: %d before, %d after\n", small, large);
    test_assert(small < FV_WALL - 30);
    test_assert(abs(large - small) <= 4);
    test_int(after.gauge.fog_grid[0], 12);
    test_int(after.gauge.fog_grid[1], 6);
    test_int(after.count.errors, before.count.errors);

    ecs_fini(world);
}

/** Two views of one target draw the volumes each sees; the second, rendered last, shows its
 * own, the denser one. */
void FogVolume_two_views(void) {
    // fog_volume/views
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, {.camera = fv_camera(world, 0, (float)GLM_PI),
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true, .fog_volumes = true}, .order = 1});
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_wall(world, 0, 20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){8, 8, 2}, 0.1f, 1);
    fv_volume(world, (float[]){0, 0, 10}, (float[]){8, 8, 2}, 0.3f, 1);
    unsigned char *px = fv_render(world, "fog_two_views.png");
    int32_t center = fv_px(px, 32, 32)[1];
    printf("two views: center %d\n", center);
    test_assert(center < fv_srgb(fv_lin(FV_WALL) * expf(-0.1f * 4.0f)) - 20);
    test_assert(center > 20);
    stbi_image_free(px);

    box_render_gpu_stats_t before = fv_frames(world, 0);
    box_render_gpu_stats_t after = fv_frames(world, 1);
    test_int(after.count.fog_volumes - before.count.fog_volumes, 2);
    test_int(after.count.fog_dispatches - before.count.fog_dispatches, 4);
    test_int(after.count.errors, before.count.errors);

    ecs_fini(world);
}

/** A reflection probe captures its scene without its fog volumes: the texel of the probe that
 * faces a red wall behind a dense absorbing volume shows the wall. */
void FogVolume_not_in_captures(void) {
    // fog_volume/captures
    ecs_world_t *world = fv_world(0.2f);
    ecs_entity_t scene = ecs_new(world);
    ecs_add(world, scene, Scene);
    ecs_set(world, scene, ReflectionBake, {.resolution = 16, .budget_ms = 1,
        .scene_probe = false});
    ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {4, 0.2f, 4});
    ecs_entity_t camera = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, camera, Position, {0, 1, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    fv_view(world, camera, true);
    fv_surface(world, 64, 48, NULL);
    ecs_entity_t probe = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, probe, Position, {0, 1, 0});
    ecs_add(world, probe, ReflectionProbe);
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, wall, Position, {3, 1, 1.5f});
    ecs_set(world, wall, Box, {0.2f, 2, 2});
    ecs_set(world, wall, Rgb, {255, 0, 0});
    ecs_set(world, wall, Emissive, {.strength = 4, .color = {255, 0, 0}});
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, e, Position, {1.5f, 1, 0.75f});
    ecs_add(world, e, FogVolume);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->extent[0] = 0.6f;
    f->extent[1] = 1.5f;
    f->extent[2] = 1.5f;
    f->density = 5;
    f->absorption = 1;
    f->edge_fade = 0;
    ecs_modified(world, e, FogVolume);

    int32_t frame;
    const ReflectionBakeStatus *status = NULL;
    box_render_gpu_stats_t before = fv_frames(world, 0), after = before;
    for (frame = 0; frame < 100; frame ++) {
        after = fv_frames(world, 1);
        status = ecs_get(world, scene, ReflectionBakeStatus);
        if (status->converged) {
            break;
        }
    }

    test_bool(status->converged, true);
    test_int(after.count.errors, before.count.errors);
    test_assert(after.count.fog_volumes - before.count.fog_volumes <= frame + 1);

    int32_t i, count, slot = -1;
    const box_render_reflection_probe_t *probes = box_render_reflect_probes(
        world, scene, &count);
    for (i = 0; i < count; i ++) {
        if (!probes[i].scene) {
            slot = (int32_t)probes[i].slot;
        }
    }

    uint32_t texture = box_render_reflect_texture(world, scene);
    test_assert(texture != 0);
    test_assert(slot >= 0);
    float texels[16 * 16 * 4];
    float coefficients[BOX_RENDER_SH_COEFFICIENTS][4];
    test_assert(box_render_gpu_read_reflection(world, texture, (uint32_t)slot, 0, texels,
        16 * 16 * 4));
    test_assert(box_render_gpu_read_reflection_sh(world, texture, (uint32_t)slot,
        coefficients));
    float red = texels[(8 * 16 + 4) * 4];
    printf("capture: texel red %.3f green %.3f, sh red %.4f green %.4f\n", (double)red,
        (double)texels[(8 * 16 + 4) * 4 + 1], (double)coefficients[0][0],
        (double)coefficients[0][1]);
    test_assert(red > 0.5f);
    test_assert(coefficients[0][0] > 1.2f * coefficients[0][1]);
    ecs_fini(world);
}

/** Add an absorbing volume with noise in front of the wall of an orthographic view: 2 units
 * deep across the whole view, 4 pixels a unit.
 *
 * @param world The world
 * @param strength FogVolume.noise_strength
 * @param scale FogVolume.noise_scale
 * @param wind FogVolume.wind
 * @return The volume
 */
static ecs_entity_t fv_noise_volume(
    ecs_world_t *world,
    float strength,
    float scale,
    const float wind[3])
{
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){20, 20, 1}, 0.4f, 1);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->noise_strength = strength;
    f->noise_scale = scale;
    glm_vec3_copy(ECS_CONST_CAST(float*, wind), f->wind);
    ecs_modified(world, e, FogVolume);

    return e;
}

/** Add a white volume that scatters all it extinguishes, with hard edges and an isotropic
 * phase.
 *
 * @param world The world
 * @param pos Center
 * @param extent Half size
 * @param density Extinction per unit
 * @param light_inscatter Scale of the point and spot lights
 * @return The volume
 */
static ecs_entity_t fv_lit_volume(
    ecs_world_t *world,
    const float pos[3],
    const float extent[3],
    float density,
    float light_inscatter)
{
    ecs_entity_t e = fv_volume(world, pos, extent, density, 0);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->asymmetry = 0;
    f->light_inscatter = light_inscatter;
    ecs_modified(world, e, FogVolume);

    return e;
}

/** Measure the green of the pixels of a square capture inside a margin of 4 pixels.
 *
 * @param px The pixels
 * @param mean Receives the mean
 * @param deviation Receives the standard deviation
 * @param neighbours Receives the mean difference of horizontally and vertically neighbouring
 * pixels
 */
static void fv_measure(
    const unsigned char *px,
    double *mean,
    double *deviation,
    double *neighbours)
{
    double sum = 0, sq = 0, diff = 0;
    int32_t x, y, count = 0, pairs = 0;
    for (y = 4; y < FV_SIZE - 4; y ++) {
        for (x = 4; x < FV_SIZE - 4; x ++) {
            double g = fv_px(px, x, y)[1];
            sum += g;
            sq += g * g;
            count ++;
            if (x + 1 < FV_SIZE - 4) {
                diff += abs((int32_t)fv_px(px, x + 1, y)[1] - (int32_t)fv_px(px, x, y)[1]);
                pairs ++;
            }

            if (y + 1 < FV_SIZE - 4) {
                diff += abs((int32_t)fv_px(px, x, y + 1)[1] - (int32_t)fv_px(px, x, y)[1]);
                pairs ++;
            }
        }
    }

    *mean = sum / count;
    *deviation = sqrt(fmax(sq / count - *mean * *mean, 0.0));
    *neighbours = diff / pairs;
}

/** Mean difference of the green of two square captures, the second shifted by a number of
 * columns: pixel x of the second against pixel x - shift of the first.
 *
 * @param a The first capture
 * @param b The second capture
 * @param shift Columns the second is shifted by
 * @return The mean absolute difference
 */
static double fv_shifted_diff(
    const unsigned char *a,
    const unsigned char *b,
    int32_t shift)
{
    double diff = 0;
    int32_t x, y, count = 0;
    for (y = 4; y < FV_SIZE - 4; y ++) {
        for (x = 20; x < FV_SIZE - 20; x ++) {
            diff += abs((int32_t)fv_px(b, x, y)[1] - (int32_t)fv_px(a, x - shift, y)[1]);
            count ++;
        }
    }

    return diff / count;
}

/** A volume with a noise_strength of 0 renders the same pixels as one with the defaults, the
 * fog of its constant density, whatever its noise_scale and wind. */
void FogVolume_noise_zero_unchanged(void) {
    // fog_volume/noise
    const char *file = "fog_noise_zero.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -10}, (float[]){20, 20, 2}, 0.2f, 1);
    for (k = 0; k < 2; k ++) {
        if (k) {
            FogVolume *f = ecs_get_mut(world, e, FogVolume);
            f->noise_strength = 0;
            f->noise_scale = 1;
            f->wind[0] = 30;
            f->wind[2] = -10;
            ecs_modified(world, e, FogVolume);
        }

        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    test_assert(fv_px(px[0], 32, 32)[1] < FV_WALL - 30);
    test_assert(abs((int32_t)fv_px(px[0], 40, 24)[1] - (int32_t)fv_px(px[0], 32, 32)[1]) <= 4);
    test_assert(!memcmp(px[0], px[1], FV_SIZE * FV_SIZE * 4));
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** Noise of strength 1 varies the fog across the wall, which a strength of 0 fogs evenly,
 * around about the same mean, in a frame of cells sampled at their centers. Its billows are a
 * few cells wide: a cell samples the noise averaged over its size, so billows finer than it
 * even out. */
void FogVolume_noise_varies(void) {
    // fog_volume/noise
    double mean[2], deviation[2], neighbours[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t e = fv_noise_volume(world, 0, 12, (float[]){0, 0, 0});
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->noise_strength = (float)k;
        ecs_modified(world, e, FogVolume);
        unsigned char *px = fv_render(world, "fog_noise.png");
        fv_measure(px, &mean[k], &deviation[k], &neighbours[k]);
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("noise 0: mean %.1f deviation %.2f, noise 1: mean %.1f deviation %.2f\n",
        mean[0], deviation[0], mean[1], deviation[1]);
    test_assert(deviation[0] < 1.0);
    test_assert(deviation[1] > 6.0);
    test_assert(fabs(mean[1] - mean[0]) < 25.0);
    test_assert(mean[0] < FV_WALL - 30);
}

/** A larger noise_scale makes larger billows: neighbouring pixels differ less, in a frame of
 * cells sampled at their centers. */
void FogVolume_noise_scale(void) {
    // fog_volume/noise
    double mean[2], deviation[2], neighbours[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t e = fv_noise_volume(world, 1, 8, (float[]){0, 0, 0});
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->noise_scale = k ? 64.0f : 8.0f;
        ecs_modified(world, e, FogVolume);
        unsigned char *px = fv_render(world, "fog_noise_scale.png");
        fv_measure(px, &mean[k], &deviation[k], &neighbours[k]);
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("scale 8: neighbours %.2f deviation %.2f, scale 64: neighbours %.2f deviation %.2f\n",
        neighbours[0], deviation[0], neighbours[1], deviation[1]);
    test_assert(deviation[0] > 4.0);
    test_assert(deviation[1] > 4.0);
    test_assert(neighbours[0] > 2.0 * neighbours[1]);
}

/** With a fixed delta time a wind of 120 units a second along +X moves the fog 2 units, 8
 * pixels, to the right each frame; without wind two frames are the same. The frames are taken
 * without the history of the grid, which lags behind the wind by its blend. */
void FogVolume_wind_moves(void) {
    // fog_volume/noise
    int32_t k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t e = fv_noise_volume(world, 1, 8, (float[]){0, 0, 0});
    fv_surface(world, FV_SIZE, FV_SIZE, "fog_wind.png");
    box_render_gpu_stats_t before = fv_frames(world, 0);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->wind[0] = k ? 120.0f : 0.0f;
        ecs_modified(world, e, FogVolume);
        fv_still(world);
        fv_frames(world, 1);
        unsigned char *a = fv_load(world, "fog_wind.png", FV_SIZE, FV_SIZE);
        fv_still(world);
        box_render_gpu_stats_t after = fv_frames(world, 1);
        unsigned char *b = fv_load(world, "fog_wind.png", FV_SIZE, FV_SIZE);
        test_int(after.count.errors, before.count.errors);
        if (!k) {
            test_assert(!memcmp(a, b, FV_SIZE * FV_SIZE * 4));
        } else {
            int32_t shift, best = 0;
            double best_diff = 1e30;
            for (shift = -16; shift <= 16; shift ++) {
                double d = fv_shifted_diff(a, b, shift);
                if (d < best_diff) {
                    best_diff = d;
                    best = shift;
                }
            }

            double still = fv_shifted_diff(a, b, 0);
            printf("wind: best shift %d diff %.2f, unshifted diff %.2f\n", best, best_diff,
                still);
            test_assert(abs(best - 8) <= 1);
            test_assert(best_diff < 2.0);
            test_assert(still > 4.0 * best_diff + 2.0);
        }

        stbi_image_free(a);
        stbi_image_free(b);
    }

    ecs_fini(world);
}

/** After three days a frame at a time T and one at T plus the period of the noise along the
 * wind, 10 noise_scale over its speed, render the same pixels, while one moved by half a
 * noise_scale does not: half the period would move the coarse sample by whole cells and change
 * only the detail. The frames are taken without the history of the grid, which the jumps in
 * time would blend with billows from elsewhere. */
void FogVolume_wind_period(void) {
    // fog_volume/noise
    const float scale = 12, speed = 2;
    const float period = 10 * scale / speed;
    ecs_world_t *world = fv_world(0);
    fv_noise_volume(world, 1, scale, (float[]){speed, 0, 0});
    fv_surface(world, FV_SIZE, FV_SIZE, "fog_wind_period.png");
    box_render_gpu_stats_t before = fv_frames(world, 1), after;
    // Three days of uptime, where a float32 time steps by 16 ms
    fv_still(world);
    ecs_progress(world, 3 * 86400.0f + 0.37f);
    box_render_sync(world);
    unsigned char *a = fv_load(world, "fog_wind_period.png", FV_SIZE, FV_SIZE);
    fv_still(world);
    ecs_progress(world, period);
    box_render_sync(world);
    unsigned char *b = fv_load(world, "fog_wind_period.png", FV_SIZE, FV_SIZE);
    fv_still(world);
    ecs_progress(world, period / 20);
    box_render_sync(world);
    unsigned char *c = fv_load(world, "fog_wind_period.png", FV_SIZE, FV_SIZE);
    test_bool(box_render_gpu_stats(world, &after), true);
    test_int(after.count.errors, before.count.errors);

    double mean, deviation, neighbours;
    fv_measure(a, &mean, &deviation, &neighbours);
    double same = fv_shifted_diff(a, b, 0), moved = fv_shifted_diff(a, c, 0);
    int32_t i, worst = 0;
    for (i = 0; i < FV_SIZE * FV_SIZE * 4; i ++) {
        int32_t d = abs((int32_t)a[i] - (int32_t)b[i]);
        worst = d > worst ? d : worst;
    }

    printf("wind period: deviation %.2f, diff %.2f (worst %d), moved diff %.2f\n", deviation,
        same, worst, moved);
    test_assert(deviation > 4.0);
    test_assert(same < 0.5);
    test_assert(worst <= 3);
    test_assert(moved > 4.0 * same + 2.0);

    stbi_image_free(a);
    stbi_image_free(b);
    stbi_image_free(c);
    ecs_fini(world);
}

/** Two headless runs of 30 frames with --delta-time render the same pixels at the last frame,
 * wind, jitter and the history of the grid and all. */
void FogVolume_noise_deterministic(void) {
    // fog_volume/noise
    const char *files[2] = { "fog_noise_run_a.png", "fog_noise_run_b.png" };
    char *argv[] = {"boxrun", "--headless", "--frames", "30", "--delta-time", "0.016666667"};
    unsigned char *px[2];
    int32_t k;
    for (k = 0; k < 2; k ++) {
        ecs_world_t *world = fv_world(0);
        test_int(box_app_parse(world, 6, argv), 0);
        App *app = ecs_singleton_get_mut(world, App);
        app->unguarded = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        fv_noise_volume(world, 0.8f, 12, (float[]){1.5f, 0.5f, -0.75f});
        fv_surface(world, FV_SIZE, FV_SIZE, files[k]);
        test_int(box_app_run(world), 0);
        box_render_sync(world);
        test_int(ecs_get_world_info(world)->frame_count_total, 30);
        px[k] = fv_load(world, files[k], FV_SIZE, FV_SIZE);
        ecs_fini(world);
    }

    double mean, deviation, neighbours;
    fv_measure(px[0], &mean, &deviation, &neighbours);
    printf("deterministic run: deviation %.2f\n", deviation);
    test_assert(deviation > 4.0);
    test_assert(!memcmp(px[0], px[1], FV_SIZE * FV_SIZE * 4));
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** After a device loss the restarted backend makes the noise texture again: the fog renders
 * the same billows as before, both frames without the history of the grid. */
void FogVolume_noise_device_loss(void) {
    // fog_volume/noise
    ecs_world_t *world = fv_world(0);
    fv_noise_volume(world, 1, 12, (float[]){0, 0, 0});
    unsigned char *before = fv_render(world, "fog_noise_lost.png");
    double mean, deviation, neighbours;
    fv_measure(before, &mean, &deviation, &neighbours);
    test_assert(deviation > 6.0);
    test_int(ecs_singleton_get(world, RenderStatus)->device_losses, 0);

    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *path = flecs_asprintf("%s/fog_noise_lost.png", tmp);
    remove(path);
    box_render_gpu_lose_device(world);
    int32_t i, wrong = 0;
    for (i = 0; i < 4; i ++) {
        if (i == 3) {
            fv_still(world);
        }

        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_int(ecs_singleton_get(world, RenderStatus)->device_losses, 1);
    unsigned char *after = fv_load(world, "fog_noise_lost.png", FV_SIZE, FV_SIZE);
    for (i = 0; i < FV_SIZE * FV_SIZE * 4; i ++) {
        wrong += abs((int32_t)after[i] - (int32_t)before[i]) > 2;
    }

    test_int(wrong, 0);
    stbi_image_free(after);
    stbi_image_free(before);
    ecs_os_free(path);
    ecs_fini(world);
}

/** With light_inscatter 0 a point light inside the volume changes none of its pixels. */
void FogVolume_lights_zero_unchanged(void) {
    // fog_volume/lights
    const char *file = "fog_lights_zero.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0.2f);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_lit_volume(world, (float[]){0, 0, -10}, (float[]){6, 6, 4}, 0.3f, 0);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_point(world, (float[]){0, 0, -10}, 10 * GLM_PIf, 5, false);
        }

        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    test_assert(fv_px(px[0], 32, 32)[1] > 10);
    test_assert(!memcmp(px[0], px[1], FV_SIZE * FV_SIZE * 4));
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** A point light in the middle of a thin dense slab glows around it, less with the distance,
 * and not past its range. At z -10 a world unit is about 5.5 pixels. */
void FogVolume_point_light_glow(void) {
    // fog_volume/lights
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_lit_volume(world, (float[]){0, 0, -10}, (float[]){6, 6, 1}, 0.5f, 1);
    fv_point(world, (float[]){0, 0, -10}, 0.5f * GLM_PIf, 4, false);
    unsigned char *px = fv_render(world, "fog_point_glow.png");
    int32_t x, last = fv_px(px, 33, 32)[1];
    for (x = 34; x < 62; x ++) {
        int32_t value = fv_px(px, x, 32)[1];
        test_assert(value <= last + 3);
        last = value;
    }

    int32_t near_ = fv_px(px, 40, 32)[1], mid = fv_px(px, 49, 32)[1];
    test_assert(near_ > 80);
    test_assert(near_ > mid + 20);
    test_assert(mid > 10);
    test_assert(fv_px(px, 60, 32)[1] <= 2);
    test_assert(fv_px(px, 32, 60)[1] <= 2);
    test_assert(fv_px(px, 4, 4)[1] <= 2);
    stbi_image_free(px);

    ecs_fini(world);
}

/** Build a slab of fog under a spot light shining down, seen from the side, and render it; the
 * light and its tile cast shadows when shadows is set, and its cone is then wider, so the fog
 * beside the shadow of a caster under it is a cell of the grid away from it.
 *
 * @param world The world
 * @param shadows Whether the view and the light render shadows
 * @param file Name of the PNG
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* fv_spot_render(
    ecs_world_t *world,
    bool shadows,
    const char *file)
{
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    if (shadows) {
        fv_view_shadows(world, view);
    }

    fv_lit_volume(world, (float[]){0, 0, -10}, (float[]){6, 5, 1}, 0.5f, 1);
    fv_spot(world, (float[]){0, 4, -10}, 3 * GLM_PIf, 10, shadows ? 40 : 20, shadows);

    return fv_render(world, file);
}

/** A spot light shining down through the fog shows its cone from the side: lit under the light,
 * dark beside the cone and above the light. At z -10 a world unit is about 5.5 pixels, the cone
 * is 1.5 wide each way at y 0; a cell of the grid is 8 pixels. */
void FogVolume_spot_light_cone(void) {
    // fog_volume/lights
    ecs_world_t *world = fv_world(0);
    unsigned char *px = fv_spot_render(world, false, "fog_spot_cone.png");
    int32_t center = fv_px(px, 32, 32)[1];
    test_assert(center > 60);
    test_assert(fv_px(px, 32, 26)[1] > 60);
    test_assert(fv_px(px, 49, 32)[1] <= 2);
    test_assert(fv_px(px, 15, 32)[1] <= 2);
    test_assert(fv_px(px, 32, 4)[1] <= 2);
    test_assert(fv_px(px, 52, 50)[1] <= 2);
    stbi_image_free(px);
    ecs_fini(world);
}

/** A bar inside the cone of a shadowed spot light leaves a dark wedge in the fog under it, while
 * the fog of the cone beside the wedge stays as lit. */
void FogVolume_spot_shadow_in_fog(void) {
    // fog_volume/lights
    const char *file = "fog_spot_shadow.png";
    ecs_world_t *world = fv_world(0);
    unsigned char *open = fv_spot_render(world, true, file);
    ecs_entity_t bar = ecs_new(world);
    ecs_set(world, bar, Position, {0, 2.5f, -10});
    ecs_set(world, bar, Box, {1, 0.2f, 4});
    unsigned char *shaded = fv_render(world, file);
    ecs_fini(world);

    int32_t open_center = fv_px(open, 32, 32)[1], shaded_center = fv_px(shaded, 32, 32)[1];
    int32_t open_side = fv_px(open, 44, 32)[1], shaded_side = fv_px(shaded, 44, 32)[1];
    printf("spot shadow: open %d %d, shaded %d %d\n", open_center, open_side, shaded_center,
        shaded_side);
    test_assert(open_center > 60);
    test_assert(shaded_center * 2 < open_center);
    test_assert(open_side > 40);
    test_assert(abs(shaded_side - open_side) <= 8);
    test_assert(shaded_center * 2 < shaded_side);
    stbi_image_free(open);
    stbi_image_free(shaded);
}

/** A bar under a shadowed point light leaves a dark wedge in the fog under it, while the fog
 * beside the wedge stays as lit, in a frame of cells sampled at their centers: the wedge is
 * about a cell and a half wide, which the cells averaged over many frames soften. */
void FogVolume_point_shadow_in_fog(void) {
    // fog_volume/lights
    const char *file = "fog_point_shadow.png";
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    fv_view_shadows(world, view);
    fv_lit_volume(world, (float[]){0, 0, -10}, (float[]){6, 5, 1}, 0.5f, 1);
    fv_point(world, (float[]){0, 3, -10}, 2 * GLM_PIf, 6, true);
    unsigned char *open = fv_render(world, file);
    ecs_entity_t bar = ecs_new(world);
    ecs_set(world, bar, Position, {0, 1.5f, -10});
    ecs_set(world, bar, Box, {1, 0.2f, 4});
    unsigned char *shaded = fv_render(world, file);
    ecs_fini(world);

    int32_t open_center = fv_px(open, 32, 32)[1], shaded_center = fv_px(shaded, 32, 32)[1];
    int32_t open_side = fv_px(open, 44, 32)[1], shaded_side = fv_px(shaded, 44, 32)[1];
    printf("point shadow: open %d %d, shaded %d %d\n", open_center, open_side, shaded_center,
        shaded_side);
    test_assert(open_center > 60);
    test_assert(shaded_center * 2 < open_center);
    test_assert(open_side > 40);
    test_assert(abs(shaded_side - open_side) <= 8);
    test_assert(shaded_center * 2 < shaded_side);
    stbi_image_free(open);
    stbi_image_free(shaded);
}

/** A point light behind the camera, outside the frustum the clusters cover, lights the near part
 * of a volume its range reaches. */
void FogVolume_light_outside_clusters(void) {
    // fog_volume/lights
    const char *file = "fog_behind_light.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_lit_volume(world, (float[]){0, 0, -3}, (float[]){6, 6, 2}, 0.5f, 1);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_point(world, (float[]){0, 0, 3}, 4 * GLM_PIf, 8, false);
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    test_assert(got[0] <= 2);
    test_assert(got[1] > got[0] + 30);
}

/** A pixel without depth takes the fog up to the fog distance of the view: the gray clear color
 * of the view, the sky, through a purely absorbing volume from 5 to 105 units in front of the
 * camera passes the light of the part of the volume within the distance. */
void FogVolume_fog_distance_sky(void) {
    // fog_volume/froxels
    const float distances[3] = { 20, 60, 200 };
    int32_t got[3], i;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = fv_camera(world, 0, 0),
        .clear = {.enabled = true, .color = {FV_WALL, FV_WALL, FV_WALL, 255}},
        .lighting = {.enabled = true, .fog_volumes = true}});
    fv_volume(world, (float[]){0, 0, -55}, (float[]){100, 100, 50}, 0.05f, 1);
    for (i = 0; i < 3; i ++) {
        ecs_get_mut(world, view, View)->lighting.fog_distance = distances[i];
        ecs_modified(world, view, View);
        unsigned char *px = fv_render(world, "fog_distance.png");
        got[i] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
        printf("fog distance %.0f: got %d\n", (double)distances[i], got[i]);
    }

    ecs_fini(world);

    // About 15, 55 and all 100 units of the volume
    test_assert(abs(got[0] - fv_srgb(fv_lin(FV_WALL) * expf(-0.05f * 15.0f))) <= 8);
    test_assert(got[0] > got[1] + 40);
    test_assert(got[1] > got[2] + 20);
    test_assert(got[2] <= 16);
}

/** History pairs read at most */
#define FV_HISTORY_PAIRS (8)

/** Consumer kind of the history pair of the froxel grid of a view,
 * BOX_GPU_HISTORY_FOG_VOLUMES of the backend */
#define FV_HISTORY_FOG (2)

/** Get the history pair of the froxel grid of a view.
 *
 * @param world The world
 * @param view The view
 * @param out Receives the pair
 * @return Whether the pair exists
 */
static bool fv_history(
    ecs_world_t *world,
    ecs_entity_t view,
    box_render_gpu_history_pair_t *out)
{
    box_render_gpu_history_pair_t pairs[FV_HISTORY_PAIRS];
    int32_t i, count = box_render_gpu_history_pairs(world, pairs, FV_HISTORY_PAIRS);
    bool result = false;
    for (i = 0; i < count && i < FV_HISTORY_PAIRS && !result; i ++) {
        if (pairs[i].consumer == FV_HISTORY_FOG && pairs[i].view == view) {
            *out = pairs[i];
            result = true;
        }
    }

    return result;
}

/** Run one frame and load the square capture it wrote.
 *
 * @param world The world
 * @param file Name of the PNG of the surface
 * @return The pixels, RGBA, freed with stbi_image_free
 */
static unsigned char* fv_next(
    ecs_world_t *world,
    const char *file)
{
    fv_frames(world, 1);

    return fv_load(world, file, FV_SIZE, FV_SIZE);
}

/** Mean absolute difference of the green of two square captures inside a margin of 4 pixels.
 *
 * @param a The first capture
 * @param b The second capture
 * @return The mean difference
 */
static double fv_diff(
    const unsigned char *a,
    const unsigned char *b)
{
    double diff = 0;
    int32_t x, y, count = 0;
    for (y = 4; y < FV_SIZE - 4; y ++) {
        for (x = 4; x < FV_SIZE - 4; x ++) {
            diff += abs((int32_t)fv_px(a, x, y)[1] - (int32_t)fv_px(b, x, y)[1]);
            count ++;
        }
    }

    return diff / count;
}

/** Largest difference of the green of two square captures.
 *
 * @param a The first capture
 * @param b The second capture
 * @return The largest difference
 */
static int32_t fv_max_diff(
    const unsigned char *a,
    const unsigned char *b)
{
    int32_t i, result = 0;
    for (i = 0; i < FV_SIZE * FV_SIZE; i ++) {
        int32_t d = abs((int32_t)a[i * 4 + 1] - (int32_t)b[i * 4 + 1]);
        result = d > result ? d : result;
    }

    return result;
}

/** Build the scene of the temporal cases: the sun shining straight down through a volume with
 * noise and without wind, a roof over its left side that leaves a shadow edge at x 2, seen by a
 * camera at the origin.
 *
 * @param world The world
 * @return The view
 */
static ecs_entity_t fv_history_scene(
    ecs_world_t *world)
{
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    View *v = ecs_get_mut(world, view, View);
    v->shadows = fv_shadows;
    ecs_modified(world, view, View);
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -15}, (float[]){8, 4, 6}, 0.2f, 0);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->asymmetry = 0;
    f->noise_strength = 0.6f;
    f->noise_scale = 3;
    ecs_modified(world, e, FogVolume);
    ecs_entity_t roof = ecs_new(world);
    ecs_set(world, roof, Position, {-3, 8, -15});
    ecs_set(world, roof, Box, {10, 0.5f, 20});

    return view;
}

/** With a static camera the cells converge: a frame differs from the frame a sequence period
 * later far less after 40 frames than at the start, and consecutive frames differ little. */
void FogVolume_history_converges(void) {
    // fog_volume/temporal
    const int32_t frames[5] = { 0, 16, 40, 56, 57 };
    const char *file = "fog_converge.png";
    unsigned char *px[5];
    ecs_world_t *world = fv_world(0);
    fv_history_scene(world);
    box_render_gpu_stats_t before = fv_frames(world, 0);
    fv_surface(world, FV_SIZE, FV_SIZE, file);
    int32_t i, frame = 0;
    for (i = 0; i < 5; i ++) {
        fv_frames(world, frames[i] - frame);
        px[i] = fv_next(world, file);
        frame = frames[i] + 1;
    }

    double early = fv_diff(px[0], px[1]);
    double late = fv_diff(px[2], px[3]);
    double step = fv_diff(px[3], px[4]);
    printf("period difference early %.3f, late %.3f, consecutive late %.3f\n",
        early, late, step);
    test_assert(early > 0);
    test_assert(late * 4 < early);
    test_assert(step < 1.5);
    test_int(fv_frames(world, 0).count.errors, before.count.errors);
    for (i = 0; i < 5; i ++) {
        stbi_image_free(px[i]);
    }

    ecs_fini(world);
}

/** The first frame and the frame after a HistoryReset sample every cell at its center without
 * the previous cells, so they render the same pixels; the frames between them blend. The first
 * frame at a new size starts without the cells of the old size. */
void FogVolume_history_reset(void) {
    // fog_volume/temporal
    const char *file = "fog_history_reset.png";
    box_render_gpu_history_pair_t pair;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = fv_history_scene(world);
    ecs_entity_t s = fv_surface(world, FV_SIZE, FV_SIZE, file);
    unsigned char *first = fv_next(world, file);
    test_assert(fv_history(world, view, &pair));
    test_bool(pair.valid, false);
    test_int(pair.depth, BOX_FROXEL_SLICES);

    fv_frames(world, 3);
    unsigned char *blended = fv_next(world, file);
    test_assert(fv_history(world, view, &pair));
    test_bool(pair.valid, true);
    printf("blended frame differs by %.3f\n", fv_diff(first, blended));
    test_assert(fv_diff(first, blended) > 0);

    ecs_add(world, view, HistoryReset);
    unsigned char *reset = fv_next(world, file);
    test_assert(fv_history(world, view, &pair));
    test_bool(pair.valid, false);
    printf("reset frame differs by at most %d\n", fv_max_diff(first, reset));
    test_assert(fv_max_diff(first, reset) <= 1);

    fv_frames(world, 1);
    test_assert(fv_history(world, view, &pair));
    test_bool(pair.valid, true);
    ecs_set(world, s, Surface, {.width = 96, .height = 48, .resolution_scale = 1});
    box_render_gpu_stats_t after = fv_frames(world, 1);
    test_int(after.gauge.fog_grid[0], 12);
    test_int(after.gauge.fog_grid[1], 6);
    test_assert(fv_history(world, view, &pair));
    test_bool(pair.valid, false);
    test_int(pair.width, 12);

    stbi_image_free(first);
    stbi_image_free(blended);
    stbi_image_free(reset);
    ecs_fini(world);
}

/** Two views of one target keep a history pair each: a HistoryReset of one does not reset the
 * other. */
void FogVolume_history_two_views(void) {
    // fog_volume/temporal
    box_render_gpu_history_pair_t a, b;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t first = fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, {.camera = fv_camera(world, 0, (float)GLM_PI),
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true, .fog_volumes = true}, .order = 1});
    fv_wall(world, 0, -20, 40, FV_WALL);
    fv_wall(world, 0, 20, 40, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){8, 8, 2}, 0.1f, 1);
    fv_volume(world, (float[]){0, 0, 10}, (float[]){8, 8, 2}, 0.3f, 1);
    fv_surface(world, FV_SIZE, FV_SIZE, NULL);
    fv_frames(world, 2);

    test_assert(fv_history(world, first, &a));
    test_assert(fv_history(world, second, &b));
    test_assert(a.read != b.read);
    test_assert(a.write != b.write);
    test_bool(a.valid, true);
    test_bool(b.valid, true);

    ecs_add(world, second, HistoryReset);
    fv_frames(world, 1);
    test_assert(fv_history(world, first, &a));
    test_assert(fv_history(world, second, &b));
    test_bool(a.valid, true);
    test_bool(b.valid, false);
    fv_frames(world, 1);
    test_assert(fv_history(world, second, &b));
    test_bool(b.valid, true);
    ecs_fini(world);
}

/** A blended panel 3 units across inside a purely absorbing volume, with nothing behind it, is
 * dimmed by the part of the volume in front of it, where without the volume it draws at full
 * strength. */
void FogVolume_blended_inside_fogged(void) {
    // fog_volume/blended
    const char *file = "fog_blend_in.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_blended_panel(world, -10, 3, FV_WALL);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("clear %d, fogged %d\n", got[0], got[1]);
    test_assert(abs(got[0] - fv_srgb(0.5f * fv_lin(FV_WALL))) <= 4);
    test_assert(got[1] < got[0] - 20);
    test_assert(got[1] > 10);
}

/** A blended panel behind a purely absorbing volume is dimmed by the whole depth of the volume,
 * more than one inside it. */
void FogVolume_blended_behind_fogged(void) {
    // fog_volume/blended
    const char *file = "fog_blend_behind.png";
    int32_t got[3], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t panel = fv_blended_panel(world, -20, 3, FV_WALL);
    for (k = 0; k < 3; k ++) {
        if (k == 1) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        } else if (k == 2) {
            ecs_set(world, panel, Position, {0, 0, -10});
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("clear %d, behind %d, inside %d\n", got[0], got[1], got[2]);
    test_assert(got[1] < got[0] - 30);
    test_assert(got[1] < got[2] - 10);
}

/** A dark blended panel inside and one behind a dense scattering volume lit by the ambient take
 * the color of the fog in front of them, as the fog beside them, where without the volume they
 * show black. */
void FogVolume_blended_fog_color(void) {
    // fog_volume/blended
    const char *file = "fog_blend_color.png";
    float z[2] = { -10, -20 };
    int32_t i;
    ecs_world_t *world = fv_world(0.5f);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    fv_view(world, fv_camera(world, 0, 0), true);
    ecs_entity_t panel = fv_blended_panel(world, z[0], 3, 0);
    for (i = 0; i < 2; i ++) {
        ecs_set(world, panel, Position, {0, 0, z[i]});
        unsigned char *px = fv_render(world, file);
        int32_t clear = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
        ecs_entity_t e = fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 20, 0);
        px = fv_render(world, file);
        int32_t fogged = fv_px(px, 32, 32)[1], beside = fv_px(px, 4, 32)[1];
        stbi_image_free(px);
        ecs_delete(world, e);
        printf("z %.0f: clear %d, fogged %d, beside %d\n", (double)z[i], clear, fogged, beside);
        test_assert(clear < 10);
        test_assert(beside > 80);
        test_assert(abs(fogged - beside) <= 6);
    }

    ecs_fini(world);
}

/** A blended panel in front of a volume, between it and the camera, is not fogged by it. */
void FogVolume_blended_in_front_unchanged(void) {
    // fog_volume/blended
    const char *file = "fog_blend_front.png";
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_blended_panel(world, -4, 3, FV_WALL);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        }

        unsigned char *px = fv_render(world, file);
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("clear %d, fogged %d\n", got[0], got[1]);
    test_assert(abs(got[1] - got[0]) <= 3);
}

/** Sum the green of every pixel of a square capture.
 *
 * @param px The pixels
 * @return The sum
 */
static int64_t fv_green_sum(
    const unsigned char *px)
{
    int64_t result = 0;
    int32_t i;
    for (i = 0; i < FV_SIZE * FV_SIZE; i ++) {
        result += px[i * 4 + 1];
    }

    return result;
}

/** An additive pool inside a purely absorbing volume adds less light than without the volume:
 * the fog in front of each particle dims it. */
void FogVolume_additive_particles_dimmed(void) {
    // fog_volume/blended
    const char *file = "fog_particles.png";
    int64_t sums[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_particles(world, ParticleAdditive);
    for (k = 0; k < 2; k ++) {
        if (k) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        }

        unsigned char *px = fv_render(world, file);
        sums[k] = fv_green_sum(px);
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("additive green without fog %lld, in fog %lld\n", (long long)sums[0],
        (long long)sums[1]);
    test_assert(sums[0] > 2000);
    test_assert(sums[1] * 10 < sums[0] * 8);
    test_assert(sums[1] > 0);
}

/** A view without fog volumes draws blended panels, alpha and additive particles the same
 * whether it renders fog volumes or not, and whether its scene has a volume it does not render. */
void FogVolume_no_fog_blended_unchanged(void) {
    // fog_volume/blended
    const char *file = "fog_blend_none.png";
    unsigned char *px[3];
    int32_t k;
    ecs_world_t *world = fv_world(0.3f);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), false);
    fv_wall(world, 0, -20, 40, 60);
    fv_blended_panel(world, -8, 3, FV_WALL);
    fv_particles(world, ParticleAdditive);
    ecs_set(world, fv_particles(world, ParticleAlpha), Position, {1, 0, -12});
    for (k = 0; k < 3; k ++) {
        ecs_get_mut(world, view, View)->lighting.fog_volumes = k == 1;
        ecs_modified(world, view, View);
        if (k == 2) {
            fv_volume(world, (float[]){0, 0, -10}, (float[]){10, 10, 4}, 0.3f, 1);
        }

        px[k] = fv_render(world, file);
    }

    test_int(fv_frames(world, 0).count.fog_volumes, 0);
    ecs_fini(world);

    test_assert(!memcmp(px[0], px[1], FV_SIZE * FV_SIZE * 4));
    test_assert(!memcmp(px[0], px[2], FV_SIZE * FV_SIZE * 4));
    for (k = 0; k < 3; k ++) {
        stbi_image_free(px[k]);
    }
}

/** A box volume with its shape, height_falloff and edge_noise at their defaults renders the
 * fog of its constant density, and an edge_noise that has nothing to erode, without noise or
 * with hard faces, renders the same pixels as without it. */
void FogVolume_falloff_defaults_unchanged(void) {
    // fog_volume/falloff
    const char *file = "fog_falloff.png";
    unsigned char *px[6];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, -10}, (float[]){20, 20, 2}, 0.2f, 1);
    const FogVolume *defaults = ecs_get(world, e, FogVolume);
    test_int(defaults->shape, FogVolumeBox);
    test_flt(defaults->height_falloff, 0);
    test_flt(defaults->edge_noise, 0);
    for (k = 0; k < 6; k ++) {
        /* Pairs without and with edge_noise: no noise, hard faces with noise, a fade without
         * noise */
        FogVolume *f = ecs_get_mut(world, e, FogVolume);
        if (k / 2 == 1) {
            f->noise_strength = 1;
            f->noise_scale = 2;
        } else {
            f->noise_strength = 0;
        }

        f->edge_fade = k / 2 == 2 ? 1.0f : 0.0f;
        f->edge_noise = (float)(k % 2);
        ecs_modified(world, e, FogVolume);
        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    test_assert(fv_px(px[0], 32, 32)[1] < FV_WALL - 30);
    for (k = 0; k < 6; k += 2) {
        test_assert(!memcmp(px[k], px[k + 1], FV_SIZE * FV_SIZE * 4));
    }

    for (k = 0; k < 6; k ++) {
        stbi_image_free(px[k]);
    }
}

/** An ellipsoid of hard faces in an orthographic view fogs the ray through the center of its box
 * as the box does, and leaves the ray through a corner of the box, outside the ellipsoid,
 * unfogged, which the box fogs. */
void FogVolume_ellipsoid_corner(void) {
    // fog_volume/falloff
    const char *file = "fog_ellipsoid.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){6, 6, 2}, 0.5f, 1);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->shape = k ? FogVolumeEllipsoid : FogVolumeBox;
        ecs_modified(world, e, FogVolume);
        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    /* The corner at x and y 5.5, 4 pixels a unit from the center of the image, where the
     * box fogs a share of the cells the filtering of the grid blends with the wall */
    printf("center box %d ellipsoid %d, corner box %d ellipsoid %d\n",
        fv_px(px[0], 32, 32)[1], fv_px(px[1], 32, 32)[1], fv_px(px[0], 54, 10)[1],
        fv_px(px[1], 54, 10)[1]);
    test_assert(fv_px(px[0], 32, 32)[1] < FV_WALL - 40);
    fv_expect(fv_px(px[1], 32, 32), fv_px(px[0], 32, 32)[1], 6);
    test_assert(fv_px(px[0], 54, 10)[1] < FV_WALL - 40);
    test_assert(fv_px(px[0], 10, 54)[1] < FV_WALL - 40);
    fv_expect(fv_px(px[1], 54, 10), FV_WALL, 2);
    fv_expect(fv_px(px[1], 10, 54), FV_WALL, 2);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** A camera inside an ellipsoid long along the view sees the fog of the wall through its
 * center as through the box, and less fog toward the corners of the image, whose rays leave the
 * ellipsoid before they leave its box. */
void FogVolume_ellipsoid_camera_inside(void) {
    // fog_volume/falloff
    const char *file = "fog_ellipsoid_inside.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 60, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){6, 6, 30}, 0.1f, 1);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->shape = k ? FogVolumeEllipsoid : FogVolumeBox;
        ecs_modified(world, e, FogVolume);
        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    int32_t center = fv_px(px[1], 32, 32)[1];
    printf("center box %d ellipsoid %d, corner box %d ellipsoid %d\n",
        fv_px(px[0], 32, 32)[1], center, fv_px(px[0], 4, 4)[1], fv_px(px[1], 4, 4)[1]);
    test_assert(center < FV_WALL - 60);
    test_assert(abs(center - (int32_t)fv_px(px[0], 32, 32)[1]) <= 6);
    test_assert(fv_px(px[1], 4, 4)[1] > fv_px(px[0], 4, 4)[1] + 12);
    test_assert(fv_px(px[1], 59, 59)[1] > fv_px(px[0], 59, 59)[1] + 12);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** With a height_falloff the fog thins toward the top of the box: the wall shows through a ray
 * across the top of the volume more than through one across its bottom, which fog without it
 * dims alike. */
void FogVolume_height_falloff(void) {
    // fog_volume/falloff
    const char *file = "fog_height.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){20, 6, 2}, 0.5f, 1);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->height_falloff = k ? 0.5f : 0.0f;
        ecs_modified(world, e, FogVolume);
        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    /* Rows 16 and 48 are 4 units above and below the center: 10 and 2 above the bottom */
    int32_t top[2], bottom[2];
    for (k = 0; k < 2; k ++) {
        top[k] = fv_px(px[k], 32, 16)[1];
        bottom[k] = fv_px(px[k], 32, 48)[1];
    }

    printf("no falloff top %d bottom %d, falloff top %d bottom %d\n", top[0], bottom[0],
        top[1], bottom[1]);
    test_assert(abs(top[0] - bottom[0]) <= 2);
    test_assert(top[1] > bottom[1] + 30);
    test_assert(bottom[1] > bottom[0] + 10);
    test_assert(top[1] > FV_WALL - 20);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** Deviation of the green of the columns of a square capture along them, between two pairs of
 * columns, left and right of the center, over the rows inside a margin of 4 pixels: the root
 * mean square of each pixel's difference from the mean of its column, so the fade across the
 * columns does not count.
 *
 * @param px The pixels
 * @param from First column of the left band, mirrored for the right one
 * @param to Column after the last of the left band
 * @return The deviation
 */
static double fv_band_deviation(
    const unsigned char *px,
    int32_t from,
    int32_t to)
{
    double sq = 0;
    int32_t x, y, side, count = 0;
    for (x = from; x < to; x ++) {
        for (side = 0; side < 2; side ++) {
            int32_t c = side ? FV_SIZE - 1 - x : x;
            double sum = 0;
            for (y = 4; y < FV_SIZE - 4; y ++) {
                sum += fv_px(px, c, y)[1];
            }

            double mean = sum / (FV_SIZE - 8);
            for (y = 4; y < FV_SIZE - 4; y ++) {
                double d = fv_px(px, c, y)[1] - mean;
                sq += d * d;
                count ++;
            }
        }
    }

    return sqrt(sq / count);
}

/** An orthographic camera inside a noisy volume narrow along X looks at a wall a few units
 * away inside it: the pixels of the rays through the faded border at the sides vary more along
 * the border with an edge_noise of 1 than without, and the center, whose rays stay deeper
 * inside than edge_fade, is unchanged. */
void FogVolume_edge_noise(void) {
    // fog_volume/falloff
    const char *file = "fog_edge_noise.png";
    unsigned char *px[2];
    int32_t k;
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, 7, 40, FV_WALL);
    ecs_entity_t e = fv_volume(world, (float[]){0, 0, 0}, (float[]){7, 20, 20}, 0.8f, 1);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->edge_fade = 5;
    f->noise_strength = 1;
    f->noise_scale = 4;
    ecs_modified(world, e, FogVolume);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, e, FogVolume)->edge_noise = (float)k;
        ecs_modified(world, e, FogVolume);
        px[k] = fv_render(world, file);
    }

    ecs_fini(world);

    /* The fade between x 2 and 7, 4 pixels a unit from the center of the image */
    double border[2];
    for (k = 0; k < 2; k ++) {
        border[k] = fv_band_deviation(px[k], 4, 20);
    }

    printf("border deviation edge_noise 0 %.2f, 1 %.2f, center %d %d\n", border[0], border[1],
        fv_px(px[0], 32, 32)[1], fv_px(px[1], 32, 32)[1]);
    test_assert(border[1] > border[0] * 1.5 + 1.0);
    test_assert(fv_px(px[0], 32, 32)[1] < FV_WALL - 20);
    fv_expect(fv_px(px[1], 32, 32), fv_px(px[0], 32, 32)[1], 1);
    fv_expect(fv_px(px[1], 31, 31), fv_px(px[0], 31, 31)[1], 1);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

/** Add a white unbounded fog volume at a height.
 *
 * @param world The world
 * @param y Height of the entity, the base of its height falloff
 * @param density Extinction per unit at that height
 * @param absorption Share of the extinction that is absorbed
 * @param falloff Its height_falloff
 * @return The volume
 */
static ecs_entity_t fv_unbounded(
    ecs_world_t *world,
    float y,
    float density,
    float absorption,
    float falloff)
{
    ecs_entity_t e = fv_volume(world, (float[]){0, y, 0}, (float[]){1, 1, 1}, density,
        absorption);
    FogVolume *f = ecs_get_mut(world, e, FogVolume);
    f->shape = FogVolumeUnbounded;
    f->height_falloff = falloff;
    f->asymmetry = 0;
    ecs_modified(world, e, FogVolume);

    return e;
}

/** Add a perspective camera at a position, turned about +X.
 *
 * @param world The world
 * @param pos Position of the camera
 * @param pitch Rotation about +X, 0 looks down -Z, -pi/2 looks down -Y
 * @return The camera
 */
static ecs_entity_t fv_camera_at(
    ecs_world_t *world,
    const float pos[3],
    float pitch)
{
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {pos[0], pos[1], pos[2]});
    ecs_set(world, camera, Rotation, {pitch, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = FV_NEAR, .far_ = 1000});

    return camera;
}

/** The sky through an unbounded volume of uniform density takes the fog up to the fog distance
 * of the view, exp(-density * fog_distance), from a camera far from the entity. */
void FogVolume_unbounded_sky(void) {
    // fog_volume/unbounded
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = fv_camera_at(world, (float[]){500, 0, 800}, 0),
        .clear = {.enabled = true, .color = {FV_WALL, FV_WALL, FV_WALL, 255}},
        .lighting = {.enabled = true, .fog_volumes = true, .fog_distance = 50}});
    fv_unbounded(world, 0, 0.02f, 1, 0);
    unsigned char *px = fv_render(world, "fog_unbounded_sky.png");
    int32_t want = fv_srgb(fv_lin(FV_WALL) * expf(-0.02f * 50.0f));
    printf("unbounded sky: got %d, analytic %d\n", fv_px(px, 32, 32)[1], want);
    test_assert(abs((int32_t)fv_px(px, 32, 32)[1] - want) <= 10);
    test_assert(fv_px(px, 32, 32)[1] < FV_WALL - 40);
    stbi_image_free(px);

    ecs_fini(world);
}

/** Geometry closer than the fog distance is fogged over its distance from the camera, wherever
 * the camera is. */
void FogVolume_unbounded_geometry(void) {
    // fog_volume/unbounded
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 3000, 0), true);
    fv_wall(world, 0, 2980, 40, FV_WALL);
    fv_unbounded(world, 0, 0.05f, 1, 0);
    unsigned char *px = fv_render(world, "fog_unbounded_geometry.png");
    int32_t want = fv_srgb(fv_lin(FV_WALL) * expf(-0.05f * 19.9f));
    printf("unbounded geometry: got %d, analytic %d\n", fv_px(px, 32, 32)[1], want);
    test_assert(abs((int32_t)fv_px(px, 32, 32)[1] - want) <= 12);
    stbi_image_free(px);
    box_render_gpu_stats_t before = fv_frames(world, 0);
    box_render_gpu_stats_t after = fv_frames(world, 1);
    test_int(after.count.fog_volumes - before.count.fog_volumes, 1);
    test_int(after.count.errors, before.count.errors);

    ecs_fini(world);
}

/** With a height falloff, a view looking down at the ground from 40 units above the base is less
 * fogged than a view at the base looking at a wall as far away, by the density integrated over
 * the heights of the ray. The ground is far beside the wall, out of the view of the other. */
void FogVolume_unbounded_height_falloff(void) {
    // fog_volume/unbounded
    const float density = 0.05f, falloff = 0.1f, distance = 40;
    int32_t got[2], k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t cameras[2] = {
        fv_camera(world, 0, 0),
        fv_camera_at(world, (float[]){500, distance, 0}, -(float)GLM_PI_2)
    };
    ecs_entity_t view = fv_view(world, cameras[0], true);
    fv_wall(world, 0, -distance - 0.1f, 200, FV_WALL);
    ecs_entity_t ground = ecs_new(world);
    ecs_set(world, ground, Position, {500, -0.1f, 0});
    ecs_set(world, ground, Box, {200, 0.2f, 200});
    ecs_set(world, ground, Rgb, {0, 0, 0});
    ecs_set(world, ground, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, ground, Emissive, {.strength = 1, .color = {FV_WALL, FV_WALL, FV_WALL}});
    fv_unbounded(world, 0, density, 1, falloff);
    for (k = 0; k < 2; k ++) {
        ecs_get_mut(world, view, View)->camera = cameras[k];
        ecs_modified(world, view, View);
        unsigned char *px = fv_render(world, "fog_unbounded_falloff.png");
        got[k] = fv_px(px, 32, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    int32_t high = fv_srgb(fv_lin(FV_WALL) *
        expf(-density * (1.0f - expf(-falloff * distance)) / falloff));
    printf("unbounded falloff: base got %d, high got %d want %d\n", got[0], got[1], high);
    test_assert(got[0] < FV_WALL - 60);
    test_assert(abs(got[1] - high) <= 12);
    test_assert(got[1] > got[0] + 40);
}

/** A caster between the sun and an unbounded volume leaves a dark shape in the fog under it,
 * out to where the shadows end. */
void FogVolume_unbounded_shadow_shaft(void) {
    // fog_volume/unbounded
    const char *file = "fog_unbounded_shaft.png";
    int32_t out[2][2], k;
    ecs_world_t *world = fv_world(0);
    ecs_entity_t view = fv_view(world, fv_camera(world, 0, 0), true);
    View *v = ecs_get_mut(world, view, View);
    v->shadows = fv_shadows;
    ecs_modified(world, view, View);
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    fv_unbounded(world, 0, 0.05f, 0, 0);
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_entity_t roof = ecs_new(world);
            ecs_set(world, roof, Position, {-20, 8, -25});
            ecs_set(world, roof, Box, {40, 0.5f, 70});
        }

        unsigned char *px = fv_render(world, file);
        out[k][0] = fv_px(px, 16, 32)[1];
        out[k][1] = fv_px(px, 48, 32)[1];
        stbi_image_free(px);
    }

    ecs_fini(world);

    printf("unbounded shaft: open %d %d, shaded %d %d\n", out[0][0], out[0][1], out[1][0],
        out[1][1]);
    test_assert(out[0][0] > 100);
    test_assert(abs(out[0][0] - out[0][1]) <= 6);
    test_assert(out[1][0] * 2 < out[0][0]);
    test_assert(abs(out[1][1] - out[0][1]) <= 8);
}

/** A bounded volume in the view of an unbounded one adds its own fog: the wall through the box
 * is fogged by both, the wall beside it by the unbounded volume alone. */
void FogVolume_unbounded_with_bounded(void) {
    // fog_volume/unbounded
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_camera(world, 0, 0), true);
    fv_wall(world, 0, -20, 60, FV_WALL);
    fv_unbounded(world, 0, 0.01f, 1, 0);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){3, 3, 2}, 0.3f, 1);
    unsigned char *px = fv_render(world, "fog_unbounded_bounded.png");
    int32_t center = fv_px(px, 32, 32)[1], side = fv_px(px, 4, 32)[1];
    printf("unbounded with bounded: center %d, side %d\n", center, side);
    test_assert(side < FV_WALL - 5);
    test_assert(center < side - 40);
    stbi_image_free(px);
    box_render_gpu_stats_t before = fv_frames(world, 0);
    box_render_gpu_stats_t after = fv_frames(world, 1);
    test_int(after.count.fog_volumes - before.count.fog_volumes, 2);

    ecs_fini(world);
}

/** An orthographic camera sees the unbounded volume fog the wall evenly over its depth. */
void FogVolume_unbounded_orthographic(void) {
    // fog_volume/unbounded
    ecs_world_t *world = fv_world(0);
    fv_view(world, fv_ortho(world), true);
    fv_wall(world, 0, -10, 40, FV_WALL);
    fv_unbounded(world, 0, 0.04f, 1, 0);
    unsigned char *px = fv_render(world, "fog_unbounded_ortho.png");
    int32_t center = fv_px(px, 32, 32)[1];
    printf("unbounded orthographic: center %d\n", center);
    test_assert(center < FV_WALL - 40);
    fv_expect(fv_px(px, 4, 4), center, 2);
    fv_expect(fv_px(px, 60, 52), center, 2);
    stbi_image_free(px);

    ecs_fini(world);
}

/** A HeightFog that is the first effect of a view with fog volumes is applied by the apply draw
 * of the volumes, after them, without its step, as the resolve pass after the forward pass
 * applied it: on the wall through the volume, on the wall beside it and on the sky. The view
 * renders the fog first, then a vignette that changes nothing, and then the other way around,
 * both in one resolve pass. */
void FogVolume_height_fog_in_apply(void) {
    // fog_volume/draw
    const char *file = "fog_height_fog.png";
    unsigned char *px[2];
    int32_t passes[2], x, y, c, k, most = 0;
    ecs_world_t *world = fv_world(0.3f);
    ecs_entity_t fog = ecs_new(world);
    ecs_set(world, fog, HeightFog, {.density = 0.03f, .falloff = 0, .max_opacity = 1,
        .color = {255, 160, 80}, .ambient_inscatter = 1});
    ecs_entity_t vignette = ecs_new(world);
    ecs_set(world, vignette, Vignette, {.intensity = 0, .radius = 0.75f, .smoothness = 0.45f,
        .roundness = 1, .center = {0.5f, 0.5f}});
    ecs_entity_t camera = fv_camera(world, 0, 0);
    ecs_entity_t view = ecs_new(world);
    fv_wall(world, 0, -20, 16, FV_WALL);
    fv_volume(world, (float[]){0, 0, -10}, (float[]){3, 3, 3}, 0.1f, 0);
    for (k = 0; k < 2; k ++) {
        View value = {.camera = camera,
            .clear = {.enabled = true, .color = {0, 0, 0, 255}},
            .lighting = {.enabled = true, .fog_volumes = true}};
        ecs_vec_init_t(NULL, &value.effects, ViewEffect, 2);
        *ecs_vec_append_t(NULL, &value.effects, ViewEffect) = (ViewEffect){
            .enabled = true, .effect = k ? vignette : fog };
        *ecs_vec_append_t(NULL, &value.effects, ViewEffect) = (ViewEffect){
            .enabled = true, .effect = k ? fog : vignette };
        ecs_set_ptr(world, view, View, &value);
        ecs_vec_fini_t(NULL, &value.effects, ViewEffect);
        px[k] = fv_render(world, file);
        box_render_gpu_stats_t before = fv_frames(world, 0);
        box_render_gpu_stats_t after = fv_frames(world, 1);
        passes[k] = after.count.api.render_passes - before.count.api.render_passes;
        test_int(after.count.errors, before.count.errors);
    }

    ecs_fini(world);

    for (y = 0; y < FV_SIZE; y ++) {
        for (x = 0; x < FV_SIZE; x ++) {
            for (c = 0; c < 3; c ++) {
                most = glm_imax(most, abs(fv_px(px[0], x, y)[c] - fv_px(px[1], x, y)[c]));
            }
        }
    }

    printf("height fog in apply: largest difference %d, passes %d and %d\n", most,
        passes[0], passes[1]);
    test_assert(most <= 2);
    test_int(passes[0], passes[1]);

    // The fog shows: the sky takes its color, the wall beside the volume is between
    const unsigned char *sky = fv_px(px[0], 2, 2);
    test_assert(sky[0] > sky[2] + 60);
    const unsigned char *wall = fv_px(px[0], 32, 20);
    test_assert(wall[0] > wall[2] + 10);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}
