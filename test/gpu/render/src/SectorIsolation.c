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
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "    AmbientLight: {sky: {255, 255, 255}, ground: {170, 170, 170}, intensity: 0.02}\n"
    "  }\n"
    "  b {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "    AmbientLight: {sky: {255, 255, 255}, ground: {170, 170, 170}, intensity: 0.02}\n"
    "  }\n"
    "  gate {\n"
    "    Position: {3, 1.2, 1}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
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
    PortalSides *portal = ecs_ensure(world, gate, PortalSides);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, PortalSides);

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

    ecs_entity_t view = ecs_entity(world, { .name = "view" });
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

/** Render one frame into an image file of the temporary folder and load it. The fog reaches a
 * little farther or less far in it, so it starts without the frames before, which it would else
 * blend with at points that move from frame to frame.
 *
 * @param world The world
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* iso_next(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_lookup(world, "capture");
    if (!e) {
        e = ecs_entity(world, { .name = "capture" });
    }

    ecs_entity_t view = ecs_lookup(world, "view");
    View *v = ecs_get_mut(world, view, View);
    v->lighting.fog_distance = v->lighting.fog_distance > 100 ? 100 : 100.01f;
    ecs_modified(world, view, View);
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

/** Render ISO_SETTLE frames, then the one iso_next keeps.
 *
 * @param world The world
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* iso_frame(
    ecs_world_t *world,
    const char *file)
{
    for (int32_t i = 0; i < ISO_SETTLE; i ++) {
        ecs_progress(world, ISO_DELTA);
        box_render_sync(world);
    }

    return iso_next(world, file);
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

/* A screen before the gate, hidden behind a crate, covers the gate in the first frame without the
 * crate, although the occlusion culling only draws it late in that one. */
void SectorIsolation_revealed_covers_portal(void) {
    ecs_world_t *world = iso_world(ISO_GATE);
    View *v = ecs_get_mut(world, ecs_lookup(world, "view"), View);
    v->culling.occlusion = true;
    ecs_modified(world, ecs_lookup(world, "view"), View);
    test_int(ecs_script_run(world, "screen",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "using box.material\n"
        "twin {\n"
        "  screen { Position: {2.5, 1.2, 1}; Box: {0.1, 1.2, 1.2}; Rgb: {220, 60, 60}; "
        "(InSector, twin.a) }\n"
        "  crate { Position: {2, 1.2, 1}; Box: {0.1, 1.6, 1.6}; Rgb: {200, 200, 200}; "
        "(InSector, twin.a) }\n"
        "}\n", NULL), 0);

    stbi_image_free(iso_frame(world, "iso_covered.png"));
    iso_delete(world, "crate");
    unsigned char *first = iso_next(world, "iso_revealed.png");
    unsigned char *later = iso_frame(world, "iso_revealed_later.png");
    iso_delete(world, "screen");
    unsigned char *open = iso_frame(world, "iso_open.png");
    test_assert(iso_worst(later, open) > ISO_CHANGED);
    test_assert(iso_worst(first, later) <= ISO_SAME);
    stbi_image_free(first);
    stbi_image_free(later);
    stbi_image_free(open);
    ecs_fini(world);
}

