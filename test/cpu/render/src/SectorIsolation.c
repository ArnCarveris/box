/**
 * @file SectorIsolation.c
 * @brief Two sectors at one position stay apart: each camera sees, picks and walks into only what
 * its own sector owns, each light is tagged with the sector that owns it and its shadow takes only
 * the casters of the sectors it lights; the portal between them opens each to the other.
 *
 * Seen from above, x to the right and z up: rooms a and b share one outline at one position and
 * the gate between them stands in the middle, its normal along +x, a in front of it and b
 * behind. Prop a (owned by a) stands on the axis of the gate, prop b (owned by b) further up.
 * The lamps of a and b hang at one point, too far from the gate to shine through it; the wide
 * lamp of a hangs next to the gate and shines through it into b.
 *
 *   z 10 +-----------+
 *        |  b    o   |   o  the eyes of the cameras and the walkers
 *        |  a    |   |
 *   z  5 |  a  gate  |
 *        |  *        |   *  the lamps of a and b
 *   z  0 +-----------+
 *       x -5   0     5
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include "bake.h"
#include "captures.h"
#include "lights.h"
#include "packet_light.h"
#include "wind.h"
#include "../portal/portal.h"
#include <box_render_null.h>

/** The rooms, the gate and the props */
static const char *isolation_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.portal\n"
    "twin {\n"
    "  a { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  b { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  gate {\n"
    "    Position: {0, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "  }\n"
    "  prop_a { Position: {-3, 0.5, 5}; Box: {1, 1, 1}; (InSector, a) }\n"
    "  prop_b { Position: {-3, 0.5, 8}; Box: {1, 1, 1}; (InSector, b) }\n"
    "}\n";

/** Add a point light that casts shadows to a sector.
 *
 * @param world The world
 * @param sector The sector that owns it
 * @param x Position x
 * @param y Position y
 * @param z Position z
 * @param range Its range
 * @return The light
 */
static ecs_entity_t isolation_light(
    ecs_world_t *world,
    ecs_entity_t sector,
    float x,
    float y,
    float z,
    float range)
{
    ecs_entity_t e = ecs_new(world);

    ecs_set(world, e, Position, {x, y, z});
    ecs_add_pair(world, e, InSector, sector);
    ecs_add(world, e, PointLight);

    PointLight *p = ecs_get_mut(world, e, PointLight);
    p->intensity = 1.0f;
    p->range = range;
    p->shadows = true;
    ecs_modified(world, e, PointLight);

    return e;
}

/** Add an actor that carries a sector.
 *
 * @param world The world
 * @param sector The sector it is in
 * @param x Position x
 * @param y Position y
 * @param z Position z
 * @return The actor
 */
static ecs_entity_t isolation_actor(
    ecs_world_t *world,
    ecs_entity_t sector,
    float x,
    float y,
    float z)
{
    ecs_entity_t e = ecs_new(world);

    ecs_set(world, e, Position, {x, y, z});
    ecs_add(world, e, PortalActor);
    ecs_add_pair(world, e, InSector, sector);

    return e;
}

/** Add a camera in a sector, its eye at the north end looking south (-z), and a view of it that
 * culls by portals and renders shadows.
 *
 * @param world The world
 * @param sector The sector the camera is in
 * @return The view
 */
static ecs_entity_t isolation_view(
    ecs_world_t *world,
    ecs_entity_t sector)
{
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {-3, 1.5f, 9.5f});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_pair(world, camera, InSector, sector);

    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *v = ecs_get_mut(world, view, View);
    v->camera = camera;
    v->shadows.enabled = true;
    v->culling.enabled = true;
    v->culling.portals = true;
    ecs_modified(world, view, View);

    return view;
}

/** Create a world with the scene that renders into the null backend.
 *
 * @param null Receives the backend
 * @return The world
 */
static ecs_world_t* isolation_world(
    box_render_null_t **null)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, Scene, {.punctual_shadows = true});

    test_int(ecs_script_run(world, "isolation", isolation_scene, NULL), 0);

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    PortalSides *portal = ecs_ensure(world, gate, PortalSides);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, PortalSides);
    ecs_progress(world, 0.1f);

    return world;
}

/** Look up an entity of the scene.
 *
 * @param world The world
 * @param name Its name under twin
 * @return The entity
 */
