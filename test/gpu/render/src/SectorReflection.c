/**
 * @file SectorReflection.c
 * @brief Mirrors, reflection probes and baked light show what their own sector shows, and nothing
 * of a sector that shares its position.
 *
 * Rooms a and b share one outline at one position, with b as a world apart or not. Room a holds the
 * floor, a red lit box and, for the probes, a metal ball; room b holds a green lit box, lamps and
 * nearer mirrors or a stronger probe. None of the boxes and lamps is in the image itself, nor does
 * a lamp light what is, so they change it only through what the floor or the ball reflects. Room c
 * is beside both, behind a portal of one of them.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Width in pixels of the images */
#define REFL_WIDTH (96)

/** Height in pixels of the images */
#define REFL_HEIGHT (64)

/** Seconds of a frame */
#define REFL_DELTA (1.0f / 60.0f)

/** Frames rendered at least before an image is kept */
#define REFL_SETTLE (6)

/** Frames the captures may take at most */
#define REFL_FRAMES (400)

/** Largest channel difference between two images that show the same */
#define REFL_SAME (2)

/** Least channel difference between two images that show something else */
#define REFL_CHANGED (16)

/** The modules every script of the scene uses */
#define REFL_USING \
    "using box.transform\n" \
    "using box.geometry\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.material\n" \
    "using box.light\n" \
    "using box.camera\n"

/** The rooms, the portal from a to c, what is in every scene, and the camera */
static const char *refl_rooms =
    REFL_USING
    "a {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "  AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.02}\n"
    "}\n"
    "b {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "  AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.02}\n"
    "}\n"
    "c {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{5, 0}, {10, 0}, {10, 10}, {5, 10}], height: 3}\n"
    "}\n"
    "gate {\n"
    "  Position: {5, 1.5, 7}\n"
    "  Portal\n"
    "  AreaRect: {size: {4, 3}, normal: {1, 0, 0}}\n"
    "}\n"
    "sun { DirectionalLight: {intensity: 0} }\n"
    "dim { AmbientLight: {sky: {255, 255, 255}, ground: {255, 255, 255}, intensity: 0.02} }\n"
    "blue {\n"
    "  Position: {5.4, 1.2, 7}; Box: {1, 2, 2}; Rgb: {0, 0, 0}\n"
    "  Emissive: {strength: 6, color: {20, 20, 255}}; (InSector, c)\n"
    "}\n"
    "cam {\n"
    "  Position: {0, 1.4, 9.5}; Rotation: {-0.5, 0, 0}\n"
    "  Camera: {fov: 40, near_: 0.05, far_: 100}\n"
    "}\n";

/** What stands behind the frame of a mirror and of a bake: lit boxes over the far floor */
static const char *refl_far =
    REFL_USING
    "red {\n"
    "  Position: {-0.8, 1.3, 3.5}; Box: {1, 1, 1}; Rgb: {0, 0, 0}\n"
    "  Emissive: {strength: 6, color: {255, 20, 20}}; (InSector, a)\n"
    "}\n"
    "green {\n"
    "  Position: {0.8, 1.3, 3.5}; Box: {1, 1, 1}; Rgb: {0, 0, 0}\n"
    "  Emissive: {strength: 6, color: {20, 255, 20}}; (InSector, b)\n"
    "}\n"
    "lamp { Position: {1, 1, 5}; PointLight: {intensity: 6, range: 4}; (InSector, b) }\n"
    "baked {\n"
    "  Position: {-1, 1, 5}; (InSector, b)\n"
    "  PointLight: {intensity: 6, range: 4, bake: Baked}\n"
    "}\n"
    "own_baked {\n"
    "  Position: {1.5, 1, 6}; (InSector, a)\n"
    "  PointLight: {intensity: 2, range: 2, bake: Baked}\n"
    "}\n"
    "white {\n"
    "  Position: {-2.3, 1.3, 3.5}; Box: {1, 1, 1}; Rgb: {255, 255, 255}; (InSector, a)\n"
    "}\n"
    "own { Position: {-2.3, 1.5, 4.6}; PointLight: {intensity: 40, range: 1.2}; (InSector, a) }\n";

