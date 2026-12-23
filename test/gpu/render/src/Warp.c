/**
 * @file Warp.c
 * @brief A view draws what it sees through a warp itself: the far side looks as it does from the
 * place the warp takes the eye to, and what stands before the warp stays before it.
 *
 * Seen from above, x to the right and z down: room a and the larger room b, 100 apart, each with
 * one end of a warp. The eye in a looks along -z at the end in a. The warp takes it to z 11 in b,
 * where a test may put it to see b directly.
 *
 *   z -9                       +-----------+
 *   z  0  +----red----+        |   green   |
 *   z  2  |   =ga=    |        |           |
 *   z  5  |           |        |   =gb=    |
 *   z  8  |     o     |        |           |
 *   z 11  +-----------+        |    (o)    |
 *   z 19                       +-----------+
 *        x -5         5      x 91        109
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"
#include "captures.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Width in pixels of the images */
#define WARP_WIDTH (192)

/** Height in pixels of the images */
#define WARP_HEIGHT (128)

/** Seconds of a frame */
#define WARP_DELTA (1.0f / 60.0f)

/** Frames rendered before an image is checked */
#define WARP_SETTLE (6)

/** Pixels left and right, and above and below the middle that lie well within the opening */
#define WARP_INSIDE_X (24)
#define WARP_INSIDE_Y (30)

/** Largest channel difference of a pixel seen through the warp and directly */
#define WARP_CLOSE (6)

/** Pixels of the opening that may differ more, such as those of an edge */
#define WARP_EDGES (30)

/** Least pixels of the opening the thing a case adds to b changes */
#define WARP_SHOWS (100)

/** The names every script uses */
#define WARP_USING \
    "using box.transform\n" \
    "using box.geometry\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.material\n" \
    "using box.light\n" \
    "using box.text\n" \
    "using box.particle\n"

/** The rooms, a bright lamp beside the opening in a and one in b */
static const char *warp_rooms =
    WARP_USING
    "rooms {\n"
    "  a { Sector: {shape: [{-5, 0}, {5, 0}, {5, 11}, {-5, 11}], height: 3} }\n"
    "  b { Sector: {shape: [{91, -9}, {109, -9}, {109, 19}, {91, 19}], height: 3} }\n"
    "  red {\n"
    "    Position: {0, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {255, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 0, 0}}; (InSector, a)\n"
    "  }\n"
    "  green {\n"
    "    Position: {100, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {40, 200, 60}; (InSector, b)\n"
    "  }\n"
    "  lamp_a { Position: {1.5, 2, 4}; PointLight: {intensity: 200, range: 20}; (InSector, a) }\n"
    "  lamp_b { Position: {102, 2.4, 4}; PointLight: {intensity: 60, range: 20}; (InSector, b) }\n"
    "}\n";

/** The warp from ga in a to gb in b */
static const char *warp_ends =
    WARP_USING
    "rooms {\n"
    "  ga {\n"
    "    Position: {0, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: rooms.a}\n"
    "  }\n"
    "  gb {\n"
    "    Position: {100, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: rooms.b, link: ga}\n"
    "  }\n"
    "}\n";

/** Create a headless world with the rooms and a view of them that renders into an image file of
 * the temporary folder.
 *
 * @param file Image file
 * @param room Name of the room the eye stands in
 * @param x Where the eye stands along x
 * @param z Where it stands along z, looking along -z
 * @return The world
 */
static ecs_world_t* warp_world(
    const char *file,
    const char *room,
    float x,
    float z)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});

    test_int(ecs_script_run(world, "rooms", warp_rooms, NULL), 0);

    ecs_entity_t c = ecs_new(world);
    ecs_set(world, c, Position, {x, 1.2f, z});
    ecs_set(world, c, Rotation, {0, 0, 0});
    ecs_add_pair(world, c, InSector, ecs_lookup(world, room));
    ecs_set(world, c, Camera, {.fov = 40, .near_ = 0.05f, .far_ = 300});

    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *v = ecs_get_mut(world, view, View);
    v->camera = c;
    v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
    v->lighting.enabled = true;
    v->culling.enabled = true;
    v->culling.portals = true;
    ecs_modified(world, view, View);

    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = WARP_WIDTH, .height = WARP_HEIGHT,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});

    return world;
}

