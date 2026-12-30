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

/** The rooms, a bright lamp beside the opening in a, behind its plane, and one in b, and the
 * shaders of what the cases add */
static const char *warp_rooms =
    WARP_USING
    "rooms {\n"
    "  a { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 11}, {-5, 11}], height: 3} }\n"
    "  b { Sector; AreaVolume: {shape: [{91, -9}, {109, -9}, {109, 19}, {91, 19}], height: 3} }\n"
    "  red {\n"
    "    Position: {0, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {255, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 0, 0}}; (InSector, a)\n"
    "  }\n"
    "  green {\n"
    "    Position: {100, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {40, 200, 60}; (InSector, b)\n"
    "  }\n"
    "  lamp_a { Position: {1.5, 2, 1.5}; PointLight: {intensity: 200, range: 20}; (InSector, a) }\n"
    "  lamp_b { Position: {102, 2.4, 4}; PointLight: {intensity: 60, range: 20}; (InSector, b) }\n"
    "  solids { MeshShader: {surfaces: true} }\n"
    "  panes { MeshShader: {blend: AlphaBlend} }\n"
    "  glasses { MeshShader: {transmission: true} }\n"
    "}\n";

/** The warp from ga in a to gb in b */
static const char *warp_ends =
    WARP_USING
    "rooms {\n"
    "  ga {\n"
    "    Position: {0, 1.2, 2}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
    "    PortalSides: {front: rooms.a}\n"
    "  }\n"
    "  gb {\n"
    "    Position: {100, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: rooms.b}\n"
    "    PortalLink: {portal: ga}\n"
    "  }\n"
    "}\n";

/** Create a headless world with a view that renders into an image file of the temporary folder.
 *
 * @param file Image file
 * @param rooms Script of the rooms
 * @param room Name of the room the eye stands in, NULL for outdoors
 * @param eye Where the eye stands
 * @param pitch Its rotation about x
 * @param yaw Its rotation about y, 0 to look along -z
 * @return The world
 */
static ecs_world_t* warp_world_of(
    const char *file,
    const char *rooms,
    const char *room,
    const float *eye,
    float pitch,
    float yaw)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});

    test_int(ecs_script_run(world, "rooms", rooms, NULL), 0);

    ecs_entity_t c = ecs_new(world);
    ecs_set(world, c, Position, {eye[0], eye[1], eye[2]});
    ecs_set(world, c, Rotation, {pitch, yaw, 0});
    if (room) {
        ecs_add_pair(world, c, InSector, ecs_lookup(world, room));
    }

    ecs_set(world, c, Camera, {.fov = 40, .near_ = 0.05f, .far_ = 300});

    ecs_entity_t view = ecs_entity(world, { .name = "eye" });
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
    return warp_world_of(file, warp_rooms, room, (vec3){x, 1.2f, z}, 0, 0);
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