static ecs_entity_t isolation_get(
    ecs_world_t *world,
    const char *name)
{
    char *path = flecs_asprintf("twin.%s", name);
    ecs_entity_t result = ecs_lookup(world, path);

    ecs_os_free(path);
    test_assert(result != 0);

    return result;
}

/** Cast a ray from an actor and get what it hits first.
 *
 * @param world The world
 * @param actor The actor the ray starts at
 * @param dir Direction of the ray
 * @return The entity hit, 0 for none
 */
static ecs_entity_t isolation_pick(
    ecs_world_t *world,
    ecs_entity_t actor,
    const float *dir)
{
    const Position *p = ecs_get(world, actor, Position);
    vec3 origin = {p->x, p->y, p->z};
    PickHit hit;

    box_pick_ray(world, 0, origin, (float*)dir, 0, actor, &hit);

    return hit.entity;
}

/** Render a frame into the null backend.
 *
 * @param world The world
 * @param null The backend
 * @return The packet the backend received
 */
static const box_render_packet_t* isolation_frame(
    ecs_world_t *world,
    box_render_null_t *null)
{
    ecs_progress(world, 0);
    box_render_sync(world);

    return &null->last;
}

/** Find the tag of a light in the view list of the default scene.
 *
 * @param world The world
 * @param light The light
 * @return Index plus one of its sector (box_render_light_t sector), -1 when it is not listed
 */
static int32_t isolation_light_sector(
    ecs_world_t *world,
    ecs_entity_t light)
{
    box_bake_light_set_t set;
    int32_t i, result = -1;

    box_bake_view_lights(box_render_lights_state(world), 0, &set);
    for (i = 0; i < set.count; i ++) {
        if (set.entities[i] == light) {
            result = (int32_t)set.lights[i].sector;
        }
    }

    return result;
}

/** Find the shadow tile of a light in a packet.
 *
 * @param p The packet
 * @param light The light
 * @return Its tile
 */
static const box_render_shadow_tile_t* isolation_tile(
    const box_render_packet_t *p,
    ecs_entity_t light)
{
    const box_render_shadow_tile_t *result = NULL;
    int32_t i;

    for (i = 0; i < ecs_vec_count(&p->shadow_tiles); i ++) {
        const box_render_shadow_tile_t *t = ecs_vec_get_t(
            &p->shadow_tiles, box_render_shadow_tile_t, i);
        if (t->light == light) {
            result = t;
        }
    }

    test_assert(result != NULL);

    return result;
}

/** Check whether the shadow tile of a light takes the casters of a sector.
 *
 * @param p The packet
 * @param tile The tile
 * @param sector Index of the sector
 * @return Whether its flags hold the sector
 */
static bool isolation_tile_lit(
    const box_render_packet_t *p,
    const box_render_shadow_tile_t *tile,
    int32_t sector)
{
    test_assert(tile->lit_count > sector);

    return *ecs_vec_get_t(&p->sunlit, bool, tile->lit_first + sector);
}

/** Check whether the portal block of a view sees an entity of the scene.
 *
 * @param world The world
 * @param p The packet
 * @param view The view
 * @param e The entity, a unit box
 * @return Whether the view sees it
 */
static bool isolation_sees(
    ecs_world_t *world,
    const box_render_packet_t *p,
    ecs_entity_t view,
    ecs_entity_t e)
{
    const box_portal_index_t *index = box_portal_index(world);
    const Position *at = ecs_get(world, e, Position);
    uint32_t code = box_sector_owner_code(index->sector, box_sector_owner(world, e));
    vec3 min = {at->x - 0.5f, at->y - 0.5f, at->z - 0.5f};
    vec3 max = {at->x + 0.5f, at->y + 0.5f, at->z + 0.5f};
    bool result = false;
    int32_t i;

    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        if (v->view == view) {
            test_assert(v->portal_count > 0);
            result = box_portal_block_sees(
                ecs_vec_get_t(&p->portals, vec4, v->portal_first), code, min, max);
        }
    }

    return result;
}