/** Render WARP_SETTLE frames, the last into the image file, and load it.
 *
 * @param world The world, which is deleted
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_frame(
    ecs_world_t *world,
    const char *file)
{
    box_render_gpu_stats_t stats;
    for (int32_t i = 0; i < WARP_SETTLE; i ++) {
        ecs_progress(world, WARP_DELTA);
        box_render_sync(world);
    }

    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.count.errors, 0);
    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *result = stbi_load(path, &w, &h, &n, 4);
    test_assert(result != NULL);
    test_int(w, WARP_WIDTH);
    test_int(h, WARP_HEIGHT);
    ecs_os_free(path);
    ecs_fini(world);

    return result;
}

/** Render room a with the warp from z 8.
 *
 * @param file Image file
 * @param script What else is in the rooms, NULL for nothing
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_through(
    const char *file,
    const char *script)
{
    ecs_world_t *world = warp_world(file, "rooms.a", 0, 8);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    if (script) {
        test_int(ecs_script_run(world, "more", script, NULL), 0);
    }

    return warp_frame(world, file);
}

/** Render room b from where the warp takes the eye, without the warp.
 *
 * @param file Image file
 * @param script What else is in the rooms, NULL for nothing
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_directly(
    const char *file,
    const char *script)
{
    ecs_world_t *world = warp_world(file, "rooms.b", 100, 11);
    if (script) {
        test_int(ecs_script_run(world, "more", script, NULL), 0);
    }

    return warp_frame(world, file);
}

/** Get a pixel of an image.
 *
 * @param image The image
 * @param x Pixels right of the middle
 * @param y Pixels below the middle
 * @return Its RGBA
 */
static const unsigned char* warp_pixel(
    const unsigned char *image,
    int32_t x,
    int32_t y)
{
    return &image[((WARP_HEIGHT / 2 + y) * WARP_WIDTH + WARP_WIDTH / 2 + x) * 4];
}

/** Count the pixels within the opening that differ by more than WARP_CLOSE.
 *
 * @param a An image
 * @param b Another
 * @return The pixels
 */
static int32_t warp_differ(
    const unsigned char *a,
    const unsigned char *b)
{
    int32_t x, y, i, result = 0;
    for (y = -WARP_INSIDE_Y; y <= WARP_INSIDE_Y; y ++) {
        for (x = -WARP_INSIDE_X; x <= WARP_INSIDE_X; x ++) {
            int32_t most = 0;
            for (i = 0; i < 3; i ++) {
                int32_t d = abs(warp_pixel(a, x, y)[i] - warp_pixel(b, x, y)[i]);
                most = ECS_MAX(most, d);
            }

            result += most > WARP_CLOSE;
        }
    }

    return result;
}

/** Test that a thing in b looks the same through the warp as directly, and that it shows.
 *
 * @param script Script of the thing
 */
static void warp_matches(
    const char *script)
{
    unsigned char *plain = warp_directly("warp_plain.png", NULL);
    unsigned char *direct = warp_directly("warp_direct.png", script);
    unsigned char *through = warp_through("warp_through.png", script);
    int32_t shows = warp_differ(plain, direct), differ = warp_differ(direct, through);
    printf("changes %d pixels, %d differ through the warp\n", shows, differ);
    test_assert(shows >= WARP_SHOWS);
    test_assert(differ <= WARP_EDGES);

    stbi_image_free(plain);
    stbi_image_free(direct);
    stbi_image_free(through);
}

void Warp_solid_matches(void) {
    // portals/warp
    /* A lit box beyond the warp. The lamp of a stands beside the opening and does not light it. */
    warp_matches(WARP_USING
        "rooms { box { Position: {100.3, 1, 2}; Rotation: {0, 0.5, 0}; Box: {0.8, 1.2, 0.8}\n"
        "  Rgb: {200, 180, 40}; (InSector, rooms.b) } }\n");
}

