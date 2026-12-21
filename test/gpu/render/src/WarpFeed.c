/**
 * @file WarpFeed.c
 * @brief The screen of a warp shows its feed: what stands in the space the warp leads to, seen
 * from where the warp takes the camera, not what stands behind the warp in the space of the
 * camera.
 *
 * Seen from above, x to the right and z down: room a and room b, 100 apart, each with a lit
 * backdrop (red in a, green in b) and one end of the warp. The camera in a looks along -z at the
 * end in a; the end in b faces +z, so the feed camera stands behind it, at z 11 outside b, and
 * looks along -z through it at the green backdrop.
 *
 *   z  0  +----red----+        +---green---+
 *   z  2  |   =ga=    |        |           |
 *   z  5  |           |        |   =gb=    |
 *   z  8  |     o     |        |           |
 *   z 10  +-----------+        +-----------+
 *        x -5         5      x 95        105
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Width in pixels of the image */
#define WARP_WIDTH (96)

/** Height in pixels of the image */
#define WARP_HEIGHT (64)

/** Seconds of a frame */
#define WARP_DELTA (1.0f / 60.0f)

/** Frames rendered before the image is kept, so the feed exists and rendered */
#define WARP_SETTLE (6)

/** The rooms, their backdrops and the two ends of the warp */
static const char *warp_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.space\n"
    "using box.portal\n"
    "using box.material\n"
    "rooms {\n"
    "  a { VisSpace: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  b { VisSpace: {shape: [{95, 0}, {105, 0}, {105, 10}, {95, 10}], height: 3} }\n"
    "  ga {\n"
    "    Position: {0, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: a}\n"
    "  }\n"
    "  gb {\n"
    "    Position: {100, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: b, link: ga}\n"
    "  }\n"
    "  red {\n"
    "    Position: {0, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {255, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 0, 0}}; (InSpace, a)\n"
    "  }\n"
    "  green {\n"
    "    Position: {100, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {0, 255, 0}\n"
    "    Emissive: {strength: 1, color: {0, 255, 0}}; (InSpace, b)\n"
    "  }\n"
    "}\n";

/** Rooms a, b and c and two warps: ga to gb as in warp_scene, and b1 in b to b2 in c. b1 stands
 * deeper in b than gb and faces +z, so the feed of ga sees it face on in its middle; c has a
 * blue backdrop. The backdrop of b is not emissive: a lamp in b lights it, without ambient.
 *
 *   z  0  +----red----+        +---green---+        +---blue----+
 *   z  2  |   =ga=    |        |   =b1=  * |        |           |
 *   z  5  |           |        |   =gb=    |        |   =b2=    |
 *   z  8  |     o     |        |           |        |           |
 *   z 10  +-----------+        +-----------+        +-----------+
 *        x -5         5      x 95        105      x 195       205
 */
static const char *warp_nested_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.space\n"
    "using box.portal\n"
    "using box.material\n"
    "using box.light\n"
    "rooms {\n"
    "  a { VisSpace: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  b { VisSpace: {shape: [{95, 0}, {105, 0}, {105, 10}, {95, 10}], height: 3} }\n"
    "  c { VisSpace: {shape: [{195, 0}, {205, 0}, {205, 10}, {195, 10}], height: 3} }\n"
    "  ga {\n"
    "    Position: {0, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: a}\n"
    "  }\n"
    "  gb {\n"
    "    Position: {100, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: b, link: ga}\n"
    "  }\n"
    "  b1 {\n"
    "    Position: {100, 1.2, 2}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, -1}, front: b}\n"
    "  }\n"
    "  b2 {\n"
    "    Position: {200, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {0, 0, 1}, front: c, link: b1}\n"
    "  }\n"
    "  red {\n"
    "    Position: {0, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {255, 0, 0}\n"
    "    Emissive: {strength: 1, color: {255, 0, 0}}; (InSpace, a)\n"
    "  }\n"
    "  green {\n"
    "    Position: {100, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {0, 255, 0}; (InSpace, b)\n"
    "  }\n"
    "  lamp {\n"
    "    Position: {102, 2.4, 4}; PointLight: {intensity: 60, range: 20}; (InSpace, b)\n"
    "  }\n"
    "  blue {\n"
    "    Position: {200, 1.5, 0.5}; Box: {10, 3, 0.2}; Rgb: {0, 0, 255}\n"
    "    Emissive: {strength: 1, color: {0, 0, 255}}; (InSpace, c)\n"
    "  }\n"
    "}\n";