void SectorIsolation_apart_sun_stays(void) {
    // portals/sector_isolation
    /* With b a world apart, a sun it owns, far brighter than that of a and the outdoors, changes
     * what the camera of b sees and nothing in a. */
    for (int32_t i = 0; i < 2; i ++) {
        iso_camera_t camera = i ? ISO_B : ISO_A;
        ecs_world_t *world = iso_world(camera);
        ecs_entity_t b = ecs_lookup(world, "twin.b");
        ecs_add_id(world, b, SectorApart);
        ecs_set(world, b, SectorLight, {1});
        ecs_set(world, ecs_lookup(world, "twin.a"), SectorLight, {1});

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
        ecs_add_id(world, rooms[i], SectorApart);
        ecs_set(world, rooms[i], SectorLight, {1});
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

/** Lamps of b, which stand in what is in a and reach past the gate, so a view through it keeps them
 * on, one that shines through the gate from behind it, and one of a */
static const char *iso_air_lamps =
    "using box.transform\n"
    "using box.view\n"
    "using box.light\n"
    "twin {\n"
    "  template Leak {\n"
    "    prop x: f32 = 0\n"
    "    prop y: f32 = 0\n"
    "    lamp {\n"
    "      Position: {$x, $y, 6.2}; PointLight: {intensity: 6, range: 8}; (InSector, twin.b)\n"
    "    }\n"
    "  }\n"
    "  leaks {\n"
    "    l1 { Leak: {x: -4.4, y: 0.6} }\n"
    "    l2 { Leak: {x: -4.1, y: 0.6} }\n"
    "    l3 { Leak: {x: -3.8, y: 0.6} }\n"
    "    l4 { Leak: {x: -3.5, y: 0.6} }\n"
    "    l5 { Leak: {x: -3.2, y: 0.6} }\n"
    "    l6 { Leak: {x: -2.9, y: 0.6} }\n"
    "    l7 { Leak: {x: -2.6, y: 0.6} }\n"
    "    l8 { Leak: {x: -4.4, y: 2.2} }\n"
    "    l9 { Leak: {x: -4.1, y: 2.2} }\n"
    "    l10 { Leak: {x: -2.6, y: 2.2} }\n"
    "  }\n"
    "  own {\n"
    "    Position: {-3.5, 1.2, 6.4}; PointLight: {intensity: 1, range: 2.5}; (InSector, twin.a)\n"
    "  }\n"
    "  doorway {\n"
    "    Position: {-3.5, 1.2, 0.2}; PointLight: {intensity: 20, range: 6}; (InSector, twin.b)\n"
    "  }\n"
    "}\n";

/** Create the world of the camera of a with the gate in the middle of its view, so the lamps of b
 * are on, and nothing else in it. Out of its view a lit box stays, without which no lamp lights
 * particles, and lamp b, without which the scene has the default lights once the others are gone.
 *
 * @return The world
 */
static ecs_world_t* iso_air_world(void)
{
    const char *gone[] = { "floor_b", "prop_a", "prop_b", "far_b", "lamp_a" };
    ecs_world_t *world = iso_world(ISO_A);
    int32_t i;
    for (i = 0; i < 5; i ++) {
        iso_delete(world, gone[i]);
    }

    ecs_entity_t floor = ecs_lookup(world, "twin.floor_a");
    ecs_set(world, floor, Position, {4, 0, 9.5f});
    ecs_set(world, floor, Box, {1, 0.2f, 1});

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    ecs_set(world, gate, Position, {-3.5f, 1.2f, 1});
    ecs_set(world, gate, AreaRect, {.size = {2, 2.4f}, .normal = {0, 0, 1}});
    PortalSides *sides = ecs_get_mut(world, gate, PortalSides);
    sides->front = ecs_lookup(world, "twin.b");
    sides->back = ecs_lookup(world, "twin.a");
    ecs_modified(world, gate, PortalSides);
    test_int(ecs_script_run(world, "air_lamps", iso_air_lamps, NULL), 0);

    return world;
}

/** Render the image of a world without one more of its entities, check whether it is the same as
 * before, and free the image before.
 *
 * @param world The world
 * @param before The image before
 * @param name Name under twin of the entity to delete
 * @param same Whether the images must be the same, else they must differ
 * @return The image
 */
static unsigned char* iso_without(
    ecs_world_t *world,
    unsigned char *before,
    const char *name,
    bool same)
{
    iso_delete(world, name);
    unsigned char *result = iso_frame(world, "sector_iso_air.png");
    int32_t worst = iso_worst(before, result);
    printf("%s deleted: worst %d\n", name, worst);
    if (same) {
        test_assert(worst <= ISO_SAME);
    } else {
        test_assert(worst >= ISO_CHANGED);
    }

    stbi_image_free(before);

    return result;
}

void SectorIsolation_lamp_lights_own_particles(void) {
    // portals/sector_isolation
    /* The lamps of b leave the particles of a dark, but for the one the gate lets in. */
    const float z[] = { 5.8f, 2.2f };
    ecs_world_t *world = iso_air_world();
    int32_t i;
    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {i ? -3.5f : -3.9f, 1.2f, z[i]});
        ecs_add_pair(world, e, InSector, ecs_lookup(world, "twin.a"));
        ecs_add(world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->lifetime = (ParticleRange){100, 100};
        p->speed = (ParticleRange){0, 0};
        p->size = (ParticleRange){0.5f, 0.5f};
        ecs_modified(world, e, ParticleEmitter);
        ecs_set(world, e, ParticleAppearance, {.lit = 1});
    }

    unsigned char *image = iso_frame(world, "sector_iso_air.png");
    image = iso_without(world, image, "leaks", true);
    image = iso_without(world, image, "doorway", false);
    image = iso_without(world, image, "own", false);
    stbi_image_free(image);
    ecs_fini(world);
}

/** A room with a lamp and a window at x = 2, and the sea outside, 1 under the window */
static const char *iso_sea =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.camera\n"
    "using box.portal\n"
    "using box.material\n"
    "using box.light\n"
    "opaque { MeshShader: {} }\n"
    "water { MeshShader: {water: true} }\n"
    "$ { AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.02} }\n"
    "room {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 3}\n"
    "}\n"
    "window {\n"
    "  Position: {2, 1, 0}\n"
    "  Portal\n"
    "  AreaRect: {size: {1, 1}, normal: {1, 0, 0}}\n"
    "  PortalSides: {front: room}\n"
    "}\n"
    "lamp { Position: {0, 1.5, 0}; PointLight: {intensity: 200, range: 12}; (InSector, room) }\n"
    "sea {\n"
    "  Position: {7.5, 0, 0}; Rotation: {-1.5708, 0, 0}; Quad: {11, 12}\n"
    "  PbrMaterial: {metallic: 0, roughness: 0.5}\n"
    "  Water: {shallow_color: {200, 200, 200}, deep_color: {200, 200, 200}, visibility: 0.001}\n"
    "}\n"
    "camera { Position: {10, 5, 0}; Rotation: {-0.5, 1.5708, 0}; Camera: {fov: 60} }\n"
    "view {\n"
    "  View: {\n"
    "    camera: camera, clear: {enabled: true, color: {0, 0, 0, 255}},\n"
    "    lighting: {enabled: true}, culling: {enabled: true, portals: true}\n"
    "  }\n"
    "}\n";

void SectorIsolation_lamp_lights_sea_through_window(void) {
    // portals/sector_isolation
    /* The lamp of a room lights the sea outside where it shines through the window, not through
     * the wall beside it. */
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    test_int(ecs_script_run(world, "sea", iso_sea, NULL), 0);
    unsigned char *lit = iso_frame(world, "sector_iso_sea.png");
    ecs_entity_t lamp = ecs_lookup(world, "lamp");
    PointLight *light = ecs_get_mut(world, lamp, PointLight);
    light->intensity = 0;
    ecs_modified(world, lamp, PointLight);
    unsigned char *dark = iso_frame(world, "sector_iso_sea.png");

    /* The sea at x 4.5 and z 3.5, 0 and -3.5 */
    const int32_t cols[] = { 21, 48, 75 };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        int32_t at = (45 * ISO_WIDTH + cols[i]) * 4;
        printf("column %d: lit %d, dark %d\n", cols[i], lit[at], dark[at]);
        test_assert(dark[at] > 0);
        if (i == 1) {
            test_assert(lit[at] - dark[at] >= ISO_CHANGED);
        } else {
            test_assert(abs(lit[at] - dark[at]) <= ISO_SAME);
        }
    }

    stbi_image_free(lit);
    stbi_image_free(dark);
    ecs_fini(world);
}

