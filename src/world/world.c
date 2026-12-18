/**
 * @file world/world.c
 * @brief Registers the box.world module and finds the focus of the streaming systems.
 */

#define BOX_WORLD_IMPL
#include "world.h"
#include "../pcg/pcg.h"
#include "emission.inl"

ECS_TAG_DECLARE(WorldFocus);
ECS_COMPONENT_DECLARE(ChunkGridGate);

bool box_world_is_root(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    bool result = true;
    ecs_entity_t parent = ecs_get_parent(world, e);
    while (parent && result) {
        result = !ecs_has(world, parent, WorldTransform);
        parent = ecs_get_parent(world, parent);
    }

    return result;
}

bool box_world_position(
    const ecs_world_t *world,
    ecs_entity_t e,
    dvec3 out)
{
    const Position *p = ecs_get(world, e, Position);
    WorldTransform buf;
    const WorldTransform *t = NULL;
    bool result = false;
    if (p && !ecs_has_id(world, e, ManualTransform) && box_world_is_root(world, e)) {
        out[0] = p->x;
        out[1] = p->y;
        out[2] = p->z;
        result = true;
    } else if ((t = box_transform_world(world, e, &buf))) {
        box_dvec3_copy(t->position, out);
        result = true;
    }

    return result;
}

bool box_world_frozen(
    const ecs_world_t *world,
    ecs_entity_t camera,
    dvec3 out)
{
    bool result = false;
    int32_t i;
    ecs_iter_t it = ecs_each(ECS_CONST_CAST(ecs_world_t*, world), ViewFreeze);
    while (ecs_each_next(&it)) {
        const ViewFreeze *f = ecs_field(&it, ViewFreeze, 0);
        for (i = 0; i < it.count && !result; i ++) {
            if (f[i].captured && f[i].camera == camera) {
                box_dvec3_copy(f[i].transform.position, out);
                result = true;
            }
        }
    }

    return result;
}

/** Find the camera of the first View by order that has one.
 *
 * @param world The world
 * @return The camera, 0 when no view has one
 */
static ecs_entity_t box_world_view_camera(
    const ecs_world_t *world)
{
    ecs_entity_t result = 0, first = 0;
    int32_t order = 0, i;
    ecs_iter_t it = ecs_each(ECS_CONST_CAST(ecs_world_t*, world), View);
    while (ecs_each_next(&it)) {
        const View *views = ecs_field(&it, View, 0);
        for (i = 0; i < it.count; i ++) {
            if (!views[i].camera || !ecs_is_alive(world, views[i].camera)) {
                continue;
            }

            if (!first || box_view_compare(views[i].order, it.entities[i], order, first) < 0) {
                first = it.entities[i];
                order = views[i].order;
                result = views[i].camera;
            }
        }
    }

    return result;
}

/** Add a focus to the output when it has a place in the world.
 *
 * @param world The world
 * @param e The entity
 * @param out The foci, NULL to count them
 * @param max Foci out holds
 * @param count Foci so far, incremented for the entity
 */
static void box_world_focus_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_world_focus_t *out,
    int32_t max,
    int32_t *count)
{
    dvec3 position;
    if (!box_world_frozen(world, e, position) && !box_world_position(world, e, position)) {
        goto done;
    }

    if (out && *count < max) {
        out[*count].entity = e;
        out[*count].scene = box_view_scene_of(world, e);
        box_dvec3_copy(position, out[*count].position);
    }

    (*count) ++;
done:
    return;
}

int32_t box_world_focus(
    const ecs_world_t *world,
    box_world_focus_t *out,
    int32_t max)
{
    int32_t result = 0, i;
    ecs_iter_t it = WorldFocus
        ? ecs_each_id(ECS_CONST_CAST(ecs_world_t*, world), WorldFocus)
        : (ecs_iter_t){0};
    while (WorldFocus && ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            box_world_focus_add(world, it.entities[i], out, max, &result);
        }
    }

    if (!result) {
        ecs_entity_t camera = box_world_view_camera(world);
        if (camera) {
            box_world_focus_add(world, camera, out, max, &result);
        }
    }

    return result;
}