void Warp_blended_matches(void) {
    // portals/warp
    warp_matches(WARP_USING
        "rooms { pane { Position: {100, 1.2, 3}; Box: {1, 1.4, 0.05}; Rgb: {255, 40, 200}\n"
        "  Opacity: {0.5}; BlendMode: AlphaBlend; (InSector, rooms.b) } }\n");
}

void Warp_glass_matches(void) {
    // portals/warp
    /* The glass bends what stands behind it, which it reads from the snapshot of its view */
    warp_matches(WARP_USING
        "rooms {\n"
        "  bar { Position: {100, 1.2, 1}; Box: {0.3, 2, 0.3}; Rgb: {250, 60, 20}\n"
        "    (InSector, rooms.b) }\n"
        "  glass { Position: {100, 1.2, 3}; Sphere: {radius: 0.6}; Rgb: {180, 220, 255}\n"
        "    PbrMaterial: {roughness: 0.02}\n"
        "    Transmission: {transmission_factor: 1, ior: 1.3}\n"
        "    (InSector, rooms.b) }\n"
        "}\n");
}

void Warp_text_matches(void) {
    // portals/warp
    warp_matches(WARP_USING
        "rooms {\n"
        "  sign { Position: {100, 1.2, 3}; Rect: {1.2, 0.8}; Rgb: {250, 250, 120}\n"
        "    (InSector, rooms.b) }\n"
        "  word { Position: {99.6, 1.4, 3.1}; Text: {value: \"GATE\", size: 0.4}\n"
        "    Rgb: {20, 20, 20}; (InSector, rooms.b) }\n"
        "}\n");
}

void Warp_particles_match(void) {
    // portals/warp
    warp_matches(WARP_USING
        "rooms { puff { Position: {100, 1.2, 3}; (InSector, rooms.b)\n"
        "  Emitter: {max: 1, rate: 60, direction: {0, 0, 0}, lifetime: {100, 100},\n"
        "    size: {1.2, 1.2}, color: {250, 120, 20}} } }\n");
}

void Warp_water_matches(void) {
    // portals/warp
    warp_matches(WARP_USING
        "rooms { pool { Position: {100, 0.7, 2.5}; Rotation: {-1.5708, 0, 0}; Quad: {4, 3}\n"
        "  PbrMaterial: {roughness: 0.05}; (InSector, rooms.b)\n"
        "  Water: {shallow_color: {40, 120, 160}, deep_color: {10, 40, 80}, depth: 1,\n"
        "    visibility: 2, absorption: {200, 150, 120}, refraction: 0.05,\n"
        "    foam_color: {255, 255, 255}, foam_width: 0, foam_scale: 1} } }\n");
}

void Warp_fog_volume_matches(void) {
    // portals/warp
    warp_matches(WARP_USING
        "rooms { mist { Position: {100, 1.2, 2}; (InSector, rooms.b)\n"
        "  FogVolume: {extent: {3, 2, 1.5}, density: 0.5, color: {120, 160, 255}} } }\n");
}

void Warp_fogged_sector_matches(void) {
    // portals/warp
    /* The fog of b starts at the far end for neither eye: both are 11 along z in it */
    warp_matches(WARP_USING
        "rooms { b {\n"
        "  Sector: {shape: [{91, -9}, {109, -9}, {109, 19}, {91, 19}], height: 3,\n"
        "    fog: {0.3, 0.4, 0.9, 0.1}}\n"
        "} }\n");
}

