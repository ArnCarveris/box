/**
 * @file physics/room.c
 * @brief Gathers what stands still in the sectors and bakes it (room.h).
 */

#include "room.h"
#include "compound.h"

void box_physics_rooms_mark(
    PhysicsState *state,
    ecs_entity_t owner)
{
    if (owner) {
        ecs_map_ensure(&state->marks, owner);
    }
}

void box_physics_rooms_mark_tree(
    ecs_world_t *world,
    ecs_entity_t e)
{
    PhysicsState *state = ecs_singleton_get_mut(world, PhysicsState);
    ecs_iter_t it = ecs_children(world, e);
    box_physics_rooms_mark(state, box_sector_owner(world, e));
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            box_physics_rooms_mark_tree(world, it.entities[i]);
        }
    }
}

void box_physics_rooms_mark_static(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const RigidBody *rb = ecs_get(world, e, RigidBody);
    if (rb && rb->kind == RigidBodyStatic) {
        box_physics_rooms_mark(ecs_singleton_get_mut(world, PhysicsState),
            box_sector_owner(world, e));
    }
}

void box_physics_room_clear(
    box_physics_sector_t *room)
{
    if (b3Body_IsValid(room->body)) {
        b3DestroyBody(room->body);
    }

    if (room->compound) {
        b3DestroyCompound(room->compound);
    }

    room->body = b3_nullBodyId;
    room->compound = NULL;
}

/** Test whether an owner code holds one of the sectors of another.
 *
 * @param code The owner code
 * @param other The other one
 * @return Whether it does
 */
static bool box_physics_room_shared(
    uint32_t code,
    uint32_t other)
{
    int32_t front = (int32_t)(other % BOX_SECTOR_OWNER_SECOND) - 1;
    int32_t back = (int32_t)(other / BOX_SECTOR_OWNER_SECOND) - 1;

    return box_sector_owner_admits(code, front) ||
        (back >= 0 && box_sector_owner_admits(code, back));
}

/** Get the owner code of an entity.
 *
 * @param world The world
 * @param state The state, with an index
 * @param e The entity
 * @return The code, 0 for an owner that the index does not know
 */
static uint32_t box_physics_room_code(
    const ecs_world_t *world,
    const PhysicsState *state,
    ecs_entity_t e)
{
    return box_sector_owner_code(state->index, box_sector_owner(world, e));
}

bool box_physics_room_leaves(
    const ecs_world_t *world,
    ecs_entity_t root,
    const RigidBody *rb,
    ecs_entity_t shape)
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    bool result = true;
    if (ecs_vec_count(&state->spaces) > 1) {
        uint32_t code = box_physics_room_code(world, state, shape);
        result = rb->kind == RigidBodyStatic ? box_sector_owner_admits(code, 0) :
            box_physics_room_shared(code, box_physics_room_code(world, state, root));
    }

    return result;
}

/** Add a shape to the sectors that hold it and are baked again.
 *
 * @param world The world
 * @param state The state, with an index
 * @param compounds The pieces of each sector, by its slot, NULL for one that is not baked
 * @param e The shape
 */
static void box_physics_room_add(
    const ecs_world_t *world,
    const PhysicsState *state,
    box_physics_compound_t *const *compounds,
    ecs_entity_t e)
{
    uint32_t code = box_physics_room_code(world, state, e);
    int32_t slots[2] = {
        (int32_t)(code % BOX_SECTOR_OWNER_SECOND) - 1, (int32_t)(code / BOX_SECTOR_OWNER_SECOND) - 1
    };
    bool any = (slots[0] > 0 && compounds[slots[0]]) || (slots[1] > 0 && compounds[slots[1]]);
    ecs_entity_t root = !any ? 0 : ecs_has(world, e, RigidBody) ? e :
        box_physics_body_above(world, e);
    const RigidBody *rb = root ? ecs_get(world, root, RigidBody) : NULL;
    bool solid = rb && rb->kind != RigidBodyNone && !box_physics_terrain_is(world, root, rb);
    uint32_t own = solid && rb->kind != RigidBodyStatic ?
        box_physics_room_code(world, state, root) : BOX_SECTOR_OWNER_OUTDOORS;
    for (int32_t i = 0; solid && i < 2; i ++) {
        if (slots[i] > 0 && compounds[slots[i]] && !box_sector_owner_admits(own, slots[i])) {
            b3WorldTransform frame;
            box_physics_space_frame(world, box_physics_space_at(state, slots[i]), false, &frame);
            box_physics_shape_collect(world, e, rb, frame, compounds[slots[i]]);
        }
    }
}