/** A room full of fog with a window at x = 2 and a hatch in its ceiling, without a light: outside
 * the window a black block under the black sky and the sea, behind it also a world apart. What
 * shows through an opening is the light the fog scatters in alone */
static const char *iso_haze =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.camera\n"
    "using box.portal\n"
    "using box.material\n"
    "using box.light\n"
    "opaque { MeshShader: {} }\n"
    "water { MeshShader: {water: true} }\n"
    "$ { AmbientLight: {intensity: 0} }\n"
    "room {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 3}\n"
    "  SectorFog: {color: {0.5, 0.5, 0.5}, density: 0.3}\n"
    "}\n"
    "beyond {\n"
    "  Sector\n"
    "  SectorApart\n"
    "  AreaVolume: {shape: [{2, -9}, {20, -9}, {20, 9}, {2, 9}], height: 9}\n"
    "}\n"
    "window {\n"
    "  Position: {2, 1.2, 0}\n"
    "  Portal\n"
    "  AreaRect: {size: {1.6, 1.6}, normal: {1, 0, 0}}\n"
    "  PortalSides: {front: room}\n"
    "}\n"
    "hatch {\n"
    "  Position: {0, 3, 0}\n"
    "  Portal\n"
    "  PortalSkyOnly\n"
    "  AreaRect: {size: {2, 2}, normal: {0, 1, 0}}\n"
    "  PortalSides: {front: room}\n"
    "}\n"
    "block {\n"
    "  Position: {6, 2.2, 1}; Box: {0.2, 2, 1.6}; Rgb: {0, 0, 0}\n"
    "  PbrMaterial: {metallic: 0, roughness: 1}\n"
    "}\n"
    "sea {\n"
    "  Position: {32.5, 0, 0}; Rotation: {-1.5708, 0, 0}; Quad: {60, 60}\n"
    "  PbrMaterial: {metallic: 0, roughness: 0.5}\n"
    "  Water: {visibility: 0.001}\n"
    "}\n"
    "camera { Position: {-1.5, 1.2, 0}; Rotation: {0, -1.5708, 0}; Camera: {fov: 60} }\n"
    "view {\n"
    "  View: {\n"
    "    camera: camera, clear: {enabled: true, color: {0, 0, 0, 255}},\n"
    "    lighting: {enabled: true}, culling: {enabled: true, portals: true}\n"
    "  }\n"
    "}\n";