void Warp_background_around(void) {
    // portals/warp
    /* A room under a sky of its own: the background of its view stays out of the opening. */
    ecs_world_t *world = warp_world("warp_background.png", "rooms.a", 0, 8);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    test_int(ecs_script_run(world, "more", WARP_USING
        "rooms { a { Sector: {shape: [{-5, 0}, {5, 0}, {5, 11}, {-5, 11}], height: 3,\n"
        "  sun: 1, apart: true} } }\n", NULL), 0);
    ecs_delete(world, ecs_lookup(world, "rooms.red"));
    ecs_entity_t sky = ecs_new(world), view = 0;
    ecs_singleton_set(world, Scene, {.environment = true});
    ecs_set(world, sky, Environment, {.resolution = 16});
    ecs_set(world, sky, EnvironmentImage, {.path = "test/assets/environments/axes.hdr"});
    ecs_iter_t it = ecs_each(world, View);
    while (ecs_each_next(&it)) {
        view = it.entities[0];
    }

    View *v = ecs_get_mut(world, view, View);
    v->lighting.environment.source = sky;
    v->lighting.environment.intensity = 1;
    v->lighting.environment.background = true;
    ecs_modified(world, view, View);

    const EnvironmentStatus *status = NULL;
    for (int32_t i = 0; i < 100 && !(status && status->version); i ++) {
        ecs_progress(world, WARP_DELTA);
        box_render_sync(world);
        status = ecs_get(world, sky, EnvironmentStatus);
    }

    unsigned char *image = warp_frame(world, "warp_background.png");
    const unsigned char *around = warp_pixel(image, 80, 0), *inside = warp_pixel(image, 0, 0);
    printf("around %d %d %d, inside %d %d %d\n", around[0], around[1], around[2], inside[0],
        inside[1], inside[2]);
    test_assert(around[0] >= 128 && around[1] >= 128 && around[2] < 64);
    test_assert(inside[1] >= 32 && inside[1] > 2 * inside[0]);
    stbi_image_free(image);
}

void Warp_solid_before(void) {
    // portals/warp
    /* A solid bar before the warp hides the far side, one behind it in a does not show. */
    unsigned char *image = warp_through("warp_before.png", WARP_USING
        "rooms {\n"
        "  before { Position: {-0.4, 1.2, 3}; Box: {0.3, 3, 0.1}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, rooms.a) }\n"
        "  behind { Position: {0.4, 1.2, 1.5}; Box: {0.3, 3, 0.1}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, rooms.a) }\n"
        "}\n");
    const unsigned char *before = warp_pixel(image, -14, 0), *behind = warp_pixel(image, 11, 0);
    test_assert(before[2] >= 192 && before[1] < 128);
    test_assert(behind[1] >= 32 && behind[1] > 2 * behind[2]);
    stbi_image_free(image);
}

void Warp_glass_before(void) {
    // portals/warp
    /* A blended pane before the warp tints the far side, one behind it in a does not. */
    const char *script = WARP_USING
        "rooms {\n"
        "  before { Position: {-0.4, 1.2, 3}; Box: {0.3, 3, 0.05}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; Opacity: {0.5}; BlendMode: AlphaBlend\n"
        "    (InSector, rooms.a) }\n"
        "  behind { Position: {0.4, 1.2, 1.5}; Box: {0.3, 3, 0.05}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; Opacity: {0.5}; BlendMode: AlphaBlend\n"
        "    (InSector, rooms.a) }\n"
        "}\n";
    unsigned char *plain = warp_through("warp_plain.png", NULL);
    unsigned char *image = warp_through("warp_glass.png", script);
    const unsigned char *before = warp_pixel(image, -14, 0), *behind = warp_pixel(image, 11, 0);
    test_assert(before[2] >= 64);
    test_assert(before[1] >= 16 && before[1] < warp_pixel(plain, -14, 0)[1]);
    test_assert(abs(behind[1] - warp_pixel(plain, 11, 0)[1]) <= WARP_CLOSE);
    test_assert(abs(behind[2] - warp_pixel(plain, 11, 0)[2]) <= WARP_CLOSE);
    stbi_image_free(plain);
    stbi_image_free(image);
}

