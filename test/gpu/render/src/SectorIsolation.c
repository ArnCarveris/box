/**
 * @file SectorIsolation.c
 * @brief Two sectors at one position render apart: a camera in one sees only what its sector owns,
 * its lamp lights and shadows nothing of the other, and the portal between them opens the view
 * from one into the other.
 *
 * Seen from above, x to the right and z down: rooms a and b share one outline at one position,
 * each with its own floor at one height. Prop a and prop b stand under the lamp of a, prop b
 * between the lamp and the floor the camera sees; the lamp of b hangs beside the gate, far from
 * them. The cameras of a and b stand at one point and look along -z, the gate out of their view;
 * the gate camera of a looks along +x through the gate at the far prop of b.
 *
 *   z  0 +-----------------+
 *        |            gate | far prop of b and lamp of b behind it, at x 4
 *   z  5 | a b *           |   *  the lamp of a
 *   z  7 |   b             |
 *        |   o             |   o  the cameras of a and b
 *   z 10 +-----------------+
 *       x -5              5
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Width in pixels of the images */
#define ISO_WIDTH (96)

/** Height in pixels of the images */
#define ISO_HEIGHT (64)

/** Seconds of a frame */
#define ISO_DELTA (1.0f / 60.0f)

/** Frames rendered after a change before the image is kept, so shadows and lights settle */
#define ISO_SETTLE (4)

/** Largest channel difference between two images that show the same */
#define ISO_SAME (2)

/** Least channel difference between two images that show something else */
#define ISO_CHANGED (16)

/** The rooms, the gate, the floors, the props and the lamps */
static const char *iso_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.portal\n"
    "using box.material\n"
    "using box.light\n"
    "twin {\n"
    "  a {\n"
    "    Sector: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3,\n"
    "      ambient: {0.02, 0.02, 0.02}}\n"
    "  }\n"
    "  b {\n"
    "    Sector: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3,\n"
    "      ambient: {0.02, 0.02, 0.02}}\n"
    "  }\n"
    "  gate {\n"
    "    Position: {3, 1.2, 1}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "  }\n"
    "  floor_a { Position: {0, -0.1, 5}; Box: {10, 0.2, 10}; Rgb: {200, 200, 200}; (InSector, a) }\n"
    "  floor_b { Position: {0, -0.1, 5}; Box: {10, 0.2, 10}; Rgb: {200, 200, 200}; (InSector, b) }\n"
    "  prop_a { Position: {-3.5, 0.5, 4}; Box: {1, 1, 1}; Rgb: {220, 60, 60}; (InSector, a) }\n"
    "  prop_b { Position: {-3.5, 0.5, 7}; Box: {1, 1, 1}; Rgb: {60, 220, 60}; (InSector, b) }\n"
    "  far_b { Position: {4.2, 1, 1}; Box: {0.6, 1.2, 0.6}; Rgb: {60, 60, 220}; (InSector, b) }\n"
    "  lamp_a {\n"
    "    Position: {-3.5, 2.6, 6}\n"
    "    PointLight: {intensity: 4, range: 5, shadows: true}\n"
    "    (InSector, a)\n"
    "  }\n"
    "  lamp_b {\n"
    "    Position: {4, 2.6, 2}\n"
    "    PointLight: {intensity: 4, range: 3, shadows: true}\n"
    "    (InSector, b)\n"
    "  }\n"
    "}\n";

/** Where a camera of the scene looks from */
typedef enum iso_camera_t {
    ISO_A,      /**< In a, along -z at the props */
    ISO_B,      /**< In b, from the same point as ISO_A */
    ISO_GATE,   /**< In a, along +x through the gate at the far prop of b */
    ISO_OUT     /**< Outdoors, from the same point as ISO_A once a and b are worlds apart */
} iso_camera_t;

/** Create a headless world with the scene and a view of one camera.
 *
 * @param camera The camera of the view
 * @return The world
 */
static ecs_world_t* iso_world(
    iso_camera_t camera)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, Scene, {.punctual_shadows = true});

    test_int(ecs_script_run(world, "isolation", iso_scene, NULL), 0);

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    VisPortal *portal = ecs_ensure(world, gate, VisPortal);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, VisPortal);

    ecs_entity_t c = ecs_new(world);
    if (camera == ISO_GATE) {
        ecs_set(world, c, Position, {1, 1.2f, 1});
        ecs_set(world, c, Rotation, {0, -GLM_PIf * 0.5f, 0});
    } else {
        ecs_set(world, c, Position, {-3.5f, 1.8f, 9.8f});
        ecs_set(world, c, Rotation, {-0.3f, 0, 0});
    }

    ecs_entity_t sector = ecs_lookup(world, camera == ISO_B ? "twin.b" : "twin.a");
    if (camera != ISO_OUT) {
        ecs_add_pair(world, c, InSector, sector);
    }

    ecs_set(world, c, Camera, {.fov = 40, .near_ = 0.05f, .far_ = 100});

    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *v = ecs_get_mut(world, view, View);
    v->camera = c;
    v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
    v->lighting.enabled = true;
    v->shadows.enabled = true;
    v->culling.enabled = true;
    v->culling.portals = true;
    ecs_modified(world, view, View);

    return world;
}