void SectorIsolation_ambient_of_sector(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t view = isolation_view(world, isolation_get(world, "a"));
    float before[8], after[8];
    const box_render_packet_t *p;
    int32_t i, k;

    /* The AmbientLight of a room is no light of the scene */
    for (k = 0; k < 2; k ++) {
        float *out = k ? after : before;
        p = isolation_frame(world, null);
        for (i = 0; i < ecs_vec_count(&p->views); i ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
            if (v->view == view) {
                ecs_os_memcpy(out, v->lights.ambient_sky, 4 * ECS_SIZEOF(float));
                ecs_os_memcpy(out + 4, v->lights.ambient_ground, 4 * ECS_SIZEOF(float));
            }
        }

        ecs_set(world, isolation_get(world, "a"), AmbientLight, {
            .sky = {255, 0, 0}, .ground = {0, 255, 0}, .intensity = 5
        });
    }

    test_assert(before[0] > 0);
    for (i = 0; i < 8; i ++) {
        test_flt(after[i], before[i]);
    }

    ecs_fini(world);
}

void SectorIsolation_pick_own_sector(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_get(world, "a");
    ecs_entity_t b = isolation_get(world, "b");
    ecs_entity_t in_a = isolation_actor(world, a, -3, 0.5f, 9.5f);
    ecs_entity_t in_b = isolation_actor(world, b, -3, 0.5f, 9.5f);
    ecs_progress(world, 0.1f);

    /* Prop b stands between the actors and prop a: only the actor in b hits it */
    vec3 south = {0, 0, -1};
    test_uint(isolation_pick(world, in_a, south), isolation_get(world, "prop_a"));
    test_uint(isolation_pick(world, in_b, south), isolation_get(world, "prop_b"));

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_pick_through_portal(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t b = isolation_get(world, "b");
    ecs_entity_t in_b = isolation_actor(world, b, 3, 0.5f, 5);
    ecs_progress(world, 0.1f);

    /* The ray from b passes the gate into a and hits the prop of a */
    vec3 west = {-1, 0, 0};
    test_uint(isolation_pick(world, in_b, west), isolation_get(world, "prop_a"));

    /* A ray at prop a that passes beside the gate (at z 6.75) stays in b and passes it */
    ecs_set(world, in_b, Position, {3, 0.5f, 8.5f});
    ecs_progress(world, 0.1f);
    vec3 south_west = {-6, 0, -3.5f};
    test_uint(isolation_pick(world, in_b, south_west), 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_walk_own_sector(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t in_a = isolation_actor(world, isolation_get(world, "a"), -3, 2.9f, 8);
    ecs_entity_t in_b = isolation_actor(world, isolation_get(world, "b"), -3, 2.9f, 8);
    int32_t i;

    ecs_add(world, in_a, FirstPersonController);
    ecs_add(world, in_b, FirstPersonController);
    for (i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    /* The walker in a falls through prop b to the ground, the one in b stands on it */
    test_assert(fabsf(ecs_get(world, in_a, Position)->y - 1.7f) < 0.05f);
    test_assert(fabsf(ecs_get(world, in_b, Position)->y - 2.7f) < 0.05f);

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_lights_owned(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_get(world, "a");
    ecs_entity_t b = isolation_get(world, "b");
    ecs_entity_t lamp_a = isolation_light(world, a, -3, 2.5f, 1.5f, 3);
    ecs_entity_t lamp_b = isolation_light(world, b, -3, 2.5f, 1.5f, 3);
    isolation_view(world, a);
    isolation_frame(world, null);

    /* The lamps hang at one point: each is tagged with the sector that owns it */
    const box_portal_index_t *index = box_portal_index(world);
    test_int(isolation_light_sector(world, lamp_a), box_sector_index_of(index->sector, a) + 1);
    test_int(isolation_light_sector(world, lamp_b), box_sector_index_of(index->sector, b) + 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_shadow_casters_own_sector(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_get(world, "a");
    ecs_entity_t lamp = isolation_light(world, a, -3, 2.5f, 1.5f, 3);
    ecs_entity_t wide = isolation_light(world, a, -1, 1.2f, 5, 6);
    isolation_view(world, a);
    const box_render_packet_t *p = isolation_frame(world, null);
    const box_portal_index_t *index = box_portal_index(world);
    int32_t ia = box_sector_index_of(index->sector, a);
    int32_t ib = box_sector_index_of(index->sector, isolation_get(world, "b"));

    /* The lamp of a does not reach the gate: its shadow takes the casters of a only */
    const box_render_shadow_tile_t *tile = isolation_tile(p, lamp);
    test_bool(isolation_tile_lit(p, tile, ia), true);
    test_bool(isolation_tile_lit(p, tile, ib), false);

    /* The wide lamp shines through the gate: its shadow takes the casters of b too */
    tile = isolation_tile(p, wide);
    test_bool(isolation_tile_lit(p, tile, ia), true);
    test_bool(isolation_tile_lit(p, tile, ib), true);

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_camera_sees_own_sector(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t view_a = isolation_view(world, isolation_get(world, "a"));
    ecs_entity_t view_b = isolation_view(world, isolation_get(world, "b"));
    ecs_entity_t prop_a = isolation_get(world, "prop_a");
    ecs_entity_t prop_b = isolation_get(world, "prop_b");
    const box_render_packet_t *p = isolation_frame(world, null);

    /* Both look at both props from one eye: each sees only the prop of its own sector */
    test_bool(isolation_sees(world, p, view_a, prop_a), true);
    test_bool(isolation_sees(world, p, view_a, prop_b), false);
    test_bool(isolation_sees(world, p, view_b, prop_b), true);
    test_bool(isolation_sees(world, p, view_b, prop_a), false);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Get the view of the packet of a view entity.
 *
 * @param p The packet
 * @param view The view entity
 * @return The view
 */
static const box_render_view_t* isolation_packet_view(
    const box_render_packet_t *p,
    ecs_entity_t view)
{
    const box_render_view_t *result = NULL;
    int32_t i;

    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        result = v->view == view ? v : result;
    }

    test_assert(result != NULL);
    return result;
}

void SectorIsolation_sector_light_settings(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_get(world, "a");
    ecs_entity_t b = isolation_get(world, "b");
    ecs_entity_t view_a = isolation_view(world, a);
    ecs_entity_t view_b = isolation_view(world, b);
    ecs_entity_t stars = ecs_new(world);
    ecs_entity_t lamp = ecs_new(world);

    // The scene has a white sun and hazes with its atmosphere; b is lit by a scene of its own
    ecs_singleton_set(world, Scene, {.aerial_perspective = true});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_set(world, stars, Scene, {0});
    ecs_add_pair(world, lamp, EcsChildOf, stars);
    ecs_set(world, lamp, DirectionalLight, {.intensity = 1});
    ecs_set(world, lamp, Rgb, {0, 0, 255});
    ecs_set(world, b, LightSettings, {.enabled = true, .scene = stars});
    const box_render_packet_t *p = isolation_frame(world, null);
    const box_render_view_t *va = isolation_packet_view(p, view_a);
    const box_render_view_t *vb = isolation_packet_view(p, view_b);

    // The view in a keeps its own settings
    test_bool(va->light_settings.atmosphere, true);
    test_assert(va->light_settings.scene == 0);
    test_assert((va->features & BOX_RENDER_FEATURE_AERIAL) != 0);
    test_assert(va->lights.sun_color[0] > 0.0f);

    // The view in b has those of its sector: no atmosphere, and the blue sun only
    test_bool(vb->light_settings.atmosphere, false);
    test_assert(vb->light_settings.scene == stars);
    test_assert((vb->features & BOX_RENDER_FEATURE_AERIAL) == 0);
    test_assert(vb->lights.sun_color[0] == 0.0f);
    test_assert(vb->lights.sun_color[2] > 0.0f);

    // So does a capture of its camera
    ecs_entity_t camera = ecs_get(world, view_b, View)->camera;
    test_int(box_render_capture(world, &(box_render_capture_desc_t){
        .path = "sector_light.png", .camera = camera, .width = 32, .height = 32}), 0);
    p = isolation_frame(world, null);
    const box_render_view_t *shot = ecs_vec_last_t(&p->views, box_render_view_t);
    test_assert(shot->target != 0);
    test_bool(shot->light_settings.atmosphere, false);
    test_assert(shot->light_settings.scene == stars);

    // The camera passes the gate into a: the settings of b go with the sector
    ecs_remove_pair(world, camera, InSector, EcsWildcard);
    ecs_add_pair(world, camera, InSector, a);
    p = isolation_frame(world, null);
    vb = isolation_packet_view(p, view_b);
    test_bool(vb->light_settings.atmosphere, true);
    test_assert(vb->lights.sun_color[0] > 0.0f);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Make room a or b a world apart, which shares its position with the outdoors.
 *
 * @param world The world
 * @param name The room
 * @return The sector
 */
static ecs_entity_t isolation_apart(
    ecs_world_t *world,
    const char *name)
{
    ecs_entity_t e = isolation_get(world, name);
    ecs_add_id(world, e, SectorApart);

    return e;
}

/** Add a view of the outdoors from where the views of the rooms look.
 *
 * @param world The world
 * @return The view
 */
static ecs_entity_t isolation_view_outdoors(
    ecs_world_t *world)
{
    ecs_entity_t view = isolation_view(world, isolation_get(world, "a"));
    ecs_remove_pair(world, ecs_get(world, view, View)->camera, InSector, EcsWildcard);

    return view;
}

/** Add a directional light, one of a primary color so a view tells which one lights it.
 *
 * @param world The world
 * @param sector The sector that owns it, 0 for the outdoors
 * @param color The color
 * @param intensity The intensity
 * @return The light
 */
static ecs_entity_t isolation_sun(
    ecs_world_t *world,
    ecs_entity_t sector,
    Rgb color,
    float intensity)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, DirectionalLight, {.intensity = intensity});
    ecs_set_ptr(world, e, Rgb, &color);
    ecs_set(world, e, Rotation, {0.8f, 0, 0});
    if (sector) {
        ecs_add_pair(world, e, InSector, sector);
    }

    return e;
}

/** Check that a view is lit by one sun, that of a color channel.
 *
 * @param v The view
 * @param channel The channel, 0 to 2
 */
static void isolation_lit_by(
    const box_render_view_t *v,
    int32_t channel)
{
    int32_t i;
    test_uint(v->lights.directional, 1);
    for (i = 0; i < 3; i ++) {
        test_bool(v->lights.sun_color[i] > 0, i == channel);
    }
}

void SectorIsolation_apart_own_sun(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_apart(world, "a");
    ecs_entity_t b = isolation_apart(world, "b");
    ecs_entity_t view_a = isolation_view(world, a);
    ecs_entity_t view_b = isolation_view(world, b);
    ecs_entity_t view_out = isolation_view_outdoors(world);

    /* The sun of a, by far the brightest, lights a alone: without a sun of their own b and the
     * outdoors take the default one */
    isolation_sun(world, a, (Rgb){255, 0, 0}, 50);
    const box_render_packet_t *p = isolation_frame(world, null);
    isolation_lit_by(isolation_packet_view(p, view_a), 0);
    uint32_t buffer = isolation_packet_view(p, view_out)->lights.buffer;
    test_assert(isolation_packet_view(p, view_a)->lights.buffer != buffer);
    test_uint(isolation_packet_view(p, view_b)->lights.buffer, buffer);

    /* The sun of the outdoors lights them both */
    isolation_sun(world, 0, (Rgb){0, 255, 0}, 1);
    p = isolation_frame(world, null);
    isolation_lit_by(isolation_packet_view(p, view_a), 0);
    isolation_lit_by(isolation_packet_view(p, view_b), 1);
    isolation_lit_by(isolation_packet_view(p, view_out), 1);

    /* Until b has its own. The lamps of the scene reach every view, tagged with their sectors
     * and with their shadow tiles */
    ecs_entity_t sun_b = isolation_sun(world, b, (Rgb){0, 0, 255}, 1);
    isolation_light(world, a, -3, 1, 2, 5);
    p = isolation_frame(world, null);
    isolation_lit_by(isolation_packet_view(p, view_a), 0);
    isolation_lit_by(isolation_packet_view(p, view_b), 2);
    isolation_lit_by(isolation_packet_view(p, view_out), 1);
    test_uint(isolation_packet_view(p, view_a)->lights.count, 2);
    test_uint(isolation_packet_view(p, view_b)->lights.count, 2);
    test_uint(isolation_packet_view(p, view_out)->lights.count, 2);

    const box_render_lights_t *l = box_render_lights_state(world);
    const box_light_list_t *lists[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        int32_t index = box_lights_find(ECS_CONST_CAST(box_render_lights_t*, l), i ? a : 0);
        test_assert(index != -1);
        lists[i] = &ecs_vec_get_t(&l->scenes, box_light_scene_t, index)->lists[BOX_LIGHTS_VIEW];
        test_int(ecs_vec_count(&lists[i]->lights), 2);
    }

    const box_render_light_t *lamp = ecs_vec_get_t(&lists[0]->lights, box_render_light_t, 1);
    test_assert(lamp->shadow != BOX_RENDER_SHADOW_NONE);
    test_assert(!ecs_os_memcmp_t(lamp, ecs_vec_get_t(&lists[1]->lights, box_render_light_t, 1),
        box_render_light_t));

    /* And again once b has lost it */
    ecs_delete(world, sun_b);
    p = isolation_frame(world, null);
    isolation_lit_by(isolation_packet_view(p, view_b), 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void SectorIsolation_apart_own_sky(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_apart(world, "a");
    ecs_entity_t b = isolation_apart(world, "b");
    ecs_entity_t view_a = isolation_view(world, a);
    ecs_entity_t view_b = isolation_view(world, b);
    ecs_entity_t view_out = isolation_view_outdoors(world);

    /* The sky of a comes first, and neither time of day names its lights */
    ecs_entity_t sun_a = isolation_sun(world, a, (Rgb){255, 0, 0}, 50);
    ecs_entity_t sky_a = ecs_new_w_pair(world, InSector, a);
    ecs_add(world, sky_a, Atmosphere);
    ecs_get_mut(world, sky_a, Atmosphere)->sun = sun_a;
    ecs_modified(world, sky_a, Atmosphere);

    ecs_entity_t sun = isolation_sun(world, 0, (Rgb){0, 255, 0}, 1);
    ecs_entity_t sky = ecs_new(world);
    ecs_add(world, sky, Atmosphere);
    ecs_get_mut(world, sky, Atmosphere)->sun = sun;
    ecs_modified(world, sky, Atmosphere);
    ecs_set(world, sky, TimeOfDay, {.hour = 9, .day_of_year = 172, .latitude = 20});
    isolation_frame(world, null);
    const box_render_packet_t *p = isolation_frame(world, null);
    const box_render_view_t *va = isolation_packet_view(p, view_a);
    const box_render_view_t *vb = isolation_packet_view(p, view_b);
    const box_render_view_t *vo = isolation_packet_view(p, view_out);
    test_uint(va->atmos.entity, sky_a);
    test_uint(vb->atmos.entity, sky);
    test_uint(vo->atmos.entity, sky);
    test_assert(va->atmosphere != vo->atmosphere);
    test_uint(vb->atmosphere, vo->atmosphere);
    test_assert(va->atmos.sun_color[0] > 0 && va->atmos.sun_color[1] == 0);
    test_assert(vo->atmos.sun_color[0] == 0 && vo->atmos.sun_color[1] > 0);

    /* The hour of the outdoors turns its own sun, which b follows, not that of a */
    vec3 was_a, was_out;
    glm_vec3_copy(ECS_CONST_CAST(float*, va->lights.sun), was_a);
    glm_vec3_copy(ECS_CONST_CAST(float*, vo->lights.sun), was_out);
    ecs_set(world, sky, TimeOfDay, {.hour = 15, .day_of_year = 172, .latitude = 20});
    isolation_frame(world, null);
    p = isolation_frame(world, null);
    va = isolation_packet_view(p, view_a);
    vb = isolation_packet_view(p, view_b);
    vo = isolation_packet_view(p, view_out);
    test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, va->lights.sun), was_a) == 0);
    test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, vo->lights.sun), was_out) > 0.1f);
    test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, vb->lights.sun),
        ECS_CONST_CAST(float*, vo->lights.sun)) == 0);

    /* A time of day in a turns the sun of a alone */
    glm_vec3_copy(ECS_CONST_CAST(float*, vo->lights.sun), was_out);
    ecs_set(world, sky_a, TimeOfDay, {.hour = 7, .day_of_year = 172, .latitude = 20});
    isolation_frame(world, null);
    p = isolation_frame(world, null);
    va = isolation_packet_view(p, view_a);
    vo = isolation_packet_view(p, view_out);
    test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, va->lights.sun), was_a) > 0.1f);
    test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, vo->lights.sun), was_out) == 0);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Check which rooms cast in the sun cascades of a view.
 *
 * @param world The world
 * @param p The packet
 * @param v The view
 * @param a Whether room a casts
 * @param b Whether room b casts
 */
