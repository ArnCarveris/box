/**
 * @file render/water_below.c
 * @brief Gives a view whose eye is under a Water the body of that Water as its fog: the height fog
 * of the view (gpu_height_fog.c) with one density from the eye to the surface, so the scene fades
 * into the color it fades into from above.
 *
 * Only a Water whose back faces draw (BackFaceMode) is seen from below. A camera half in the water
 * shows both: the shader fogs only the pixels whose point of the near plane is under the surface,
 * and draws the water line between the two (height_fog.wgsl).
 *
 * A Water reaches the views in its own sector whose eye no DryVolume holds (controllers/water.c).
 * An eye in a sector also sees that of the outdoors through a portal that reaches under it,
 * where the fog starts. Its room lights a Water in a sector, the sun and the sky any other.
 */

#include "render.h"
#include "effects.h"
#include "lights.h"
#include "water.h"
#include "draw_material.h"
#include "draw_water.h"
#include "packet_portal.h"
#include "../controllers/controllers.h"
#include "../geometry/mesh_cache.h"
#include <math.h>

/** Distance from the eye within which its near plane lies, in near distances: enough for the
 * corners of a view 140 degrees wide */
#define BOX_WATER_BELOW_NEAR (3.0f)

/** Get the world bounds of a shape.
 *
 * @param cache The mesh cache
 * @param shape The shape
 * @param surface The surface of the shape, NULL for none
 * @param t Its world transform
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 * @return false for a shape without a mesh
 */
static bool box_water_below_bounds(
    const box_mesh_cache_t *cache,
    const ShapeMesh *shape,
    const ShapeSurface *surface,
    const WorldTransform *t,
    vec3 min,
    vec3 max)
{
    const box_mesh_t *mesh = cache && shape->mesh ? box_mesh_cache_get(cache, shape->mesh) : NULL;
    bool result = mesh && mesh->vertex_count;
    int32_t k;
    if (!result) {
        goto done;
    }

    bool bounded = surface && surface->surface.p[0][0];
    const float *lo = bounded ? surface->min : mesh->min;
    const float *hi = bounded ? surface->max : mesh->max;
    for (k = 0; k < 3; k ++) {
        float a = lo[k] * shape->scale[k], b = hi[k] * shape->scale[k];
        min[k] = glm_min(a, b);
        max[k] = glm_max(a, b);
    }

    box_transform_bounds(t, min, max, min, max);

done:
    return result;
}

/** Let water draw over every pixel of a view whose eye is under a Water: the rooms it sees through
 * openings lie behind the surface, which their dry pixels (BOX_RENDER_STENCIL_DRY) would cut.
 *
 * @param p The packet
 * @param at Index of the view
 */
static void box_water_below_wet(
    box_render_packet_t *p,
    int32_t at)
{
    box_render_view_t *views = ecs_vec_first_t(&p->views, box_render_view_t);
    box_render_view_t *v = &views[at];
    int32_t i, count = ecs_vec_count(&p->views);
    v->stencil_clear &= ~BOX_RENDER_STENCIL_DRY;
    for (i = 0; i < v->mark_count; i ++) {
        box_render_portal_mark_t *mark = ecs_vec_get_t(&p->portal_marks,
            box_render_portal_mark_t, v->mark_first + i);
        mark->parent &= ~BOX_RENDER_STENCIL_DRY;
        mark->child &= ~BOX_RENDER_STENCIL_DRY;
    }

    for (i = 0; i < count; i ++) {
        if (views[i].outer == at + 1) {
            views[i].opening_parent &= ~BOX_RENDER_STENCIL_DRY;
        }
    }
}

/** Get whether a view in a sector sees the outdoors under a height, through a portal it marks.
 *
 * @param p The packet
 * @param v The view
 * @param height The height relative to the render origin
 * @return Whether it does
 */