/** Render ISO_SETTLE frames, the last into an image file of the temporary folder, and load it.
 *
 * @param world The world
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* iso_frame(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_lookup(world, "capture");
    if (!e) {
        e = ecs_entity(world, { .name = "capture" });
    }

    for (int32_t i = 0; i < ISO_SETTLE; i ++) {
        ecs_progress(world, ISO_DELTA);
        box_render_sync(world);
    }

    ecs_set(world, e, Surface, {.width = ISO_WIDTH, .height = ISO_HEIGHT,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    ecs_progress(world, ISO_DELTA);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *result = stbi_load(path, &w, &h, &n, 4);
    test_assert(result != NULL);
    test_int(w, ISO_WIDTH);
    test_int(h, ISO_HEIGHT);
    ecs_os_free(path);

    return result;
}

/** Delete an entity of the scene.
 *
 * @param world The world
 * @param name Its name under twin
 */
static void iso_delete(
    ecs_world_t *world,
    const char *name)
{
    char *path = flecs_asprintf("twin.%s", name);
    ecs_entity_t e = ecs_lookup(world, path);
    test_assert(e != 0);
    ecs_delete(world, e);
    ecs_os_free(path);
}

/** Get the largest channel difference between two images.
 *
 * @param a The first image
 * @param b The second image
 * @return The difference, 0 to 255
 */
static int32_t iso_worst(
    const unsigned char *a,
    const unsigned char *b)
{
    int32_t worst = 0, i;
    for (i = 0; i < ISO_WIDTH * ISO_HEIGHT * 4; i ++) {
        int32_t d = abs((int)a[i] - (int)b[i]);
        worst = (i & 3) != 3 && d > worst ? d : worst;
    }

    return worst;
}

/** Render the image of a camera, then again without some entities of the scene, and check that
 * the two images are the same or differ as expected.
 *
 * @param camera The camera
 * @param names Names under twin of the entities to delete, NULL terminated
 * @param same Whether the images must be the same, else they must differ
 */
static void iso_expect(
    iso_camera_t camera,
    const char **names,
    bool same)
{
    ecs_world_t *world = iso_world(camera);
    unsigned char *before = iso_frame(world, "sector_iso_before.png");
    for (int32_t i = 0; names[i]; i ++) {
        iso_delete(world, names[i]);
    }

    unsigned char *after = iso_frame(world, "sector_iso_after.png");
    int32_t worst = iso_worst(before, after);
    printf("camera %d, %s deleted: worst %d\n", (int)camera, names[0], worst);
    if (same) {
        test_assert(worst <= ISO_SAME);
    } else {
        test_assert(worst >= ISO_CHANGED);
    }

    stbi_image_free(before);
    stbi_image_free(after);
    ecs_fini(world);
}

void SectorIsolation_sees_own_props(void) {
    // portals/sector_isolation
    /* The camera of a sees prop a and the floor of a; prop b and the floor of b, at the same
     * place, neither show nor shadow the floor of a under the lamp of a. */
    const char *others[] = { "prop_b", "floor_b", NULL };
    const char *own[] = { "prop_a", NULL };
    iso_expect(ISO_A, others, true);
    iso_expect(ISO_A, own, false);
}

void SectorIsolation_other_sees_own_props(void) {
    // portals/sector_isolation
    /* The camera of b, at the same point, sees prop b and the floor of b and nothing of a. */
    const char *others[] = { "prop_a", "floor_a", NULL };
    const char *own[] = { "prop_b", NULL };
    iso_expect(ISO_B, others, true);
    iso_expect(ISO_B, own, false);
}

void SectorIsolation_lamp_stays_in_sector(void) {
    // portals/sector_isolation
    /* The lamp of a lights the floor and prop of a but leaves prop b and the floor of b dark,
     * though they share their place with what it lights. */
    const char *lamp[] = { "lamp_a", NULL };
    iso_expect(ISO_A, lamp, false);
    iso_expect(ISO_B, lamp, true);
}

void SectorIsolation_portal_opens_view(void) {
    // portals/sector_isolation
    /* Through the gate the camera of a sees the far prop of b, lit by the lamp of b. */
    const char *far[] = { "far_b", NULL };
    iso_expect(ISO_GATE, far, false);
}