static void isolation_casts(
    ecs_world_t *world,
    const box_render_packet_t *p,
    const box_render_view_t *v,
    bool a,
    bool b)
{
    const box_sector_index_t *index = box_sector_index(world);
    int32_t at_a = box_sector_index_of(index, isolation_get(world, "a"));
    int32_t at_b = box_sector_index_of(index, isolation_get(world, "b"));
    test_assert(at_a > 0 && at_b > 0);
    test_assert(v->sunlit_key != 0);
    test_bool(*ecs_vec_get_t(&p->sunlit, bool, v->sunlit_first + at_a), a);
    test_bool(*ecs_vec_get_t(&p->sunlit, bool, v->sunlit_first + at_b), b);
}

void SectorIsolation_apart_own_shadows(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t a = isolation_apart(world, "a");
    ecs_entity_t b = isolation_apart(world, "b");
    ecs_entity_t views[3] = {
        isolation_view(world, a), isolation_view(world, b), isolation_view_outdoors(world)
    };

    int32_t i;

    /* Only b has a sun of its own: b casts in its cascades alone, and neither room in those of
     * the sun of the outdoors. Grass is of the outdoors */
    const box_render_grass_t grass = { .shadow = 50 };
    isolation_sun(world, 0, (Rgb){0, 255, 0}, 1);
    ecs_entity_t sun = isolation_sun(world, b, (Rgb){0, 0, 255}, 1);
    const box_render_packet_t *p = isolation_frame(world, null);
    for (i = 0; i < 3; i ++) {
        const box_render_view_t *v = isolation_packet_view(p, views[i]);
        test_bool(v->shadows.enabled, true);
        test_bool(v->shadows.apart, i == 1);
        test_bool(box_render_grass_cascades(&grass, &v->shadows) != 0, i != 1);
        isolation_casts(world, p, v, false, i == 1);
    }

    /* Nor in b once it has lost it */
    ecs_delete(world, sun);
    p = isolation_frame(world, null);
    test_bool(isolation_packet_view(p, views[1])->shadows.apart, false);
    isolation_casts(world, p, isolation_packet_view(p, views[1]), false, false);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Count the runs of 2D shapes a packet draws.
 *
 * @param p The packet
 * @return The runs
 */
static int32_t isolation_runs(
    const box_render_packet_t *p)
{
    return ecs_vec_count(&p->runs);
}

void SectorIsolation_flat_shapes_only_seen(void) {
    // portal/isolation
    box_render_null_t *null;
    ecs_world_t *world = isolation_world(&null);
    ecs_entity_t b = isolation_get(world, "b");
    isolation_view(world, isolation_get(world, "a"));

    /* A label of b on something that moves, behind the gate */
    ecs_entity_t mover = ecs_new(world), label = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {-3, 1, 8});
    ecs_set(world, label, Position, {0, 0, 0});
    ecs_set(world, label, Rect, {1, 1});
    ecs_add_pair(world, mover, InSector, b);
    ecs_add_pair(world, label, InSector, b);

    /* No view sees b while its gate is shut: the label is neither drawn nor placed */
    ecs_entity_t gate = isolation_get(world, "gate");
    ecs_set(world, gate, PortalCover, {.open = 0});
    isolation_frame(world, null);
    const box_render_packet_t *p = isolation_frame(world, null);
    test_int(isolation_runs(p), 0);
    ecs_set(world, label, Position, {2, 0, 0});
    ecs_set(world, label, Rgb, {255, 0, 0});
    p = isolation_frame(world, null);
    test_int(isolation_runs(p), 0);

    /* Seen from its own room it is drawn, where it is by now */
    isolation_view(world, b);
    p = isolation_frame(world, null);
    test_int(isolation_runs(p), 1);

    box_render_draws_t *d = box_draws_state(world);
    const DrawSlot *slot = ecs_get(world, label, DrawSlot);
    box_draw_batch_t *batch = box_draws_batch(d, slot->batch);
    test_bool(batch->unseen, false);
    test_int(batch->full, 0);
    test_flt(box_draws_slot_transform(batch, slot->slot)->rows[0][3], -1);

    ecs_fini(world);
    box_render_null_free(null);
}