void SectorIsolation_fog_covers_sky_and_sea(void) {
    // portals/sector_isolation
    /* The fog of a room lies as thick before the sky and the sea seen from it as before a block
     * beside them, before the sky of a world apart and before the sky in a hatch that shows the sky
     * alone. */
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    test_int(ecs_script_run(world, "haze", iso_haze, NULL), 0);
    unsigned char *image = iso_frame(world, "sector_iso_haze.png");
    int32_t block = image[(26 * ISO_WIDTH + 54) * 4];
    int32_t sky = image[(26 * ISO_WIDTH + 42) * 4];
    int32_t sea = image[(40 * ISO_WIDTH + 42) * 4];
    stbi_image_free(image);

    ecs_set(world, ecs_lookup(world, "window"), PortalSides, {
        .front = ecs_lookup(world, "room"), .back = ecs_lookup(world, "beyond") });
    image = iso_frame(world, "sector_iso_haze.png");
    int32_t apart = image[(26 * ISO_WIDTH + 42) * 4];
    stbi_image_free(image);

    ecs_entity_t camera = ecs_lookup(world, "camera");
    ecs_set(world, camera, Position, {0, 0.5f, 0});
    ecs_set(world, camera, Rotation, {1.5f, 0, 0});
    image = iso_frame(world, "sector_iso_haze.png");
    int32_t hatch = image[(32 * ISO_WIDTH + 48) * 4];
    stbi_image_free(image);

    printf("block %d, sky %d, sea %d, apart %d, hatch %d\n", block, sky, sea, apart, hatch);
    test_assert(block >= 100);
    test_assert(abs(sky - block) <= ISO_SAME);
    test_assert(abs(sea - block) <= ISO_SAME);
    test_assert(abs(apart - sky) <= ISO_SAME);
    test_assert(hatch >= 100);
    ecs_fini(world);
}

void SectorIsolation_fog_stays_in_sector(void) {
    // portals/sector_isolation
    /* The fog of b, where that of a is, does not show in a. The lamps of b, more than a cell keeps,
     * neither light the fog of a nor take the place of its own lamp, but for the one the gate lets
     * in. */
    const char *names[] = { "fog_a", "fog_b" };
    ecs_world_t *world = iso_air_world();
    int32_t i;
    for (i = 0; i < 2; i ++) {
        char *path = flecs_asprintf("twin.%s", names[i]);
        ecs_entity_t e = ecs_entity(world, { .name = path });
        ecs_set(world, e, Position, {-3.5f, 1.5f, i ? 6 : 4});
        ecs_add_pair(world, e, InSector, ecs_lookup(world, i ? "twin.b" : "twin.a"));
        ecs_add(world, e, FogVolume);
        FogVolume *f = ecs_get_mut(world, e, FogVolume);
        glm_vec3_copy((vec3){ 1.2f, 1.4f, i ? 1.0f : 2.8f }, f->extent);
        f->density = 0.3f;
        f->edge_fade = 0;
        ecs_modified(world, e, FogVolume);
        ecs_os_free(path);
    }

    unsigned char *image = iso_frame(world, "sector_iso_air.png");
    image = iso_without(world, image, "fog_b", true);
    image = iso_without(world, image, "leaks", true);
    image = iso_without(world, image, "doorway", false);
    image = iso_without(world, image, "own", false);
    image = iso_without(world, image, "fog_a", false);
    stbi_image_free(image);
    ecs_fini(world);
}