/** Render a pool outdoors, which is where water draws, as warp_through and warp_directly do.
 *
 * @param file Image file
 * @param through Whether to look through the warp, else from where it takes the eye
 * @param pool Whether the pool has water
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_water(
    const char *file,
    bool through,
    bool pool)
{
    const char *rooms = WARP_USING
        "rooms {\n"
        "  a { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 11}, {-5, 11}], height: 3} }\n"
        "  wall { Position: {100, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {40, 200, 60} }\n"
        "  lamp { Position: {102, 2.4, 4}; PointLight: {intensity: 60, range: 20} }\n"
        "  solids { MeshShader: {surfaces: true} }\n"
        "  waters { MeshShader: {water: true} }\n"
        "}\n";
    const char *ends = WARP_USING
        "rooms {\n"
        "  ga {\n"
        "    Position: {0, 1.2, 2}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: rooms.a}\n"
        "  }\n"
        "  gb {\n"
        "    Position: {100, 1.2, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalLink: {portal: ga}\n"
        "  }\n"
        "}\n";
    const char *water = WARP_USING
        "rooms { pool { Position: {100, 0.7, 2.5}; Rotation: {-1.5708, 0, 0}; Quad: {4, 3}\n"
        "  PbrMaterial: {roughness: 0.05}\n"
        "  Water: {shallow_color: {40, 120, 160}, deep_color: {10, 40, 80}, depth: 1,\n"
        "    visibility: 2, absorption: {200, 150, 120}, refraction: 0.05,\n"
        "    foam_color: {255, 255, 255}, foam_width: 0, foam_scale: 1} } }\n";
    vec3 eye = { through ? 0 : 100, 1.2f, through ? 8 : 11 };
    ecs_world_t *world = warp_world_of(file, rooms, through ? "rooms.a" : NULL, eye, 0, 0);
    if (through) {
        test_int(ecs_script_run(world, "ends", ends, NULL), 0);
    }

    if (pool) {
        test_int(ecs_script_run(world, "water", water, NULL), 0);
    }

    return warp_frame(world, file);
}

void Warp_water_matches(void) {
    // portals/warp
    unsigned char *plain = warp_water("warp_plain.png", false, false);
    unsigned char *direct = warp_water("warp_direct.png", false, true);
    unsigned char *through = warp_water("warp_through.png", true, true);
    int32_t shows = warp_differ(plain, direct), differ = warp_differ(direct, through);
    printf("changes %d pixels, %d differ through the warp\n", shows, differ);
    test_assert(shows >= WARP_SHOWS);
    test_assert(differ <= WARP_EDGES);

    stbi_image_free(plain);
    stbi_image_free(direct);
    stbi_image_free(through);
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
        "  Sector\n"
        "  AreaVolume: {shape: [{91, -9}, {109, -9}, {109, 19}, {91, 19}], height: 3}\n"
        "  SectorFog: {color: {0.3, 0.4, 0.9}, density: 0.1}\n"
        "} }\n");
}

void Warp_background_around(void) {
    // portals/warp
    /* A room under a sky of its own: the background of its view stays out of the opening. */
    ecs_world_t *world = warp_world("warp_background.png", "rooms.a", 0, 8);
    test_int(ecs_script_run(world, "ends", warp_ends, NULL), 0);
    test_int(ecs_script_run(world, "more", WARP_USING
        "rooms { a { SectorLight: {sun: 1}; SectorApart } }\n", NULL), 0);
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

void Warp_body_in_the_opening(void) {
    // portals/warp
    /* A body that passes gb is seen whole, also the half that is still on this side of it. */
    warp_matches(WARP_USING
        "rooms { ball { Position: {100, 1.2, 4.95}; Sphere: {radius: 0.3}\n"
        "  Rgb: {200, 180, 40}; PortalActor; (InSector, rooms.b) } }\n");
}

void Warp_body_in_the_opening_only(void) {
    // portals/warp
    /* What stands beside that body between the eye and gb is still not seen. */
    const char *ball = WARP_USING
        "rooms { ball { Position: {100, 1.2, 4.95}; Sphere: {radius: 0.3}\n"
        "  Rgb: {200, 180, 40}; PortalActor; (InSector, rooms.b) } }\n";
    const char *ring = WARP_USING
        "rooms { ball { Position: {100, 1.2, 4.95}; Sphere: {radius: 0.3}\n"
        "  Rgb: {200, 180, 40}; PortalActor; (InSector, rooms.b) }\n"
        "  ring { Position: {100, 1.8, 5.1}; Box: {2, 0.3, 0.1}; Rgb: {255, 0, 255}\n"
        "  (InSector, rooms.b) } }\n";
    unsigned char *plain = warp_through("warp_plain.png", ball);
    unsigned char *image = warp_through("warp_ring.png", ring);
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
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: rooms.b}\n"
        "  }\n"
        "  there {\n"
        "    Position: {105, 1.2, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: rooms.b}\n"
        "    PortalLink: {portal: here}\n"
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