/** The scene of warp_scene with a magenta pane in b just in front of gb, on the side of the feed
 * camera: between that camera and the far end, so the feed must not show it.
 *
 *   z  5  |   =gb=    |
 *   z  5.3|   ####    |   (the pane, 2.4 wide)
 *   z 11        o         (the feed camera)
 */
static const char *warp_pane =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.space\n"
    "using box.material\n"
    "rooms {\n"
    "  pane {\n"
    "    Position: {100, 1.2, 5.3}; Box: {2.4, 2.8, 0.1}; Rgb: {255, 0, 255}\n"
    "    Emissive: {strength: 1, color: {255, 0, 255}}; (InSpace, rooms.b)\n"
    "  }\n"
    "}\n";

/** A screen of the scene's own on ga: a disc of radius 0.8 a little behind the opening, which the
 * feed keeps instead of its quad. */
static const char *warp_disc =
    "using box.transform\n"
    "using box.geometry\n"
    "rooms {\n"
    "  ga {\n"
    "    warp_screen {\n"
    "      Position: {0, 0, -0.1}; Rotation: {1.5708, 0, 0}\n"
    "      Cylinder: {radius: 0.8, length: 0.01, segments: 32}\n"
    "    }\n"
    "  }\n"
    "}\n";

/** Create a headless world with a scene, a camera in a at z that looks along -z, turned by a
 * yaw, and a view of it that renders into an image file of the temporary folder.
 *
 * @param scene Script of the scene
 * @param file Image file
 * @param yaw Turn of the camera about the vertical axis, in radians
 * @param z Where the camera stands along z
 * @return The world
 */
static ecs_world_t* warp_world_at(
    const char *scene,
    const char *file,
    float yaw,
    float z)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});

    test_int(ecs_script_run(world, "warp", scene, NULL), 0);

    ecs_entity_t c = ecs_new(world);
    ecs_set(world, c, Position, {0, 1.2f, z});
    ecs_set(world, c, Rotation, {0, yaw, 0});
    ecs_add_pair(world, c, InSpace, ecs_lookup(world, "rooms.a"));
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

/** Create a headless world with a scene and a camera in a at z 8 that looks along -z, as
 * warp_world_at does without a turn.
 *
 * @param scene Script of the scene
 * @param file Image file
 * @return The world
 */
static ecs_world_t* warp_world(
    const char *scene,
    const char *file)
{
    return warp_world_at(scene, file, 0, 8);
}

/** Render WARP_SETTLE frames, the last into the image file, and load it.
 *
 * @param world The world
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* warp_frame(
    ecs_world_t *world,
    const char *file)
{
    for (int32_t i = 0; i < WARP_SETTLE; i ++) {
        ecs_progress(world, WARP_DELTA);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *result = stbi_load(path, &w, &h, &n, 4);
    test_assert(result != NULL);
    test_int(w, WARP_WIDTH);
    test_int(h, WARP_HEIGHT);
    ecs_os_free(path);

    return result;
}

void WarpFeed_shows_far_space(void) {
    // portals/warp_feed
    /* The middle of the image is the screen of ga: green from b. The left edge passes beside
     * the warp: red from a. */
    ecs_world_t *world = warp_world(warp_scene, "warp_feed.png");
    unsigned char *image = warp_frame(world, "warp_feed.png");
    const unsigned char *middle = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2) * 4];
    const unsigned char *edge = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + 2) * 4];

    test_assert(ecs_lookup(world, "rooms.ga.warp_feed") != 0);
    test_assert(middle[1] >= 64 && middle[1] > 2 * middle[0]);
    test_assert(edge[0] >= 64 && edge[0] > 2 * edge[1]);

    stbi_image_free(image);
    ecs_fini(world);
}