/** What stands beside the frame of a probe, and the ball that reflects it */
static const char *refl_near =
    REFL_USING
    "floor { Position: {0, -0.1, 5}; Box: {10, 0.2, 10}; Rgb: {200, 200, 200}; (InSector, a) }\n"
    "red {\n"
    "  Position: {-3.5, 1.2, 7}; Box: {1, 1, 1}; Rgb: {0, 0, 0}\n"
    "  Emissive: {strength: 6, color: {255, 20, 20}}; (InSector, a)\n"
    "}\n"
    "green {\n"
    "  Position: {3.5, 1.2, 7}; Box: {1, 1, 1}; Rgb: {0, 0, 0}\n"
    "  Emissive: {strength: 6, color: {20, 255, 20}}; (InSector, b)\n"
    "}\n"
    "lamp { Position: {2, 1, 7}; PointLight: {intensity: 6, range: 4}; (InSector, b) }\n"
    "own { Position: {-3.5, 1, 9}; PointLight: {intensity: 6, range: 2}; (InSector, a) }\n"
    "ball {\n"
    "  Position: {0, 1.2, 7}; Sphere: {radius: 0.6, segments: 48, smooth: true}; NoBake\n"
    "  Rgb: {240, 240, 240}; PbrMaterial: {metallic: 1, roughness: 0.05}; (InSector, a)\n"
    "}\n";

/** The mirror a sees, and two nearer to the camera in b */
static const char *refl_mirrors =
    REFL_USING
    "floor {\n"
    "  Position: {0, -0.01, 5}; Box: {10, 0.02, 10}; Rgb: {230, 230, 230}; (InSector, a)\n"
    "  PbrMaterial: {metallic: 1, roughness: 0.02}; PlanarReflection: {resolution: 1}\n"
    "}\n"
    "near_1 {\n"
    "  Position: {0, 0.19, 5}; Box: {10, 0.02, 10}; Rgb: {230, 230, 230}; (InSector, b)\n"
    "  PbrMaterial: {metallic: 1, roughness: 0.02}; PlanarReflection: {resolution: 1}\n"
    "}\n"
    "near_2 {\n"
    "  Position: {0, 0.39, 5}; Box: {10, 0.02, 10}; Rgb: {230, 230, 230}; (InSector, b)\n"
    "  PbrMaterial: {metallic: 1, roughness: 0.02}; PlanarReflection: {resolution: 1}\n"
    "}\n";

/** The probe of a, and one of b at its place that comes before it */
static const char *refl_probes =
    REFL_USING
    "probe {\n"
    "  Position: {0, 1.2, 7}; (InSector, a)\n"
    "  ReflectionProbe: {extent: {5, 3, 5}, projection: {5, 3, 5}}\n"
    "}\n"
    "strong {\n"
    "  Position: {0, 1.2, 7}; (InSector, b)\n"
    "  ReflectionProbe: {extent: {5, 3, 5}, projection: {5, 3, 5}, priority: 5}\n"
    "}\n";

/** A plain floor, which the baked light lights */
static const char *refl_floor =
    REFL_USING
    "floor { Position: {0, -0.1, 5}; Box: {10, 0.2, 10}; Rgb: {200, 200, 200}; (InSector, a) }\n";

/** What brings the light of the rooms into the image */
typedef enum refl_mode_t {
    REFL_MIRROR,    /**< A PlanarReflection */
    REFL_PROBE,     /**< A ReflectionProbe */
    REFL_SCENE,     /**< The scene probe of a ReflectionBake */
    REFL_BAKE       /**< The probe grid of a LightBake */
} refl_mode_t;

/** A world with the rooms */
typedef struct refl_t {
    ecs_world_t *world;     /**< The world */
    ecs_entity_t bake;      /**< Singleton of the bake: ReflectionBake or LightBake */
} refl_t;

/** Create a headless world with the rooms.
 *
 * @param mode What brings the light of the rooms into the image
 * @param room Name of the room the camera and the floor or the ball are in
 * @param apart Name of the room that is a world apart, NULL for none
 * @return The world
 */