void Warp_seen_through_two_doors(void) {
    // portals/warp
    /* The eye stands in a hall and sees one wide warp in a through two doors: through the left
     * one a red ball of glass in b, through the right one a blue box. */
    ecs_world_t *world = warp_world("warp_doors.png", "rooms.b", 0, 15);
    test_int(ecs_script_run(world, "doors", WARP_USING
        "rooms {\n"
        "  hall { Sector\n"
        "    AreaVolume: {shape: [{-5, 11}, {5, 11}, {5, 16}, {-5, 16}], height: 3} }\n"
        "  left {\n"
        "    Position: {-0.35, 1.2, 11}\n"
        "    Portal\n"
        "    AreaRect: {size: {0.5, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: hall, back: rooms.a}\n"
        "  }\n"
        "  right {\n"
        "    Position: {0.35, 1.2, 11}\n"
        "    Portal\n"
        "    AreaRect: {size: {0.5, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: hall, back: rooms.a}\n"
        "  }\n"
        "  wide {\n"
        "    Position: {0, 1.2, 2}\n"
        "    Portal\n"
        "    AreaRect: {size: {4, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: rooms.a}\n"
        "  }\n"
        "  end {\n"
        "    Position: {100, 1.2, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {4, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: rooms.b}\n"
        "    PortalLink: {portal: wide}\n"
        "  }\n"
        "  glass { Position: {98.6, 1.2, 2}; Sphere: {radius: 0.5}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {255, 0, 0}}\n"
        "    Transmission: {transmission_factor: 1, ior: 1.3}; (InSector, rooms.b) }\n"
        "  box { Position: {101.4, 1.2, 2}; Box: {0.8, 0.8, 0.8}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, rooms.b) }\n"
        "}\n", NULL), 0);
    ecs_entity_t eye = ecs_get(world, ecs_lookup(world, "eye"), View)->camera;
    ecs_remove_pair(world, eye, InSector, EcsWildcard);
    ecs_add_pair(world, eye, InSector, ecs_lookup(world, "rooms.hall"));
    unsigned char *image = warp_frame(world, "warp_doors.png");
    const unsigned char *left = warp_pixel(image, -15, 0), *right = warp_pixel(image, 15, 0);
    test_assert(left[0] >= 192 && left[2] < 64);
    test_assert(right[2] >= 192 && right[0] < 64);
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
        "  c {\n"
        "    Sector\n"
        "    AreaVolume: {shape: [{195, 0}, {205, 0}, {205, 10}, {195, 10}], height: 3}\n"
        "  }\n"
        "  blue { Position: {200, 1.5, 0.5}; Box: {10, 6, 0.2}; Rgb: {0, 0, 0}\n"
        "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, c) }\n"
        "  gc {\n"
        "    Position: {1, 1.2, 3}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: rooms.a}\n"
        "  }\n"
        "  gd {\n"
        "    Position: {200, 1.2, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: c}\n"
        "    PortalLink: {portal: gc}\n"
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
    "  c { Sector; AreaVolume: {shape: [{191, -9}, {209, -9}, {209, 19}, {191, 19}], height: 3} }\n"
    "  d { Sector; AreaVolume: {shape: [{291, -9}, {309, -9}, {309, 19}, {291, 19}], height: 3} }\n"
    "  blue { Position: {200, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {0, 0, 0}\n"
    "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSector, c) }\n"
    "  yellow { Position: {300, 1.5, 0.5}; Box: {18, 6, 0.2}; Rgb: {0, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 255, 0}}; (InSector, d) }\n"
    "  b1 {\n"
    "    Position: {100, 1.2, 2}\n"
    "    Portal\n"
    "    AreaRect: {size: {1.6, 2}, normal: {0, 0, -1}}\n"
    "    PortalSides: {front: rooms.b}\n"
    "  }\n"
    "  c1 {\n"
    "    Position: {200, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {1.6, 2}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: c}\n"
    "    PortalLink: {portal: b1}\n"
    "  }\n"
    "  c2 {\n"
    "    Position: {200, 1.2, 2}\n"
    "    Portal\n"
    "    AreaRect: {size: {1.6, 2}, normal: {0, 0, -1}}\n"
    "    PortalSides: {front: c}\n"
    "  }\n"
    "  d1 {\n"
    "    Position: {300, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {1.6, 2}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: d}\n"
    "    PortalLink: {portal: c2}\n"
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

/** Rooms lit by a lamp of the other side: hall holds the lamp behind the opening at z 2, lit lies
 * before it down to z -10, and the closet with a lamp of its own is behind a door of the hall at
 * z 8. In warp_lit_far lit is that room again, a quarter turn about y and 100 away */
static const char *warp_lit_hall =
    WARP_USING
    "rooms {\n"
    "  hall { Sector; AreaVolume: {shape: [{-5, 2}, {5, 2}, {5, 8}, {-5, 8}], height: 3} }\n"
    "  closet { Sector; AreaVolume: {shape: [{-5, 8}, {5, 8}, {5, 16}, {-5, 16}], height: 3} }\n"
    "  door {\n"
    "    Position: {0, 1.2, 8}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: hall, back: closet}\n"
    "  }\n"
    "}\n";

/** What stands in lit, before the opening */
#define WARP_LIT_THINGS \
    "    floor { Position: {0, -0.1, -4}; Box: {10, 0.2, 12}; Rgb: {220, 220, 220}\n" \
    "      (InSector, rooms.lit) }\n" \
    "    wall { Position: {0, 1.5, -9}; Box: {10, 3, 0.2}; Rgb: {220, 220, 220}\n" \
    "      (InSector, rooms.lit) }\n"

/** The opening as a plain portal, its front to be written into it */
static const char *warp_lit_near =
    "rooms {\n"
    "  lit { Sector; AreaVolume: {shape: [{-5, -10}, {5, -10}, {5, 2}, {-5, 2}], height: 3} }\n"
    "  opening {\n"
    "    Position: {0, 1.2, 2}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
    "    PortalSides: {back: lit%s}\n"
    "  }\n"
    "  place {\n"
    WARP_LIT_THINGS
    "  }\n"
    "}\n";

/** The opening as a warp, its front to be written into it */
static const char *warp_lit_far =
    "rooms {\n"
    "  lit { Sector; AreaVolume: {shape: [{90, -5}, {102, -5}, {102, 5}, {90, 5}], height: 3} }\n"
    "  place {\n"
    "    Position: {100, 0, 0}; Rotation: {0, 1.5707963, 0}\n"
    WARP_LIT_THINGS
    "    end {\n"
    "      Position: {0, 1.2, 2}\n"
    "      Portal\n"
    "      AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "      PortalSides: {front: rooms.lit}\n"
    "    }\n"
    "  }\n"
    "  opening {\n"
    "    Position: {0, 1.2, 2}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
    "    PortalSides: {%s}\n"
    "    PortalLink: {portal: place.end}\n"
    "  }\n"
    "}\n";

/** Render what a light behind the opening lights in lit, seen from beside the opening.
 *
 * @param file Image file
 * @param warp The opening is a warp
 * @param outdoors The opening leads outdoors, there is no hall
 * @param hall What is in the hall and the closet, such as the lamp
 * @param place What is before the opening, in place, NULL for nothing
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_lit_from(
    const char *file,
    bool warp,
    bool outdoors,
    const char *hall,
    const char *place)
{
    ecs_os_init();
    char *rooms = flecs_asprintf(warp ? warp_lit_far : warp_lit_near,
        outdoors ? "" : warp ? "front: hall" : ", front: hall");
    char *all = flecs_asprintf("%s%s", outdoors ? WARP_USING : warp_lit_hall, rooms);
    ecs_world_t *world = warp ? warp_world_of(file, all, "rooms.lit", (vec3){101, 2.2f, 0}, -0.3f,
        1.5707963f) : warp_world_of(file, all, "rooms.lit", (vec3){0, 2.2f, 1}, -0.3f, 0);

    ecs_os_free(all);
    ecs_os_free(rooms);
    ecs_get_mut(world, ecs_lookup(world, "eye"), View)->shadows.enabled = true;
    ecs_singleton_set(world, Scene, {.punctual_shadows = true});
    test_int(ecs_script_run(world, "lights", hall, NULL), 0);
    if (place) {
        test_int(ecs_script_run(world, "more", place, NULL), 0);
    }

    return warp_frame(world, file);
}

/** Render what a lamp of the hall lights in lit (warp_lit_from).
 *
 * @param file Image file
 * @param warp The opening is a warp
 * @param hall What is in the hall and the closet, such as the lamp
 * @param place What is before the opening, in place, NULL for nothing
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_lit(
    const char *file,
    bool warp,
    const char *hall,
    const char *place)
{
    return warp_lit_from(file, warp, false, hall, place);
}

/** Count the pixels of two images that differ by more than a difference.
 *
 * @param a An image
 * @param b Another
 * @param least The difference
 * @return The pixels
 */
static int32_t warp_lit_differ(
    const unsigned char *a,
    const unsigned char *b,
    int32_t least)
{
    int32_t i, result = 0;
    for (i = 0; i < WARP_WIDTH * WARP_HEIGHT; i ++) {
        result += abs(a[i * 4 + 1] - b[i * 4 + 1]) > least;
    }

    return result;
}

/** Test that light comes through a plain portal, and the same through a warp. Frees the images.
 *
 * @param dark The image without the light
 * @param plain The image with it behind a plain portal
 * @param warp The image with it behind a warp
 * @param edges Pixels that may differ
 */
static void warp_lights_match(
    unsigned char *dark,
    unsigned char *plain,
    unsigned char *warp,
    int32_t edges)
{
    int32_t lit = warp_lit_differ(dark, plain, 24), differ = warp_lit_differ(plain, warp, 8);
    printf("lights %d pixels, %d differ through the warp\n", lit, differ);
    test_assert(lit >= 1000);
    test_assert(differ <= edges);

    stbi_image_free(dark);
    stbi_image_free(plain);
    stbi_image_free(warp);
}

/** Test that lamps light the same through a warp as through a plain portal, and that they do.
 *
 * @param hall What is in the hall and the closet
 * @param place What is before the opening, in place, NULL for nothing
 * @param edges Pixels that may differ, such as those of the edge of a shadow
 */
static void warp_lights(
    const char *hall,
    const char *place,
    int32_t edges)
{
    warp_lights_match(warp_lit("warp_dark.png", true, "", place),
        warp_lit("warp_lit_plain.png", false, hall, place),
        warp_lit("warp_lit.png", true, hall, place), edges);
}

void Warp_lamp_lights(void) {
    // portals/warp
    warp_lights(WARP_USING
        "rooms { lamp { Position: {0.6, 2, 4.5}; PointLight: {intensity: 60, range: 20}\n"
        "  (InSector, rooms.hall) } }\n", NULL, 40);
}

void Warp_lamp_lights_particles_and_fog(void) {
    // portals/warp
    /* What stands in the light of the opening takes it as the floor does */
    const char *lamp = WARP_USING
        "rooms { lamp { Position: {0.6, 2, 4.5}; PointLight: {intensity: 60, range: 20}\n"
        "  (InSector, rooms.hall) } }\n";
    warp_lights(lamp, WARP_USING
        "rooms { place { puff { Position: {-0.6, 0.9, 0}; (InSector, rooms.lit)\n"
        "  Emitter: {max: 1, rate: 60, direction: {0, 0, 0}, lifetime: {100, 100},\n"
        "    size: {1.2, 1.2}}\n"
        "  Appearance: {lit: 1} } } }\n", 40);
    warp_lights(lamp, WARP_USING
        "rooms { place { mist { Position: {0, 1, 0}; (InSector, rooms.lit)\n"
        "  FogVolume: {extent: {1.5, 1, 1}, density: 0.5} } } }\n", 40);
}

void Warp_spot_lights(void) {
    // portals/warp
    /* The cone turns with the warp */
    warp_lights(WARP_USING
        "rooms { lamp { Position: {1, 2.2, 5}; Rotation: {0.3, 3.4, 0}\n"
        "  SpotLight: {intensity: 90, range: 20, inner_angle: 12, outer_angle: 20}\n"
        "  (InSector, rooms.hall) } }\n", NULL, 40);
}

void Warp_lamp_behind_door(void) {
    // portals/warp
    /* A door and then the warp: the light passes both */
    warp_lights(WARP_USING
        "rooms { lamp { Position: {0.2, 1.6, 9.5}; PointLight: {intensity: 200, range: 30}\n"
        "  (InSector, rooms.closet) } }\n", NULL, 40);
}

void Warp_lamp_shut(void) {
    // portals/warp
    unsigned char *dark = warp_lit("warp_dark.png", true, "", NULL);
    unsigned char *shut = warp_lit("warp_shut.png", true, WARP_USING
        "rooms {\n"
        "  lamp { Position: {0.6, 2, 4.5}; PointLight: {intensity: 60, range: 20}\n"
        "    (InSector, rooms.hall) }\n"
        "  opening {\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: rooms.hall}\n"
        "    PortalLink: {portal: rooms.place.end}\n"
        "    PortalCover: {open: 0}\n"
        "  }\n"
        "}\n", NULL);
    test_int(warp_lit_differ(dark, shut, 0), 0);
    stbi_image_free(dark);
    stbi_image_free(shut);
}

/** A lamp in the hall whose shadows are on or off */
#define WARP_LIT_LAMP(shadows) \
    WARP_USING \
    "rooms { lamp { Position: {0.6, 2, 6}\n" \
    "  PointLight: {intensity: 60, range: 20, shadows: " shadows "}\n" \
    "  (InSector, rooms.hall) } }\n"

/** Test that a box throws the shadow a lamp of the hall gives it, the same through a warp as
 * through a plain portal, but for its edge: the tile of a point lamp spreads over the whole sphere,
 * that of the warp just over the opening, so its edge is sharper.
 *
 * @param box The box, a script appended to the lamp
 * @param place What is before the opening, in place, NULL for nothing
 */
static void warp_shadows(
    const char *box,
    const char *place)
{
    ecs_os_init();
    char *with = flecs_asprintf("%s%s", WARP_LIT_LAMP("true"), box);
    char *without = flecs_asprintf("%s%s", WARP_LIT_LAMP("false"), box);
    unsigned char *lit = warp_lit("warp_unshadowed.png", true, without, place);
    unsigned char *shadow = warp_lit("warp_shadowed.png", true, with, place);
    int32_t differ = warp_lit_differ(lit, shadow, 24);
    printf("shadow %d pixels\n", differ);
    test_assert(differ >= 200);
    warp_lights(with, place, 700);

    stbi_image_free(lit);
    stbi_image_free(shadow);
    ecs_os_free(with);
    ecs_os_free(without);
}

void Warp_shadow_before(void) {
    // portals/warp
    /* A box on the lamp's side, between the lamp and the opening */
    warp_shadows("rooms { box { Position: {0.2, 1.5, 3.5}; Box: {0.5, 0.5, 0.5}\n"
        "  Rgb: {200, 200, 200}; (InSector, rooms.hall) } }\n", NULL);
}

void Warp_shadow_beyond(void) {
    // portals/warp
    /* A box on the side the light comes out on */
    warp_shadows("", WARP_USING
        "rooms { place { box { Position: {-0.3, 0.6, -2}; Box: {0.6, 1.2, 0.6}\n"
        "  Rgb: {200, 200, 200}; (InSector, rooms.lit) } } }\n");
}

void Warp_shadow_behind_none(void) {
    // portals/warp
    /* What stands behind the opening on the far side is not on the way of the light */
    unsigned char *lit = warp_lit("warp_lit.png", true, WARP_LIT_LAMP("true"), NULL);
    unsigned char *behind = warp_lit("warp_behind.png", true, WARP_LIT_LAMP("true"),
        WARP_USING
        "rooms { place { back { Position: {0, 1.5, 3}; Box: {10, 3, 0.2}; Rgb: {200, 200, 200}\n"
        "  (InSector, rooms.lit) } } }\n");
    int32_t differ = warp_lit_differ(lit, behind, 4);
    printf("behind %d pixels\n", differ);
    test_assert(differ <= 40);

    stbi_image_free(lit);
    stbi_image_free(behind);
}

/** A sun that shines through the opening onto the floor of lit, closed by the caller */
#define WARP_LIT_SUN \
    "  sun { DirectionalLight: {intensity: 3}; Rotation: {0.3, 3.3, 0}\n"

/** That sun outdoors */
static const char *warp_lit_outdoors =
    WARP_USING
    "rooms {\n"
    WARP_LIT_SUN
    "  }\n"
    "}\n";

/** The hall as a place apart that is lit by that sun, and another one outdoors */
#define WARP_LIT_PLACE(sun) \
    WARP_USING \
    "rooms {\n" \
    "  hall {\n" \
    "    Sector\n" \
    "    AreaVolume: {shape: [{-5, 2}, {5, 2}, {5, 8}, {-5, 8}], height: 3}\n" \
    "    SectorLight: {sun: " sun "}\n" \
    "    SectorApart\n" \
    "  }\n" \
    WARP_LIT_SUN \
    "    (InSector, rooms.hall)\n" \
    "  }\n" \
    "  other { DirectionalLight: {intensity: 9}; Rotation: {0.3, 2.8, 0}; Rgb: {255, 0, 0} }\n" \
    "}\n"

/** A box before and one behind the opening, in the way of the sun */
#define WARP_LIT_SUN_BOX \
    "rooms { box { Position: {0.4, 1.9, 3.5}; Box: {0.5, 0.5, 0.5}; Rgb: {200, 200, 200} } }\n"
#define WARP_LIT_SUN_BOX_BEYOND \
    WARP_USING \
    "rooms { place { box { Position: {-0.9, 0.4, -2.4}; Box: {0.4, 0.8, 0.4}\n" \
    "  Rgb: {200, 200, 200}; (InSector, rooms.lit) } } }\n"

void Warp_sun_outdoors(void) {
    // portals/warp
    warp_lights_match(warp_lit("warp_dark.png", true, "", NULL),
        warp_lit_from("warp_sun_plain.png", false, true, warp_lit_outdoors, NULL),
        warp_lit_from("warp_sun.png", true, true, warp_lit_outdoors, NULL), 250);
}

void Warp_sun_of_place(void) {
    // portals/warp
    /* The sun of the place the warp leads to comes in, not the red one outdoors */
    warp_lights_match(warp_lit("warp_dark.png", true, "", NULL),
        warp_lit_from("warp_sun_plain.png", false, true, warp_lit_outdoors, NULL),
        warp_lit("warp_sun.png", true, WARP_LIT_PLACE("1"), NULL), 250);
}

void Warp_sun_none(void) {
    // portals/warp
    unsigned char *dark = warp_lit("warp_dark.png", true, "", NULL);
    unsigned char *none = warp_lit("warp_none.png", true, WARP_LIT_PLACE("0"), NULL);
    test_int(warp_lit_differ(dark, none, 0), 0);
    stbi_image_free(dark);
    stbi_image_free(none);
}

void Warp_sun_shadows(void) {
    // portals/warp
    /* A box on either side of the opening */
    ecs_os_init();
    char *boxed = flecs_asprintf("%s%s", warp_lit_outdoors, WARP_LIT_SUN_BOX);
    unsigned char *lit = warp_lit_from("warp_sun.png", true, true, warp_lit_outdoors, NULL);
    unsigned char *before = warp_lit_from("warp_sun_before.png", true, true, boxed, NULL);
    int32_t differ = warp_lit_differ(lit, before, 24);
    printf("shadow %d pixels\n", differ);
    test_assert(differ >= 300);
    warp_lights_match(warp_lit("warp_dark.png", true, "", WARP_LIT_SUN_BOX_BEYOND),
        warp_lit_from("warp_sun_plain.png", false, true, boxed, WARP_LIT_SUN_BOX_BEYOND),
        warp_lit_from("warp_sun_both.png", true, true, boxed, WARP_LIT_SUN_BOX_BEYOND), 500);

    stbi_image_free(lit);
    stbi_image_free(before);
    ecs_os_free(boxed);
}