void SectorIsolation_apart_sun_stays(void) {
    // portals/sector_isolation
    /* With b a world apart, a sun it owns, far brighter than that of a and the outdoors, changes
     * what the camera of b sees and nothing in a. */
    for (int32_t i = 0; i < 2; i ++) {
        iso_camera_t camera = i ? ISO_B : ISO_A;
        ecs_world_t *world = iso_world(camera);
        ecs_entity_t b = ecs_lookup(world, "twin.b");
        Sector *sector = ecs_get_mut(world, b, Sector);
        sector->apart = true;
        sector->sun = 1;
        ecs_modified(world, b, Sector);
        ecs_get_mut(world, ecs_lookup(world, "twin.a"), Sector)->sun = 1;
        ecs_modified(world, ecs_lookup(world, "twin.a"), Sector);

        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, DirectionalLight, {.intensity = 1});
        ecs_set(world, sun, Rotation, {1, 0, 0});
        unsigned char *before = iso_frame(world, "sector_iso_before.png");

        ecs_entity_t own = ecs_new_w_pair(world, InSector, b);
        ecs_set(world, own, DirectionalLight, {.intensity = 20});
        ecs_set(world, own, Rgb, {255, 80, 80});
        ecs_set(world, own, Rotation, {1, 2, 0});
        unsigned char *after = iso_frame(world, "sector_iso_after.png");
        int32_t worst = iso_worst(before, after);
        printf("camera %d, own sun of b: worst %d\n", (int)camera, worst);
        test_bool(worst >= ISO_CHANGED, i == 1);
        test_bool(worst <= ISO_SAME, i == 0);

        stbi_image_free(before);
        stbi_image_free(after);
        ecs_fini(world);
    }
}

/** Render the floor a camera sees, under the sun of the outdoors and that of b or one of them, with
 * a slab over it above the frame, where a and b are worlds apart.
 *
 * @param camera The camera, ISO_B or ISO_OUT
 * @param own Whether b has a sun of its own
 * @param owner Name of the owner of the slab, "" for the outdoors, NULL for no slab
 * @return The mean of the lower half of the image, all floor and props
 */
static float iso_floor(
    iso_camera_t camera,
    bool own,
    const char *owner)
{
    ecs_world_t *world = iso_world(camera);
    ecs_entity_t rooms[2] = { ecs_lookup(world, "twin.a"), ecs_lookup(world, "twin.b") };
    float result = 0;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        Sector *sector = ecs_get_mut(world, rooms[i], Sector);
        sector->apart = true;
        sector->sun = 1;
        ecs_modified(world, rooms[i], Sector);
    }

    ecs_entity_t ground = ecs_new(world);
    ecs_set(world, ground, Position, {0, -0.1f, 5});
    ecs_set(world, ground, Box, {10, 0.2f, 10});
    ecs_set(world, ground, Rgb, {200, 200, 200});

    for (i = 0; i < (own ? 2 : 1); i ++) {
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, DirectionalLight, {.intensity = 2});
        ecs_set(world, sun, Rotation, {1.4f, 0, 0});
        if (i) {
            ecs_add_pair(world, sun, InSector, rooms[1]);
        }
    }

    if (owner) {
        ecs_entity_t slab = ecs_new(world);
        ecs_set(world, slab, Position, {-3.5f, 2.9f, 5});
        ecs_set(world, slab, Box, {8, 0.2f, 12});
        if (owner[0]) {
            ecs_add_pair(world, slab, InSector, ecs_lookup_child(world,
                ecs_lookup(world, "twin"), owner));
        }
    }

    unsigned char *image = iso_frame(world, "sector_iso_floor.png");
    for (i = ISO_WIDTH * ISO_HEIGHT * 2; i < ISO_WIDTH * ISO_HEIGHT * 4; i += 4) {
        result += (float)(image[i] + image[i + 1] + image[i + 2]);
    }

    result /= (float)(ISO_WIDTH * ISO_HEIGHT / 2 * 3);
    printf("camera %d, own sun %d, slab of %s: floor %f\n", (int)camera, own,
        owner ? owner : "none", result);

    stbi_image_free(image);
    ecs_fini(world);

    return result;
}

void SectorIsolation_apart_sun_shadows(void) {
    // portals/sector_isolation
    /* The own sun of b shadows b with what b owns alone, that of the outdoors shadows the outdoors
     * with what they own alone, though all three slabs hang at one place. */
    const char *owners[] = { "", "a", "b" };
    for (int32_t i = 0; i < 2; i ++) {
        iso_camera_t camera = i ? ISO_B : ISO_OUT;
        float lit = iso_floor(camera, true, NULL);
        test_assert(lit > 60);
        for (int32_t k = 0; k < 3; k ++) {
            float mean = iso_floor(camera, true, owners[k]);
            bool shaded = k == (i ? 2 : 0);
            test_bool(mean < lit * 0.7f, shaded);
            test_bool(fabsf(mean - lit) < 1, !shaded);
        }
    }

    /* Without one b takes the sun of the outdoors, unshadowed */
    float lit = iso_floor(ISO_B, false, NULL);
    test_assert(lit > 60);
    test_assert(fabsf(iso_floor(ISO_B, false, "b") - lit) < 1);
    test_assert(fabsf(iso_floor(ISO_B, false, "") - lit) < 1);
}