/** Frames that the lamp of SectorIsolation_lamp_carried_through_door flies */
#define ISO_CARRY_FRAMES (44)

/** Largest change of the red light from one of them to the next, as a share */
#define ISO_CARRY_STEP (0.08f)

/** Change of a pixel that shows, and how many such pixels a hull that moves 2 mm may have */
#define ISO_CARRY_PIXEL (6)
#define ISO_CARRY_CHANGED (12)

/** A room, its door at z 4 and a body that flies through that at 3 units per second, with a red
 * lamp ahead of its middle */
static const char *iso_carry =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.portal\n"
    "using box.physics\n"
    "using box.material\n"
    "using box.light\n"
    "near {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-4, 0}, {4, 0}, {4, 4}, {-4, 4}], height: 3}\n"
    "}\n"
    "door {\n"
    "  Position: {0, 1.2, 4}\n"
    "  Portal\n"
    "  AreaRect: {size: {2.4, 2.4}, normal: {0, 0, 1}}\n"
    "}\n"
    "floor_near { Position: {0, -0.1, 2}; Box: {8, 0.2, 4}; Rgb: {200, 200, 200} }\n"
    "floor_near { (InSector, near) }\n"
    "craft {\n"
    "  Position: {0, 1.2, 2.9}\n"
    "  Box: {0.1, 0.1, 0.1}\n"
    "  RigidBody: {density: 10, velocity: {0, 0, 3}}\n"
    "  PortalActor\n"
    "  (InSector, near)\n"
    "  lamp {\n"
    "    Position: {0, -0.2, 0.12}\n"
    "    PointLight: {intensity: 4, range: 5}\n"
    "    Rgb: {255, 40, 40}\n"
    "  }\n"
    "}\n";

/** What is behind the door of iso_carry when that is a room */
static const char *iso_carry_far =
    "using box.view\n"
    "far {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-4, 4}, {4, 4}, {4, 8}, {-4, 8}], height: 3}\n"
    "}\n";

/** Render one frame into an image file.
 *
 * @param world The world
 * @return Its pixels, ISO_WIDTH by ISO_HEIGHT with four channels, to free with stbi_image_free
 */
static unsigned char* iso_carry_image(
    ecs_world_t *world)
{
    ecs_entity_t e = ecs_entity(world, { .name = "capture" });
    ecs_set(world, e, Surface, {.width = ISO_WIDTH, .height = ISO_HEIGHT,
        .write_to_file = "sector_iso_carry.png", .resolution_scale = 1});
    ecs_progress(world, ISO_DELTA);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/sector_iso_carry.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *image = stbi_load(path, &w, &h, &n, 4);
    ecs_os_free(path);
    test_assert(image != NULL);
    test_int(w, ISO_WIDTH);
    test_int(h, ISO_HEIGHT);

    return image;
}

/** Render one frame and get how red it is.
 *
 * @param world The world
 * @return Mean of the red channel, 0 to 255
 */
static float iso_red(
    ecs_world_t *world)
{
    unsigned char *image = iso_carry_image(world);
    float result = 0;
    for (int32_t i = 0; i < ISO_WIDTH * ISO_HEIGHT * 4; i += 4) {
        result += (float)image[i];
    }

    stbi_image_free(image);

    return result / (float)(ISO_WIDTH * ISO_HEIGHT);
}

/** Create the world of iso_carry with a view from the near room.
 *
 * @param room Whether a room is behind the door, else the outdoors
 * @param first Script to run before the others, NULL for none
 * @return The world
 */