static refl_t refl_new(
    refl_mode_t mode,
    const char *room,
    const char *apart)
{
    refl_t s = { .world = ecs_init() };
    ecs_world_t *world = s.world;
    bool probes = mode == REFL_PROBE || mode == REFL_SCENE;
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, Scene, {.reflections = probes, .baked = mode == REFL_BAKE});

    test_int(ecs_script_run(world, "rooms", refl_rooms, NULL), 0);
    test_int(ecs_script_run(world, "boxes", probes ? refl_near : refl_far, NULL), 0);
    if (mode != REFL_SCENE) {
        test_int(ecs_script_run(world, "extra", mode == REFL_MIRROR ? refl_mirrors
            : mode == REFL_PROBE ? refl_probes : refl_floor, NULL), 0);
    }

    ecs_entity_t gate = ecs_lookup(world, "gate");
    PortalSides *portal = ecs_ensure(world, gate, PortalSides);
    portal->front = ecs_lookup(world, "a");
    portal->back = ecs_lookup(world, "c");
    ecs_modified(world, gate, PortalSides);

    if (apart) {
        ecs_add_id(world, ecs_lookup(world, apart), SectorApart);
    }

    const char *shown[] = { "cam", "floor", "ball" };
    for (int32_t i = 0; i < (probes ? 3 : 2); i ++) {
        ecs_entity_t e = ecs_lookup(world, shown[i]);
        ecs_remove_pair(world, e, InSector, EcsWildcard);
        ecs_add_pair(world, e, InSector, ecs_lookup(world, room));
    }

    if (mode == REFL_MIRROR) {
        ecs_set(world, ecs_new(world), MeshShader, {.planar_reflection = true});
    }

    if (probes) {
        ecs_set(world, ecs_lookup(world, "cam"), Rotation, {-0.1f, 0, 0});
    }

    s.bake = probes ? ecs_id(ReflectionBake) : ecs_id(LightBake);
    if (probes) {
        ecs_singleton_set(world, ReflectionBake, {.resolution = 64, .budget_ms = 8,
            .scene_probe = mode == REFL_SCENE, .scene_probe_height = 1.5f});
    } else if (mode == REFL_BAKE) {
        ecs_singleton_set(world, LightBake, {.probe_spacing = 1, .bounces = 1,
            .capture_size = 32, .budget_ms = 8, .bounds_padding = 1, .compute = true});
    }

    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *v = ecs_get_mut(world, view, View);
    v->camera = ecs_lookup(world, "cam");
    v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
    v->lighting = (LightSettings){.enabled = true, .reflections = probes,
        .baked = mode == REFL_BAKE};
    v->culling.enabled = true;
    v->culling.portals = true;
    ecs_modified(world, view, View);

    return s;
}

/** Check whether every capture of a world is done.
 *
 * @param s The world
 * @return Whether it is
 */
static bool refl_captured(
    const refl_t *s)
{
    const ReflectionBakeStatus *reflections = ecs_get(s->world, s->bake, ReflectionBakeStatus);
    const LightBakeStatus *light = ecs_get(s->world, s->bake, LightBakeStatus);

    return (!reflections || reflections->converged) && (!light || light->converged);
}

/** Render until the captures are done, then an image into the temporary folder, and load it.
 *
 * @param s The world
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* refl_frame(
    const refl_t *s)
{
    const char *file = "sector_reflection.png";
    ecs_world_t *world = s->world;
    ecs_entity_t e = ecs_lookup(world, "capture");
    int32_t i;
    if (!e) {
        e = ecs_entity(world, { .name = "capture" });
    }

    ecs_set(world, e, Surface, {.width = REFL_WIDTH, .height = REFL_HEIGHT,
        .resolution_scale = 1});

    for (i = 0; i < REFL_FRAMES && (i < REFL_SETTLE || !refl_captured(s)); i ++) {
        ecs_progress(world, REFL_DELTA);
        box_render_sync(world);
    }

    test_assert(i < REFL_FRAMES);
    ecs_set(world, e, Surface, {.width = REFL_WIDTH, .height = REFL_HEIGHT,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    ecs_progress(world, REFL_DELTA);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *result = stbi_load(path, &w, &h, &n, 4);
    test_assert(result != NULL);
    test_int(w, REFL_WIDTH);
    test_int(h, REFL_HEIGHT);
    ecs_os_free(path);

    return result;
}

/** Check that an image of a world without an entity is the same as before or differs, and free
 * the image before.
 *
 * @param before The image before
 * @param after The image after
 * @param name Name of the entity
 * @param same Whether they must be the same
 */