static bool box_water_below_window(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    float height)
{
    bool result = false;
    int32_t i, k;
    for (i = 0; i < v->mark_count && !result; i ++) {
        const box_render_portal_mark_t *mark = ecs_vec_get_t(&p->portal_marks,
            box_render_portal_mark_t, v->mark_first + i);
        bool outdoors = v->outdoor_regions & (1ull << (mark->child & BOX_RENDER_STENCIL_REGION));
        for (k = 0; k < mark->count && outdoors && !result; k ++) {
            const float *vert = *ecs_vec_get_t(&p->portal_mark_verts, vec4, mark->first + k);
            result = vert[1] < height;
        }
    }

    return result;
}

/** Light the body of a Water that is in a room by the room, at the point of the surface above the
 * eye. An apart sector has the sun and the sky of its own, as the outdoors.
 *
 * @param world The world
 * @param e The Water
 * @param v The view, whose fog is the body
 */
static void box_water_below_light(
    ecs_world_t *world,
    ecs_entity_t e,
    box_render_view_t *v)
{
    int32_t sector = (int32_t)(v->height_fog.owner % BOX_SECTOR_OWNER_SECOND) - 1;
    const float *eye = v->camera_transform[3];
    vec3 point = { eye[0], v->height_fog.settings.base_height, eye[2] };
    v->height_fog.lit = sector > 0 && box_sector_place(world, e, v->scene) == v->scene;
    if (v->height_fog.lit) {
        box_render_lights_up(world, v->light_settings.scene, box_sector_index(world), sector,
            point, v->height_fog.light);
    }
}

/** Give a view the WaterCaustics of the Water whose body is its fog, as its record holds them, so
 * what lies in the water shows the same caustics from below as through the surface.
 *
 * @param world The world
 * @param e The Water
 * @param v The view
 */
static void box_water_below_caustics(
    ecs_world_t *world,
    ecs_entity_t e,
    box_render_view_t *v)
{
    const box_render_packet_t *p = box_render_packet(world);
    const box_render_draws_t *d = box_draws_state(world);
    const WaterCaustics *caustics = ecs_get(world, e, WaterCaustics);
    const WaterFlow *flow = ecs_get(world, e, WaterFlow);
    box_render_material_t record;
    float frame[2] = { 0.0f, 0.0f };
    if (caustics && d) {
        box_draws_water_caustics_at(&d->materials, e, caustics, flow, p->time, frame);
    }

    box_draws_water_caustics_pack(&record, caustics, flow, frame, p->origin, p->time);
    v->height_fog.caustics[0] = record.caustics_offset[0];
    v->height_fog.caustics[1] = record.caustics_offset[1];
    v->height_fog.caustics[2] = record.caustics_frequency;
    v->height_fog.caustics[3] = record.caustics_phase;
    v->height_fog.caustics[4] = record.caustics_strength;
    v->height_fog.caustics[5] = record.caustics_depth;
}

/** Give the views whose near plane reaches under a Water in their sector its body as their fog,
 * and the views in a sector that look out under one of the outdoors (box_water_below_window),
 * however low the sector lies.
 *
 * The Water the eye is in comes before one it looks out into, under several the lowest surface is
 * the one it is in.
 *
 * @param world The world
 * @param e The Water entity
 * @param scene Scene of the Water
 * @param water The Water
 * @param min Minimum corner of its world bounds
 * @param max Maximum corner of its world bounds, whose height is that of its surface
 */