static ecs_world_t* iso_carry_world(
    bool room,
    const char *first)
{
    ecs_world_t *world = iso_world(ISO_OUT);
    ecs_delete(world, ecs_lookup(world, "twin"));
    ecs_singleton_set(world, PhysicsWorld, {{0, 0, 0}});
    if (first) {
        test_int(ecs_script_run(world, "carry_first", first, NULL), 0);
    }

    test_int(ecs_script_run(world, "carry", iso_carry, NULL), 0);
    if (room) {
        test_int(ecs_script_run(world, "carry_far", iso_carry_far, NULL), 0);
    }

    ecs_entity_t near = ecs_lookup(world, "near");
    ecs_entity_t floor = ecs_entity(world, { .name = "floor_far" });
    ecs_set(world, floor, Position, {0, -0.1f, 6});
    ecs_set(world, floor, Box, {8, 0.2f, 4});
    ecs_set(world, floor, Rgb, {200, 200, 200});
    if (room) {
        ecs_add_pair(world, floor, InSector, ecs_lookup(world, "far"));
    }

    ecs_entity_t c = ecs_get(world, ecs_lookup(world, "view"), View)->camera;
    ecs_set(world, c, Position, {0, 2.2f, 0.2f});
    ecs_set(world, c, Rotation, {-0.45f, GLM_PIf, 0});
    ecs_set(world, c, Camera, {.fov = 70, .near_ = 0.05f, .far_ = 100});
    ecs_add_pair(world, c, InSector, near);

    return world;
}

/** Fly the craft of iso_carry through the door.
 *
 * @param world The world
 * @param name What to print the light of the frames with
 * @return Largest change of the red light from one frame to the next, as a share
 */
static float iso_carry_worst(
    ecs_world_t *world,
    const char *name)
{
    ecs_entity_t near = ecs_lookup(world, "near"), craft = ecs_lookup(world, "craft");
    float last = 0, worst = 0;
    for (int32_t i = 0; i < ISO_CARRY_FRAMES; i ++) {
        float red = iso_red(world), step = i < ISO_SETTLE ? 0 : fabsf(red - last) / last;
        printf("%s frame %d, z %.2f in %s: red %.2f, step %.3f\n", name, i,
            ecs_get(world, craft, Position)->z,
            ecs_has_pair(world, craft, InSector, near) ? "near" : "far", red, step);
        worst = fmaxf(worst, step);
        last = red;
    }

    test_assert(last > 1);
    test_assert(ecs_get(world, craft, Position)->z > 4.8);
    test_bool(ecs_has_pair(world, craft, InSector, near), false);

    return worst;
}

void SectorIsolation_lamp_carried_through_door(void) {
    // portals/sector_isolation
    /* A lamp on a body that flies from room to room, or outdoors, does not flicker in the door */
    for (int32_t room = 0; room < 2; room ++) {
        ecs_world_t *world = iso_carry_world(room, NULL);
        float worst = iso_carry_worst(world, room ? "room" : "outdoors");
        ecs_fini(world);
        test_assert(worst < ISO_CARRY_STEP);
    }
}

/** The near and the far room of iso_carry with a lamp and an ambient of their own, black floors and
 * a white hull on the craft, whose own lamp is off */
static const char *iso_carry_hull =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.view\n"
    "using box.light\n"
    "using box.physics\n"
    "near {\n"
    "  AmbientLight: {sky: {60, 60, 60}, ground: {30, 30, 30}, intensity: 1}\n"
    "  lamp { Position: {1.5, 2.6, 2}; PointLight: {intensity: 6, range: 9}; (InSector, near) }\n"
    "}\n"
    "lintel_near { Position: {0, 2.9, 3.99}; Box: {8, 1, 0.02}; Rgb: {0, 0, 0} }\n"
    "lintel_near { (InSector, near) }\n"
    "floor_near { Rgb: {0, 0, 0} }\n"
    "floor_far { Rgb: {0, 0, 0} }\n"
    "craft {\n"
    "  RigidBody: {density: 10, velocity: {0, 0, 0}}\n"
    "  Rgb: {200, 200, 200}\n"
    "  lamp { PointLight: {intensity: 0} }\n"
    "  hull { Position: {0, 0, 0}; Box: {0.8, 0.2, 0.9}; Rgb: {200, 200, 200} }\n"
    "}\n";