void Warp_cut_at_far_end(void) {
    // portals/warp
    /* What stands in b between the eye and gb is not seen: solid, blended, text or particles. */
    unsigned char *plain = warp_through("warp_plain.png", NULL);
    unsigned char *image = warp_through("warp_cut.png", WARP_USING
        "rooms {\n"
        "  solid { Position: {100, 0.6, 5.5}; Box: {2, 0.6, 0.1}; Rgb: {255, 0, 255}\n"
        "    (InSector, rooms.b) }\n"
        "  pane { Position: {100, 1.3, 5.5}; Box: {2, 0.6, 0.1}; Rgb: {255, 0, 255}\n"
        "    Opacity: {0.5}; BlendMode: AlphaBlend; (InSector, rooms.b) }\n"
        "  sign { Position: {100, 1.9, 5.5}; Rect: {2, 0.4}; Rgb: {255, 0, 255}\n"
        "    (InSector, rooms.b) }\n"
        "  puff { Position: {100, 1.2, 6}; (InSector, rooms.b)\n"
        "    Emitter: {max: 1, rate: 60, direction: {0, 0, 0}, lifetime: {100, 100},\n"
        "      size: {0.8, 0.8}, color: {255, 0, 255}} }\n"
        "}\n");
    int32_t differ = warp_differ(plain, image);
    printf("%d pixels differ\n", differ);
    test_assert(differ <= WARP_EDGES);
    stbi_image_free(plain);
    stbi_image_free(image);
}

void Warp_eye_at_opening(void) {
    // portals/warp
    /* The eye stands 0.03 before ga, within its near distance: all it sees is b. */
    ecs_world_t *world = warp_world("warp_eye.png", "rooms.a", 0, 2.03f);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    unsigned char *image = warp_frame(world, "warp_eye.png");
    int32_t x;
    for (x = -80; x <= 80; x += 20) {
        test_assert(warp_pixel(image, x, 0)[1] >= 32);
        test_assert(warp_pixel(image, x, 0)[1] > 2 * warp_pixel(image, x, 0)[0]);
    }

    stbi_image_free(image);
}

void Warp_same_sector_twice(void) {
    // portals/warp
    /* Both ends stand in b: the eye sees b directly and, through the warp, a blue box in it that
     * stands far to the side. Beside the opening is the green wall behind it. */
    ecs_world_t *world = warp_world("warp_twice.png", "rooms.b", 95, 8);
    test_int(ecs_script_run(world, "twice", WARP_USING
        "rooms {\n"
        "  here {\n"
        "    Position: {95, 1.2, 2}\n"
        "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: rooms.b}\n"
        "  }\n"
        "  there {\n"
        "    Position: {105, 1.2, 5}\n"
        "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: rooms.b,\n"
        "      link: here}\n"
        "  }\n"
        "  box { Position: {105, 1.2, 3}; Box: {0.8, 0.8, 0.8}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, rooms.b) }\n"
        "}\n", NULL), 0);
    unsigned char *image = warp_frame(world, "warp_twice.png");
    const unsigned char *middle = warp_pixel(image, 0, 0), *beside = warp_pixel(image, 40, 0);
    test_assert(middle[2] >= 192 && middle[1] < 32);
    test_assert(beside[1] >= 32 && beside[1] > 2 * beside[2]);
    stbi_image_free(image);
}

void Warp_two_overlap(void) {
    // portals/warp
    /* A second warp to a blue room c stands beside ga, nearer to the eye, so it covers the right
     * half of ga: left is the green of b, right the blue of c, beside both the red of a. */
    ecs_world_t *world = warp_world("warp_two.png", "rooms.a", 0, 8);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    test_int(ecs_script_run(world, "two", WARP_USING
        "rooms {\n"
        "  c { Sector: {shape: [{195, 0}, {205, 0}, {205, 10}, {195, 10}], height: 3} }\n"
        "  blue { Position: {200, 1.5, 0.5}; Box: {10, 6, 0.2}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, c) }\n"
        "  gc {\n"
        "    Position: {1, 1.2, 3}\n"
        "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: rooms.a}\n"
        "  }\n"
        "  gd {\n"
        "    Position: {200, 1.2, 5}\n"
        "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: c, link: gc}\n"
        "  }\n"
        "}\n", NULL), 0);
    unsigned char *image = warp_frame(world, "warp_two.png");
    const unsigned char *left = warp_pixel(image, -14, 0), *right = warp_pixel(image, 14, 0);
    const unsigned char *beside = warp_pixel(image, -60, 0);
    test_assert(left[1] >= 32 && left[1] > 2 * left[0] && left[1] > 2 * left[2]);
    test_assert(right[2] >= 192 && right[1] < 32);
    test_assert(beside[0] >= 192 && beside[1] < 64);
    stbi_image_free(image);
}