static void box_water_below_views(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t scene,
    const Water *water,
    const float *min,
    const float *max)
{
    box_render_packet_t *p = box_render_packet(world);
    const box_sector_index_t *index = box_sector_index(world);
    uint32_t owner = index
        ? box_sector_owner_code(index, box_sector_owner(world, e))
        : BOX_SECTOR_OWNER_OUTDOORS;
    bool outdoors = owner <= BOX_SECTOR_OWNER_OUTDOORS;
    float height = (float)((double)max[1] - p->origin[1]);
    int32_t i, count = ecs_vec_count(&p->views);
    for (i = 0; i < count; i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        const float *eye = v->camera_transform[3];
        float low = eye[1] - BOX_WATER_BELOW_NEAR * v->camera_data.near_;
        bool own = v->sector < 0 || box_sector_owner_admits(owner, v->sector);
        const box_render_view_height_fog_t *fog = &v->height_fog;
        double x = (double)eye[0] + p->origin[0], z = (double)eye[2] + p->origin[2];
        vec3 at = { (float)x, (float)((double)eye[1] + p->origin[1]), (float)z };
        if (!v->view || v->scene != scene || !v->light_settings.enabled ||
            v->camera_data.ortho || (own && !(low < height)) || x < min[0] || x > max[0] ||
            z < min[2] || z > max[2] ||
            (own && ecs_id(DryVolume) && box_water_shut_out(world, scene, e, at)) ||
            (!own && (!outdoors || !box_water_below_window(p, v, height))))
        {
            continue;
        }

        bool kept = fog->window == own
            ? !fog->window
            : fog->settings.base_height <= height;
        if (fog->water && kept) {
            continue;
        }

        v->height_fog.enabled = true;
        v->height_fog.water = true;
        v->height_fog.window = !own;
        v->height_fog.owner = owner;
        v->height_fog.time = (float)box_wrap(p->time, 60.0);
        v->height_fog.settings = (HeightFog){
            .density = 3.0f / glm_max(water->visibility, BOX_RENDER_WATER_MIN),
            .base_height = height,
            .max_opacity = 1.0f,
            .color = { water->deep_color.r, water->deep_color.g, water->deep_color.b },
            .sun_inscatter = 1.0f,
            .ambient_inscatter = 1.0f
        };
        box_water_below_light(world, e, v);
        box_water_below_caustics(world, e, v);
        box_render_packet_use(p, BOX_RENDER_SHADER_HEIGHT_FOG);
        if (outdoors && eye[1] < height) {
            box_water_below_wet(p, i);
        }
    }
}

/** Find the views under each Water that is seen from below.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractWaterBelow(
    ecs_iter_t *it)
{
    const Water *waters = ecs_field(it, Water, 0);
    const BackFaceMode *modes = ecs_field(it, BackFaceMode, 1);
    const ShapeMesh *shapes = ecs_field(it, ShapeMesh, 2);
    const WorldTransform *transforms = ecs_field(it, WorldTransform, 3);
    const ShapeSurface *surfaces = ecs_field(it, ShapeSurface, 5);
    ecs_world_t *world = it->world;
    const box_mesh_cache_t *cache = box_mesh_cache_of(world);
    bool spread = box_transform_spread(world, it->table);
    bool water_self = ecs_field_is_self(it, 0), mode_self = ecs_field_is_self(it, 1);
    bool shape_self = ecs_field_is_self(it, 2), surface_self = ecs_field_is_self(it, 5);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        WorldTransform buf;
        vec3 min, max;
        const WorldTransform *t = spread
            ? box_transform_spread_world(world, it->entities[i], &buf)
            : &transforms[i];
        if (modes[mode_self ? i : 0] != BackFaceCull &&
            box_water_below_bounds(cache, &shapes[shape_self ? i : 0],
                surfaces ? &surfaces[surface_self ? i : 0] : NULL, t, min, max))
        {
            box_water_below_views(world, it->entities[i], box_view_scene_field(it, 4, i),
                &waters[water_self ? i : 0], min, max);
        }
    }
}

void box_render_water_below_init(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.WaterBelow" }),
        .phase = RenderExtract,
        .query.terms = {
            { .id = ecs_id(Water), .inout = EcsIn },
            { .id = ecs_id(BackFaceMode), .inout = EcsIn },
            { .id = ecs_id(ShapeMesh), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn },
            {
                .id = ecs_id(Scene),
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone,
                .oper = EcsOptional
            },
            { .id = ecs_id(ShapeSurface), .inout = EcsIn, .oper = EcsOptional }
        },
        .callback = BoxRenderExtractWaterBelow
    });
}