/** What is behind the door for iso_carry_hull when that is a room */
static const char *iso_carry_hull_far =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.view\n"
    "using box.light\n"
    "far {\n"
    "  AmbientLight: {sky: {10, 10, 10}, ground: {5, 5, 5}, intensity: 1}\n"
    "  lamp { Position: {-1.5, 2.6, 7}; PointLight: {intensity: 3, range: 9}; (InSector, far) }\n"
    "}\n"
    "lintel_far { Position: {0, 2.9, 4.01}; Box: {8, 1, 0.02}; Rgb: {0, 0, 0}; (InSector, far) }\n";

/** What is behind the door for iso_carry_hull when that is the outdoors */
static const char *iso_carry_hull_outdoors =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.view\n"
    "using box.light\n"
    "lamp_out { Position: {-1.5, 2.6, 7}; PointLight: {intensity: 3, range: 9} }\n"
    "lintel_out { Position: {0, 2.9, 4.01}; Box: {8, 1, 0.02}; Rgb: {0, 0, 0} }\n";

/** A crate that stands in another door of the near room, made before the craft of iso_carry */
static const char *iso_carry_crate =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.view\n"
    "using box.portal\n"
    "near {}\n"
    "side_door {\n"
    "  Position: {-4, 1.2, 2}\n"
    "  Portal\n"
    "  AreaRect: {size: {1.6, 2.4}, normal: {-1, 0, 0}}\n"
    "}\n"
    "crate {\n"
    "  Position: {-4, 1.2, 2}\n"
    "  Box: {0.5, 0.5, 0.5}\n"
    "  Rgb: {200, 200, 200}\n"
    "  PortalActor\n"
    "  (InSector, near)\n"
    "}\n";

/** Render the craft of iso_carry at rest.
 *
 * @param world The world
 * @param z Where it is along its way through the door
 * @return The pixels, to free with stbi_image_free
 */
static unsigned char* iso_carry_at(
    ecs_world_t *world,
    double z)
{
    ecs_entity_t craft = ecs_lookup(world, "craft");
    ecs_set(world, craft, Position, {0, 1.2, z});
    for (int32_t i = 0; i < ISO_SETTLE; i ++) {
        ecs_progress(world, ISO_DELTA);
    }

    return iso_carry_image(world);
}

void SectorIsolation_hull_carried_through_door(void) {
    // portals/sector_isolation
    /* A body in a door is drawn and lit on both sides of it: nothing of it changes at once where it
     * gets into the door, where its middle passes it and where it leaves it, also while a crate
     * stands in another door of the room */
    const double at[] = {3.45, 4, 4.55};
    for (int32_t side = 0; side < 5; side ++) {
        bool crate = side == 4, room = side < 2 || crate, back = side % 2;
        ecs_world_t *world = iso_carry_world(room, crate ? iso_carry_crate : NULL);
        test_int(ecs_script_run(world, "carry_hull", iso_carry_hull, NULL), 0);
        test_int(ecs_script_run(world, "carry_hull_far", room ? iso_carry_hull_far
            : iso_carry_hull_outdoors, NULL), 0);
        ecs_entity_t c = ecs_get(world, ecs_lookup(world, "view"), View)->camera;
        ecs_set(world, c, Position, {0, 2.2f, back ? 6.4f : 1.6f});
        if (back) {
            ecs_set(world, c, Rotation, {-0.45f, 0, 0});
            ecs_remove_pair(world, c, InSector, EcsWildcard);
            if (room) {
                ecs_add_pair(world, c, InSector, ecs_lookup(world, "far"));
            }
        }

        for (int32_t k = 0; k < 3; k ++) {
            unsigned char *a = iso_carry_at(world, at[k] - 0.001);
            unsigned char *b = iso_carry_at(world, at[k] + 0.001);
            int32_t changed = 0, lit = 0;
            for (int32_t i = 0; i < ISO_WIDTH * ISO_HEIGHT * 4; i += 4) {
                changed += abs(a[i] - b[i]) > ISO_CARRY_PIXEL;
                lit += a[i] > 60;
            }

            printf("%s%s from %s, z %.2f: %d pixels change, %d lit\n", crate ? "crate, " : "",
                room ? "room" : "outdoors", back ? "far" : "near", at[k], changed, lit);
            stbi_image_free(a);
            stbi_image_free(b);
            test_assert(lit > 30);
            test_assert(changed <= ISO_CARRY_CHANGED);
        }

        test_bool(ecs_has_pair(world, ecs_lookup(world, "craft"), InSector,
            ecs_lookup(world, "near")), false);
        ecs_fini(world);
    }
}