/** Rooms c and d and the warps b1 to c1 from b and c2 to d1 from c, each behind the end one comes
 * out of, so the eye in a sees them in a row. The backdrop of c is blue, that of d yellow. */
static const char *warp_row =
    WARP_USING
    "rooms {\n"
    "  c { Sector: {shape: [{191, -9}, {209, -9}, {209, 19}, {191, 19}], height: 3} }\n"
    "  d { Sector: {shape: [{291, -9}, {309, -9}, {309, 19}, {291, 19}], height: 3} }\n"
    "  blue { Position: {200, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {0, 0, 0}\n"
    "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, c) }\n"
    "  yellow { Position: {300, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {0, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 255, 0}}; (InSector, d) }\n"
    "  b1 {\n"
    "    Position: {100, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {1.6, 2}, normal: {0, 0, -1}, front: rooms.b}\n"
    "  }\n"
    "  c1 {\n"
    "    Position: {200, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {1.6, 2}, normal: {0, 0, 1}, front: c, link: b1}\n"
    "  }\n"
    "  c2 {\n"
    "    Position: {200, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {1.6, 2}, normal: {0, 0, -1}, front: c}\n"
    "  }\n"
    "  d1 {\n"
    "    Position: {300, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {1.6, 2}, normal: {0, 0, 1}, front: d, link: c2}\n"
    "  }\n"
    "}\n";

void Warp_two_in_a_row(void) {
    // portals/warp
    /* Through ga the eye sees b1 in b and through that c, its blue backdrop. The third warp of
     * the row, c2, does not show d: what stands behind it in c does. Around b1 b is green. */
    unsigned char *image = warp_through("warp_row.png", warp_row);
    const unsigned char *middle = warp_pixel(image, 0, 0), *around = warp_pixel(image, 21, 0);
    test_assert(middle[2] >= 192 && middle[0] < 32 && middle[1] < 32);
    test_assert(around[1] >= 32 && around[1] > 2 * around[2]);
    stbi_image_free(image);
}

/** Capture the camera of a view, or one no view renders, before the warp in a, and check that b
 * shows in the opening and a beside it.
 *
 * @param of_view Whether the camera is that of the view
 */
static void warp_captures(
    bool of_view)
{
    ecs_world_t *world = warp_world("warp_window.png", "rooms.a", 0, 8);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    ecs_iter_t it = ecs_each(world, Camera);
    test_assert(ecs_each_next(&it));
    ecs_entity_t camera = it.entities[0];
    ecs_iter_fini(&it);
    if (!of_view) {
        camera = ecs_clone(world, 0, camera, true);
    }

    char *path = flecs_asprintf("%s/warp_capture.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    for (int32_t i = 0; i < WARP_SETTLE; i ++) {
        ecs_progress(world, WARP_DELTA);
        box_render_sync(world);
    }

    test_int(box_render_capture(world, &(box_render_capture_desc_t){
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .width = WARP_WIDTH, .height = WARP_HEIGHT, .path = path}), 0);
    ecs_os_free(path);
    unsigned char *image = warp_frame(world, "warp_capture.png");
    const unsigned char *middle = warp_pixel(image, 0, 0), *beside = warp_pixel(image, -60, 0);
    test_assert(middle[1] >= 32 && middle[1] > 2 * middle[0]);
    test_assert(beside[0] >= 192 && beside[1] < 64);
    stbi_image_free(image);
}

void Warp_capture_of_view(void) {
    // portals/warp
    warp_captures(true);
}

void Warp_capture_without_view(void) {
    // portals/warp
    warp_captures(false);
}