static void refl_compare(
    unsigned char *before,
    const unsigned char *after,
    const char *name,
    bool same)
{
    int32_t i, worst = 0;
    for (i = 0; i < REFL_WIDTH * REFL_HEIGHT * 4; i ++) {
        int32_t d = (i & 3) == 3 ? 0 : abs((int)before[i] - (int)after[i]);
        worst = d > worst ? d : worst;
    }

    printf("without %s: worst %d\n", name, worst);
    if (same) {
        test_assert(worst <= REFL_SAME);
    } else {
        test_assert(worst >= REFL_CHANGED);
    }

    stbi_image_free(before);
}

/** Delete an entity of a world.
 *
 * @param s The world
 * @param name Its name
 */
static void refl_delete(
    const refl_t *s,
    const char *name)
{
    ecs_entity_t e = ecs_lookup(s->world, name);
    test_assert(e != 0);
    ecs_delete(s->world, e);
}

/** Render the image of a world, then again after each of some entities is deleted, and check that
 * only the last of them changes it. Then free the world.
 *
 * @param s The world
 * @param names Names of the entities to delete, NULL terminated
 */
static void refl_expect_world(
    refl_t s,
    const char **names)
{
    unsigned char *before = refl_frame(&s);
    int32_t i;
    for (i = 0; names[i]; i ++) {
        refl_delete(&s, names[i]);
        unsigned char *after = refl_frame(&s);
        refl_compare(before, after, names[i], names[i + 1] != NULL);
        before = after;
    }

    stbi_image_free(before);
    ecs_fini(s.world);
}

/** Do refl_expect_world for the grid of a LightBake, with a new world per image: baking a part of
 * a grid again adds bounces, so it does not end where a new bake does.
 *
 * @param room Name of the room of the camera
 * @param apart Name of the room that is a world apart, NULL for none
 * @param names Names of the entities to delete, NULL terminated
 */
static void refl_expect_bake(
    const char *room,
    const char *apart,
    const char **names)
{
    unsigned char *before = NULL;
    int32_t i, k;
    for (i = 0; !i || names[i - 1]; i ++) {
        refl_t s = refl_new(REFL_BAKE, room, apart);
        for (k = 0; k < i; k ++) {
            refl_delete(&s, names[k]);
        }

        unsigned char *after = refl_frame(&s);
        if (i) {
            refl_compare(before, after, names[i - 1], names[i] != NULL);
        }

        before = after;
        ecs_fini(s.world);
    }

    stbi_image_free(before);
}

/** Do refl_expect_world, or for a LightBake refl_expect_bake, with new worlds.
 *
 * @param mode What brings the light of the rooms into the image
 * @param room Name of the room of the camera
 * @param apart Name of the room that is a world apart, NULL for none
 * @param names Names of the entities to delete, NULL terminated
 */
static void refl_expect(
    refl_mode_t mode,
    const char *room,
    const char *apart,
    const char **names)
{
    printf("mode %d, camera in %s, %s apart\n", (int)mode, room, apart ? apart : "none");
    if (mode == REFL_BAKE) {
        refl_expect_bake(room, apart, names);
    } else {
        refl_expect_world(refl_new(mode, room, apart), names);
    }
}

/** Render the ball of a, a world apart, whose probe captured while the camera was outdoors: probes
 * wait while every view is in a sector with a sun of its own.
 *
 * @param own Whether the sun is that of a, else of the outdoors
 * @param light SectorLight.sun of a, the part of the sun of the outdoors it takes without its own
 * @param without Name of an entity to delete first, NULL for none
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* refl_sun(
    bool own,
    float light,
    const char *without)
{
    refl_t s = refl_new(REFL_PROBE, "a", "a");
    ecs_entity_t a = ecs_lookup(s.world, "a"), cam = ecs_lookup(s.world, "cam");
    ecs_entity_t sun = ecs_new(s.world);
    ecs_set(s.world, sun, DirectionalLight, {.intensity = 3});
    ecs_set(s.world, sun, Rotation, {1.4f, 0, 0});
    ecs_set(s.world, a, SectorLight, {light});
    if (own) {
        ecs_add_pair(s.world, sun, InSector, a);
    }

    if (without) {
        refl_delete(&s, without);
    }

    ecs_remove_pair(s.world, cam, InSector, a);
    stbi_image_free(refl_frame(&s));
    ecs_add_pair(s.world, cam, InSector, a);
    unsigned char *result = refl_frame(&s);
    ecs_fini(s.world);

    return result;
}

/** Get the mean of the lower middle of the ball, which reflects the floor of its room.
 *
 * @param image An image with the ball, freed
 * @return The mean, 0 to 255
 */