void WarpFeed_nested_shows_fill(void) {
    // portals/warp_feed
    /* The middle of the feed of ga is b1, a warp seen inside a feed: its screen is the flat
     * white fill, not the blue of c. Beside it the lamp of b lights the green backdrop in the
     * feed, as the light walk starts in b. */
    ecs_world_t *world = warp_world(warp_nested_scene, "warp_nested.png");
    unsigned char *image = warp_frame(world, "warp_nested.png");
    const unsigned char *middle = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2) * 4];
    const unsigned char *side = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2 + 12)
        * 4];

    test_assert(ecs_lookup(world, "rooms.b1.warp_feed") != 0);
    test_assert(middle[0] >= 192 && middle[1] >= 192 && middle[2] >= 192);
    test_assert(side[1] >= 32 && side[1] > 2 * side[0] && side[1] > 2 * side[2]);

    stbi_image_free(image);
    ecs_fini(world);
}

void WarpFeed_cut_at_far_end(void) {
    // portals/warp_feed
    /* The camera is turned, so gb is not face on in the feed and its corners lie at different
     * depths: a near plane at the nearest corner let half of the pane show. The feed clips at
     * gb itself, so no pixel of the middle row is magenta, and the green of b shows. */
    ecs_world_t *world = warp_world_at(warp_scene, "warp_cut.png", glm_rad(20), 8);
    test_int(ecs_script_run(world, "warp_pane", warp_pane, NULL), 0);
    unsigned char *image = warp_frame(world, "warp_cut.png");
    int32_t x, magenta = 0, green = 0;
    for (x = 0; x < WARP_WIDTH; x ++) {
        const unsigned char *pixel = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + x) * 4];
        magenta += pixel[0] >= 64 && pixel[2] >= 64;
        green += pixel[1] >= 64 && pixel[1] > 2 * pixel[0];
    }

    test_int(magenta, 0);
    test_assert(green > 0);
    stbi_image_free(image);
    ecs_fini(world);
}

void WarpFeed_eye_at_opening(void) {
    // portals/warp_feed
    /* The eye stands 0.03 in front of ga, inside its near distance of 0.05. The screen stands
     * behind the opening, so the near plane does not clip it: the middle is the green of b, not
     * the red backdrop of a behind ga. */
    ecs_world_t *world = warp_world_at(warp_scene, "warp_eye.png", 0, 2.03f);
    unsigned char *image = warp_frame(world, "warp_eye.png");
    const unsigned char *middle = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2) * 4];

    test_assert(middle[1] >= 64 && middle[1] > 2 * middle[0]);

    stbi_image_free(image);
    ecs_fini(world);
}

void WarpFeed_own_screen(void) {
    // portals/warp_feed
    /* ga has a disc of its own as its screen: the feed keeps its shape, so the middle is the
     * green of b and the opening beside the disc, 0.95 from the middle, shows the red of a. */
    ecs_world_t *world = warp_world(warp_scene, "warp_disc.png");
    test_int(ecs_script_run(world, "warp_disc", warp_disc, NULL), 0);
    unsigned char *image = warp_frame(world, "warp_disc.png");
    ecs_entity_t screen = ecs_lookup(world, "rooms.ga.warp_screen");
    const unsigned char *middle = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2) * 4];
    const unsigned char *beside = &image[((WARP_HEIGHT / 2) * WARP_WIDTH + WARP_WIDTH / 2 + 14)
        * 4];

    test_assert(screen != 0);
    test_assert(!ecs_has(world, screen, Quad));
    test_assert(ecs_has(world, screen, Cylinder));
    test_assert(middle[1] >= 64 && middle[1] > 2 * middle[0]);
    test_assert(beside[0] >= 64 && beside[0] > 2 * beside[1]);

    stbi_image_free(image);
    ecs_fini(world);
}