/** Notice the sectors that hold what changed.
 *
 * @param state The state, with an index
 */
static void box_physics_rooms_resolve(
    PhysicsState *state)
{
    box_physics_sector_t *rooms = ecs_vec_first_t(&state->sectors, box_physics_sector_t);
    int32_t count = ecs_vec_count(&state->sectors);
    ecs_map_iter_t it = ecs_map_iter(&state->marks);
    while (ecs_map_next(&it)) {
        uint32_t code = box_sector_owner_code(state->index, ecs_map_key(&it));
        uint32_t front = code % BOX_SECTOR_OWNER_SECOND, back = code / BOX_SECTOR_OWNER_SECOND;
        if (front > 1 && (int32_t)front <= count) {
            rooms[front - 1].stale = true;
        }

        if (back > 1 && (int32_t)back <= count) {
            rooms[back - 1].stale = true;
        }
    }

    ecs_map_clear(&state->marks);
}

/** Give a sector the body that its pieces make.
 *
 * @param world The world
 * @param room The sector
 * @param pieces The pieces
 */
static void box_physics_room_bake(
    ecs_world_t *world,
    box_physics_sector_t *room,
    box_physics_compound_t *pieces)
{
    b3BodyDef body = b3DefaultBodyDef();
    b3ShapeDef shape = b3DefaultShapeDef();
    shape.filter.categoryBits = BOX_PHYSICS_ROOM_BIT;
    box_physics_room_clear(room);
    room->stale = false;
    room->compound = box_physics_compound_bake(pieces);
    if (room->compound) {
        room->body = b3CreateBody(box_physics_space_world(world, room->space), &body);
        b3CreateBakedCompoundShape(room->body, &shape, room->compound);
    }
}

void box_physics_rooms_update(
    ecs_world_t *world)
{
    PhysicsState *state = ecs_singleton_get_mut(world, PhysicsState);
    box_physics_rooms_resolve(state);
    box_physics_sector_t *rooms = ecs_vec_first_t(&state->sectors, box_physics_sector_t);
    const box_sector_t *sectors = ecs_vec_first_t(&state->index->sectors, box_sector_t);
    int32_t count = ecs_vec_count(&state->sectors), baked = 0;
    box_physics_compound_t **compounds = ecs_os_calloc_n(box_physics_compound_t*, count);
    for (int32_t i = 1; i < count; i ++) {
        if (rooms[i].stale && sectors[i].closed) {
            box_physics_room_clear(&rooms[i]);
        } else if (rooms[i].stale && rooms[i].entity) {
            compounds[i] = ecs_os_malloc_t(box_physics_compound_t);
            box_physics_compound_init(compounds[i]);
            baked ++;
        }
    }

    if (baked) {
        ecs_iter_t it = ecs_query_iter(world, state->shapes);
        while (ecs_query_next(&it)) {
            for (int32_t i = 0; i < it.count; i ++) {
                box_physics_room_add(world, state, compounds, it.entities[i]);
            }
        }

        ecs_trace("physics: baked %d sectors", baked);
    }

    for (int32_t i = 1; i < count; i ++) {
        if (compounds[i]) {
            box_physics_room_bake(world, &rooms[i], compounds[i]);
            box_physics_compound_fini(compounds[i]);
            ecs_os_free(compounds[i]);
        }
    }

    ecs_os_free(compounds);
}