static float refl_ball(
    unsigned char *image)
{
    float result = 0;
    int32_t x, y, k;
    for (y = 34; y < 46; y ++) {
        for (x = 40; x < 56; x ++) {
            for (k = 0; k < 3; k ++) {
                result += (float)image[(y * REFL_WIDTH + x) * 4 + k];
            }
        }
    }

    stbi_image_free(image);

    return result / (12 * 16 * 3);
}

void SectorReflection_mirror_shows_own_sector(void) {
    // portals/sector_reflection
    /* The floor of a mirrors the red box of a, not the green one of b, whose own two mirrors, both
     * nearer to the camera, take no mirror from a. */
    const char *names[] = { "green", "lamp", "near_1", "near_2", "red", NULL };
    refl_expect(REFL_MIRROR, "a", NULL, names);
    refl_expect(REFL_MIRROR, "a", "b", names);
    refl_expect(REFL_MIRROR, "a", "a", names);
}

void SectorReflection_mirror_shows_own_particles(void) {
    // portals/sector_reflection
    /* The view sees b through a door in a, so it draws the particles of b, but the floor of a
     * mirrors only that of a. */
    const char *names[] = { "dust_b", "dust_a", NULL };
    const char *gone[] = { "near_1", "near_2", "red", "green" };
    const char *rooms[] = { "a", "b" };
    refl_t s = refl_new(REFL_MIRROR, "a", NULL);
    int32_t i;
    for (i = 0; i < 4; i ++) {
        refl_delete(&s, gone[i]);
    }

    ecs_entity_t door = ecs_entity(s.world, { .name = "door" });
    ecs_set(s.world, door, Position, {0, 1.5f, 2});
    ecs_add(s.world, door, Portal);
    ecs_set(s.world, door, AreaRect, {.size = {10, 3}, .normal = {0, 0, 1}});
    PortalSides *sides = ecs_ensure(s.world, door, PortalSides);
    sides->front = ecs_lookup(s.world, "b");
    sides->back = ecs_lookup(s.world, "a");
    ecs_modified(s.world, door, PortalSides);

    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_entity(s.world, { .name = names[1 - i] });
        ecs_set(s.world, e, Position, {i ? 0.8f : -0.8f, 1.3f, 4});
        ecs_add_pair(s.world, e, InSector, ecs_lookup(s.world, rooms[i]));
        ecs_add(s.world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(s.world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->lifetime = (ParticleRange){100, 100};
        p->speed = (ParticleRange){0, 0};
        p->size = (ParticleRange){0.8f, 0.8f};
        ecs_modified(s.world, e, ParticleEmitter);
    }

    refl_expect_world(s, names);
}

void SectorReflection_probe_shows_own_sector(void) {
    // portals/sector_reflection
    /* The ball of a reflects the red box from the probe of a: neither the green box nor what the
     * lamp of b lights is in it, and the stronger probe of b lights nothing in a. */
    const char *names[] = { "green", "lamp", "strong", "red", NULL };
    refl_expect(REFL_PROBE, "a", NULL, names);
    refl_expect(REFL_PROBE, "a", "b", names);
    refl_expect(REFL_PROBE, "a", "a", names);
}

void SectorReflection_probe_lights_own_sector(void) {
    // portals/sector_reflection
    /* A ball in b reflects the green box from the probe of b and nothing of a. */
    const char *names[] = { "red", "probe", "green", NULL };
    refl_expect(REFL_PROBE, "b", NULL, names);
    refl_expect(REFL_PROBE, "b", "b", names);
}

void SectorReflection_probe_shows_neighbour(void) {
    // portals/sector_reflection
    /* Room c, behind a portal of a, shares no position with a, so the probe of a shows it. */
    const char *names[] = { "green", "blue", NULL };
    refl_expect(REFL_PROBE, "a", NULL, names);
    refl_expect(REFL_PROBE, "a", "b", names);
}

void SectorReflection_scene_probe_shows_one_sector(void) {
    // portals/sector_reflection
    /* The scene probe shows a, the first of the two, and lights nothing in b. */
    const char *names[] = { "green", "lamp", "red", NULL };
    const char *other[] = { "red", "ball", NULL };
    refl_expect(REFL_SCENE, "a", NULL, names);
    refl_expect(REFL_SCENE, "a", "b", names);
    refl_expect(REFL_SCENE, "b", NULL, other);
    refl_expect(REFL_SCENE, "b", "b", other);
}

void SectorReflection_bake_holds_one_sector(void) {
    // portals/sector_reflection
    /* The grid holds the light of a: the red box, but neither the green one nor the Mixed and the
     * Baked lamp of b. The floor of b takes nothing from it. Nor does a change in b bake a part of
     * the grid again, which would add bounces to it. */
    const char *names[] = { "green", "lamp", "baked", "red", NULL };
    const char *other[] = { "red", "green", "floor", NULL };
    const char *changes[] = { "green", "lamp", "baked", "red", NULL };
    refl_expect(REFL_BAKE, "a", NULL, names);
    refl_expect(REFL_BAKE, "a", "b", names);
    refl_expect(REFL_BAKE, "b", NULL, other);
    refl_expect(REFL_BAKE, "b", "b", other);
    refl_expect_world(refl_new(REFL_BAKE, "a", NULL), changes);
    refl_expect_world(refl_new(REFL_BAKE, "a", "b"), changes);
}

void SectorReflection_own_lamps_stay(void) {
    // portals/sector_reflection
    /* What the lamp of a lights shows in its probe, and its light and that of its Baked lamp is in
     * the grid. */
    const char *own[] = { "own", NULL };
    const char *own_baked[] = { "own_baked", NULL };
    const char *apart[] = { NULL, "b" };
    for (int32_t i = 0; i < 2; i ++) {
        refl_expect(REFL_PROBE, "a", apart[i], own);
        refl_expect(REFL_SCENE, "a", apart[i], own);
        refl_expect(REFL_BAKE, "a", apart[i], own);
        refl_expect(REFL_BAKE, "a", apart[i], own_baked);
    }

    refl_expect(REFL_PROBE, "a", "a", own);
}

void SectorReflection_apart_probe_takes_own_sun(void) {
    // portals/sector_reflection
    /* The probe of a, a world apart, shows the floor lit by the sun of a, or by that of the
     * outdoors with SectorLight.sun but not without, and beside its own sun what the lamp of a
     * lights. */
    const char *names[] = { "green", "lamp", "own" };
    float dark = refl_ball(refl_sun(false, 0, NULL));
    float outdoors = refl_ball(refl_sun(false, 1, NULL));
    float own = refl_ball(refl_sun(true, 0, NULL));
    printf("floor in the ball: no sun %f, of the outdoors %f, own %f\n", dark, outdoors, own);
    test_assert(dark < 60);
    test_assert(outdoors > dark + 40);
    test_assert(own > dark + 40);

    unsigned char *before = refl_sun(true, 0, NULL);
    for (int32_t i = 0; i < 3; i ++) {
        unsigned char *after = refl_sun(true, 0, names[i]);
        refl_compare(before, after, names[i], i < 2);
        before = after;
    }

    stbi_image_free(before);
}

void SectorReflection_corridor_of_other_lights_nothing(void) {
    // portals/sector_reflection
    /* Room c, joined to b alone, shows b in its probe, which reaches the ball of a: nothing of it
     * shows there. */
    const char *names[] = { "green", "lamp", "corridor", "ball", NULL };
    refl_t s = refl_new(REFL_PROBE, "a", NULL);
    ecs_entity_t gate = ecs_lookup(s.world, "gate");
    PortalSides *portal = ecs_ensure(s.world, gate, PortalSides);
    portal->front = ecs_lookup(s.world, "b");
    ecs_modified(s.world, gate, PortalSides);

    ecs_delete(s.world, ecs_lookup(s.world, "probe"));
    ecs_delete(s.world, ecs_lookup(s.world, "strong"));
    ecs_entity_t probe = ecs_entity(s.world, { .name = "corridor" });
    ecs_set(s.world, probe, Position, {5.5f, 1.2f, 7});
    ecs_add_pair(s.world, probe, InSector, ecs_lookup(s.world, "c"));
    ecs_set(s.world, probe, ReflectionProbe, {.extent = {9, 3, 5}, .blend = 1});
    refl_expect_world(s, names);
}