/** Register the components of box.world.pcg in its own scope, without their prefix: pcg.Rule,
 * pcg.Scatter, pcg.Area.
 *
 * @param world The world, in the scope of box.world
 */
static void box_world_pcg_register(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t pcg = ecs_entity(world, { .name = "pcg" });
    ecs_add_id(world, pcg, EcsModule);
    ecs_set_scope(world, pcg);
    ecs_set_name_prefix(world, "Pcg");
    PcgRule = ecs_id(PcgRule) = ecs_entity(world, { .name = "Rule" });
    PcgPlaced = ecs_id(PcgPlaced) = ecs_entity(world, { .name = "Placed" });
    ECS_META_COMPONENT(world, PcgRange);
    ECS_META_COMPONENT(world, PcgCount);
    ECS_META_COMPONENT(world, PcgRegion);
    ECS_META_COMPONENT(world, PcgSpan);
    ECS_META_COMPONENT(world, PcgCrossing);
    ECS_META_COMPONENT(world, PcgSocket);
    ECS_META_COMPONENT(world, PcgMeet);
    ECS_META_COMPONENT(world, PcgContact);
    ECS_META_COMPONENT(world, PcgSocketFrame);
    ECS_META_COMPONENT(world, PcgAt);
    ECS_COMPONENT_DEFINE(world, PcgRuns);
    ecs_entity_t outputs = ecs_array(world, { .type = ecs_id(ecs_value_t), .count = 5 });
    ecs_struct(world, { .entity = ecs_id(PcgRuns), .members = {
        { .name = "breaks", .type = ecs_id(ecs_f32_t), .count = 4 },
        { .name = "emit", .type = outputs }
    }});
    ECS_META_COMPONENT(world, PcgLink);
    ECS_META_COMPONENT(world, PcgPlacement);
    ECS_META_COMPONENT(world, PcgAvoid);
    ECS_META_COMPONENT(world, PcgClaim);
    ECS_META_COMPONENT(world, PcgClaimed);
    ECS_META_COMPONENT(world, PcgAttach);
    ECS_META_COMPONENT(world, PcgAttached);
    ECS_META_COMPONENT(world, PcgClear);
    ECS_META_COMPONENT(world, PcgEdge);
    ECS_META_COMPONENT(world, PcgFrame);
    ECS_META_COMPONENT(world, PcgSection);
    ECS_META_COMPONENT(world, PcgHit);
    ECS_META_COMPONENT(world, PcgNear);
    ECS_META_COMPONENT(world, PcgSeam);
    ECS_META_COMPONENT(world, PathPlaceItem);
    ECS_META_COMPONENT(world, PcgItem);
    ECS_META_COMPONENT(world, PcgOption);
    ECS_META_COMPONENT(world, PcgFit);
    ECS_META_COMPONENT(world, PcgAxis);
    ECS_META_COMPONENT(world, PcgAlongMode);
    ECS_META_COMPONENT(world, PcgKind);
    ECS_META_COMPONENT(world, PcgRelation);
    ECS_META_COMPONENT(world, PcgScatter);
    ECS_META_COMPONENT(world, PcgCluster);
    ECS_META_COMPONENT(world, PcgPlace);
    ECS_META_COMPONENT(world, PcgChoice);
    ECS_META_COMPONENT(world, PcgBand);
    ECS_META_COMPONENT(world, PcgAlong);
    ECS_META_COMPONENT(world, PcgLots);
    ECS_META_COMPONENT(world, PcgSplitPart);
    ECS_META_COMPONENT(world, PcgSplit);
    ECS_META_COMPONENT(world, PcgInset);
    ECS_META_COMPONENT(world, PcgStamp);
    ECS_META_COMPONENT(world, PcgGrade);
    ECS_META_COMPONENT(world, PcgWhen);
    ECS_META_COMPONENT(world, PcgVariants);
    ECS_META_COMPONENT(world, PcgExclude);
    ECS_META_COMPONENT(world, PcgArea);
    ECS_META_COMPONENT(world, PcgInstanceMode);
    ECS_META_COMPONENT(world, PcgInstancing);
    ECS_META_COMPONENT(world, PcgStatus);
    ecs_add_id(world, ecs_id(PcgStatus), RuntimeState);
    ecs_set_name_prefix(world, NULL);
    ecs_set_scope(world, module);

    box_emit_hooks(world);
    box_owned_hooks(world, PcgRegion, BOX_OWNED_VEC(PcgRegion, footprint, PlanPoint));
    box_types_default(world, PcgScatter, { .density = 1 });
    box_types_default(world, PcgCluster, { .count = {1, 1}, .radius = 4 });
    box_types_default(world, PcgPlace, { .placement = { .yaw = {0, 360}, .scale = {1, 1} } });
    box_types_default(world, PcgAlong, { .spacing = 2, .chance = 1 });
    box_owned_hooks(world, PcgLots, BOX_OWNED_VEC(PcgLots, along, ecs_entity_t));
    box_types_default(world, PcgLots, { .width = {10, 10}, .depth = {16, 16} });
    box_types_default(world, PcgStamp, { .falloff = 1, .opacity = 1, .radius = 1 });
    box_types_default(world, PcgGrade, { .target = TargetGround, .falloff = 2, .strength = 1,
        .radius = 1 });
    box_owned_hooks(world, PcgWhen, BOX_OWNED_VEC(PcgWhen, materials, ecs_entity_t),
        BOX_OWNED_VEC(PcgWhen, relations, PcgRelation));
    box_types_default(world, PcgWhen, { .material_min = 0.5f, .field = -1, .chance = 1,
        .water = {0, -1} });
    box_owned_hooks(world, PcgVariants, BOX_OWNED_VEC(PcgVariants, models, ecs_entity_t));
    box_owned_hooks(world, PcgExclude, BOX_OWNED_VEC_OF(PcgExclude, skip, ecs_string_t),
        BOX_OWNED_VEC(PcgExclude, keep, ecs_entity_t));
    box_types_default(world, PcgArea, {0});
}

void BoxWorldImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxWorld);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxTexture);
    ECS_IMPORT(world, BoxTerrain);
    ECS_IMPORT(world, BoxTiles);

    ECS_TAG_DEFINE(world, WorldFocus);
    ECS_META_COMPONENT(world, ChunkGrid);
    ECS_META_COMPONENT(world, ChunkGridStatus);
    ecs_add_id(world, ecs_id(ChunkGridStatus), RuntimeState);
    ECS_META_COMPONENT(world, ChunkGridCell);
    ECS_META_COMPONENT(world, ScatterMode);
    ECS_META_COMPONENT(world, ScatterItem);
    ECS_META_COMPONENT(world, Scatter);
    ECS_META_COMPONENT(world, ScatterStatus);
    ecs_add_id(world, ecs_id(ScatterStatus), RuntimeState);
    ECS_META_COMPONENT(world, PathPlaceMode);
    ECS_META_COMPONENT(world, PathPlaceSide);
    ECS_META_COMPONENT(world, PathPlaceGround);
    ECS_META_COMPONENT(world, PathPrefab);
    ECS_META_COMPONENT(world, PathPlacePoint);
    ECS_META_COMPONENT(world, PathPlace);
    ECS_META_COMPONENT(world, PathPlaceStatus);
    ecs_add_id(world, ecs_id(PathPlaceStatus), RuntimeState);

    box_world_scatter_grid_import(world);
    box_world_chunk_import(world);
    box_world_scatter_import(world);
    box_world_path_place_import(world);
    box_world_footprints_import(world);
    box_world_pcg_register(world);
    box_world_pcg_import(world);
}
