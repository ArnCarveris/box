/**
 * @file physics/space.c
 * @brief Keeps the Box3D worlds and which of them each sector is in (space.h).
 */

#include "room.h"
#include "../portal/portal.h"

/** Distance by which two sectors must reach into each other to overlap: rooms share walls */
#define BOX_PHYSICS_SECTOR_OVERLAP (0.01f)

/** Change of gravity that wakes the bodies of a space: a lean of 2 degrees */
#define BOX_PHYSICS_LEAN_WAKE (0.35f)

/** Least acceleration of a mover that is a hit: loose things do not feel its engine */
#define BOX_PHYSICS_HIT (2.0f)

/** Greatest acceleration bodies feel of their mover: a harder hit lasts longer instead */
#define BOX_PHYSICS_JOLT (30.0f)

/** Greatest change of velocity they feel of one hit */
#define BOX_PHYSICS_JOLT_SPEED (8.0f)

/** Get a space.
 *
 * @param state The state
 * @param space Its index
 * @return The space
 */
static box_physics_space_t* box_physics_space(
    const PhysicsState *state,
    int32_t space)
{
    return ecs_vec_get_t(&state->spaces, box_physics_space_t, space);
}

void box_physics_spaces_init(
    PhysicsState *state)
{
    ecs_vec_init_t(NULL, &state->spaces, box_physics_space_t, 1);
    ecs_vec_init_t(NULL, &state->sectors, box_physics_sector_t, 0);
    *ecs_vec_append_t(NULL, &state->spaces, box_physics_space_t) = (box_physics_space_t){0};
    ecs_map_init(&state->marks, NULL);
}

void box_physics_spaces_fini(
    PhysicsState *state)
{
    for (int32_t i = 0; i < ecs_vec_count(&state->sectors); i ++) {
        box_physics_room_clear(ecs_vec_get_t(&state->sectors, box_physics_sector_t, i));
    }

    for (int32_t i = 0; i < ecs_vec_count(&state->spaces); i ++) {
        b3WorldId id = box_physics_space(state, i)->world;
        if (b3World_IsValid(id)) {
            b3DestroyWorld(id);
        }
    }

    ecs_vec_fini_t(NULL, &state->spaces, box_physics_space_t);
    ecs_vec_fini_t(NULL, &state->sectors, box_physics_sector_t);
    ecs_map_fini(&state->marks);
}

/** Test whether two sectors of the same mover overlap.
 *
 * @param index The sector index
 * @param a Slot of a sector
 * @param b Slot of another
 * @return Whether a box of one reaches into a box of the other
 */
static bool box_physics_sectors_overlap(
    const box_sector_index_t *index,
    int32_t a,
    int32_t b)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->rest_sectors, box_sector_t);
    const box_sector_box_t *boxes = ecs_vec_first_t(&index->rest_boxes, box_sector_box_t);
    bool result = false;
    for (int32_t i = 0; i < sectors[a].box_count && !result; i ++) {
        const box_sector_box_t *p = &boxes[sectors[a].box_first + i];
        for (int32_t k = 0; k < sectors[b].box_count && !result; k ++) {
            const box_sector_box_t *q = &boxes[sectors[b].box_first + k];
            result = true;
            for (int32_t c = 0; c < 3; c ++) {
                result = result && p->min[c] + BOX_PHYSICS_SECTOR_OVERLAP < q->max[c] &&
                    q->min[c] + BOX_PHYSICS_SECTOR_OVERLAP < p->max[c];
            }
        }
    }

    return result;
}

/** Test whether a sector can be in a space with the sectors that are placed there already.
 *
 * @param state The state
 * @param index The sector index
 * @param placed Which slots are placed
 * @param slot Slot of the sector
 * @param mover Mover that carries it, 0 for none
 * @param space The space
 * @return Whether it can
 */
static bool box_physics_space_fits(
    const PhysicsState *state,
    const box_sector_index_t *index,
    const bool *placed,
    int32_t slot,
    ecs_entity_t mover,
    int32_t space)
{
    const box_physics_sector_t *sectors = ecs_vec_first_t(&state->sectors, box_physics_sector_t);
    bool fits = true, empty = true;
    for (int32_t i = 1; i < ecs_vec_count(&state->sectors) && fits; i ++) {
        if (placed[i] && sectors[i].space == space) {
            empty = false;
            fits = !box_physics_sectors_overlap(index, slot, i);
        }
    }

    return empty || (fits && box_physics_space(state, space)->mover == mover);
}

/** Find a space for a sector.
 *
 * @param state The state, which gets a space when none fits
 * @param index The sector index
 * @param placed Which slots are placed
 * @param slot Slot of the sector
 * @param mover Mover that carries it, 0 for none
 * @return The space
 */
static int32_t box_physics_space_find(
    PhysicsState *state,
    const box_sector_index_t *index,
    const bool *placed,
    int32_t slot,
    ecs_entity_t mover)
{
    int32_t count = ecs_vec_count(&state->spaces), result = BOX_PHYSICS_OUTDOORS;
    for (int32_t i = 1; i < count && !result; i ++) {
        result = box_physics_space_fits(state, index, placed, slot, mover, i) ? i : 0;
    }

    if (!result && count < BOX_PHYSICS_SPACES) {
        *ecs_vec_append_t(NULL, &state->spaces, box_physics_space_t) = (box_physics_space_t){0};
        result = count;
    } else if (!result) {
        ecs_err("physics: more than %d groups of overlapping sectors, one collides with the "
            "outdoors", BOX_PHYSICS_SPACES);
    }

    return result;
}

/** Notice the sectors that hold other owners than before, such as an opening that is gone.
 *
 * @param state The state, with a space for each sector of the index
 */
static void box_physics_sectors_compare(
    PhysicsState *state)
{
    int32_t count = ecs_vec_count(&state->sectors);
    box_physics_sector_t *sectors = ecs_vec_first_t(&state->sectors, box_physics_sector_t);
    uint64_t *sums = ecs_os_calloc_n(uint64_t, count);
    ecs_map_iter_t it = ecs_map_iter(&state->index->owners);
    while (ecs_map_next(&it)) {
        uint32_t code = (uint32_t)ecs_map_value(&it);
        int32_t front = (int32_t)(code % BOX_SECTOR_OWNER_SECOND) - 1;
        int32_t back = (int32_t)(code / BOX_SECTOR_OWNER_SECOND) - 1;
        if (front >= 0 && front < count) {
            sums[front] += ecs_map_key(&it) * code;
        }

        if (back >= 0 && back < count) {
            sums[back] += ecs_map_key(&it) * code;
        }
    }

    for (int32_t i = 1; i < count; i ++) {
        sectors[i].stale |= sectors[i].owners != sums[i];
        sectors[i].owners = sums[i];
    }

    ecs_os_free(sums);
}

/** Give the sectors of the index their spaces, first those that keep the one they have.
 *
 * @param state The state
 * @param index The sector index
 */
static void box_physics_spaces_assign(
    PhysicsState *state,
    const box_sector_index_t *index)
{
    const box_sector_t *rest = ecs_vec_first_t(&index->rest_sectors, box_sector_t);
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    int32_t count = ecs_vec_count(&index->rest_sectors), known = ecs_vec_count(&state->sectors);
    bool *placed = ecs_os_calloc_n(bool, count);
    ecs_vec_set_count_t(NULL, &state->sectors, box_physics_sector_t, count);
    box_physics_sector_t *sectors = ecs_vec_first_t(&state->sectors, box_physics_sector_t);
    for (int32_t i = known; i < count; i ++) {
        sectors[i] = (box_physics_sector_t){0};
    }

    for (int32_t pass = 0; pass < 2; pass ++) {
        for (int32_t i = 1; i < count; i ++) {
            ecs_entity_t mover = rest[i].mover >= 0 ? movers[rest[i].mover].entity : 0;
            int32_t space = sectors[i].entity == rest[i].entity ? sectors[i].space : 0;
            bool keeps = space && box_physics_space(state, space)->mover == mover &&
                box_physics_space_fits(state, index, placed, i, mover, space);
            if (rest[i].entity && !placed[i] && (keeps || pass)) {
                space = keeps ? space :
                    box_physics_space_find(state, index, placed, i, mover);
                box_physics_space(state, space)->mover = space ? mover : 0;
                sectors[i].stale |= !keeps;
                sectors[i].entity = rest[i].entity;
                sectors[i].space = space;
                placed[i] = true;
            } else if (!rest[i].entity) {
                box_physics_room_clear(&sectors[i]);
                sectors[i] = (box_physics_sector_t){0};
            }
        }
    }

    ecs_os_free(placed);
}

void BoxPhysicsSpaces(
    ecs_iter_t *it)
{
    PhysicsState *state = ecs_singleton_get_mut(it->world, PhysicsState);
    const box_portal_index_t *portals = box_portal_index(it->world);
    state->index = portals ? portals->sector : box_sector_index(it->world);
    if (state->index && state->builds != state->index->builds) {
        state->builds = state->index->builds;
        box_physics_spaces_assign(state, state->index);
        box_physics_sectors_compare(state);
    }

    if (state->used && ecs_vec_count(&state->sectors) > 1) {
        box_physics_rooms_update(it->world);
    }
}

int32_t box_physics_space_at(
    const PhysicsState *state,
    int32_t sector)
{
    return sector > 0 && sector < ecs_vec_count(&state->sectors) ?
        ecs_vec_get_t(&state->sectors, box_physics_sector_t, sector)->space :
        BOX_PHYSICS_OUTDOORS;
}

/** Get the body whose space a jointed body shares: the topmost it is joined to.
 *
 * @param world The world
 * @param e The entity
 * @return The body, e itself when it is not joined to another
 */
static ecs_entity_t box_physics_space_root(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t above = e;
    while (above && (ecs_has(world, above, Wheel) || ecs_has(world, above, Hinge) ||
        ecs_has(world, above, BallJoint)))
    {
        above = box_physics_body_above(world, above);
        e = above ? above : e;
    }

    return e;
}

void box_physics_spaces_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t out[2])
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    out[0] = BOX_PHYSICS_OUTDOORS;
    out[1] = -1;
    if (ecs_vec_count(&state->spaces) > 1) {
        ecs_entity_t owner = box_sector_owner(world, box_physics_space_root(world, e));
        uint32_t code = box_sector_owner_code(state->index, owner);
        int32_t front = (int32_t)(code % BOX_SECTOR_OWNER_SECOND) - 1;
        int32_t back = (int32_t)(code / BOX_SECTOR_OWNER_SECOND) - 1;
        out[0] = box_physics_space_at(state, front);
        out[1] = back >= 0 ? box_physics_space_at(state, back) : -1;
        out[1] = out[1] == out[0] ? -1 : out[1];
    }
}

b3WorldId box_physics_space_world(
    ecs_world_t *world,
    int32_t space)
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    box_physics_space_t *s = box_physics_space(state, space);
    if (!b3World_IsValid(s->world)) {
        const float *g = ecs_singleton_get(world, PhysicsWorld)->gravity;
        b3WorldDef def = b3DefaultWorldDef();
        def.workerCount = 1;
        def.gravity = (b3Vec3){ g[0], g[1], g[2] };
        s->world = b3CreateWorld(&def);
    }

    return s->world;
}

/** Set the gravity of a space.
 *
 * @param s The space
 * @param gravity The gravity in the frame of the space
 * @param change Change since the bodies were last woken that wakes them. Toggling sleep does.
 */
static void box_physics_space_pull(
    box_physics_space_t *s,
    b3Vec3 gravity,
    float change)
{
    b3World_SetGravity(s->world, gravity);
    if (b3Distance(gravity, s->felt) >= change) {
        b3World_EnableSleeping(s->world, false);
        b3World_EnableSleeping(s->world, true);
        s->felt = gravity;
    }
}

/** Get the body of the mover of a space, whose changes of velocity its bodies feel.
 *
 * @param world The world
 * @param s The space
 * @return The body, NULL unless it is a dynamic one outdoors
 */
static const PhysicsBody* box_physics_space_carrier(
    const ecs_world_t *world,
    const box_physics_space_t *s)
{
    const PhysicsBody *body = s->mover && ecs_is_alive(world, s->mover) ?
        ecs_get(world, s->mover, PhysicsBody) : NULL;
    bool feels = body && body->spaces[0] == BOX_PHYSICS_OUTDOORS && b3Body_IsValid(body->id) &&
        b3Body_GetType(body->id) == b3_dynamicBody;

    return feels ? body : NULL;
}

void box_physics_spaces_prepare(
    ecs_world_t *world)
{
    PhysicsState *state = ecs_singleton_get_mut(world, PhysicsState);
    const float *g = ecs_singleton_get(world, PhysicsWorld)->gravity;
    bool other = memcmp(g, state->gravity, sizeof(vec3)) != 0;
    for (int32_t i = 0; i < ecs_vec_count(&state->spaces); i ++) {
        box_physics_space_t *s = box_physics_space(state, i);
        const PhysicsBody *carrier = box_physics_space_carrier(world, s);
        if (other && b3World_IsValid(s->world)) {
            box_physics_space_pull(s, (b3Vec3){ g[0], g[1], g[2] }, 0);
        }

        if (carrier && (carrier->moved || s->carrier != s->mover)) {
            s->speed = b3Body_GetLinearVelocity(carrier->id);
            s->jolt = b3Vec3_zero;
        }

        s->carrier = carrier ? s->mover : 0;
    }

    ecs_os_memcpy(state->gravity, g, sizeof(vec3));
}

void box_physics_space_lean(
    ecs_world_t *world,
    int32_t space,
    float dt)
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    box_physics_space_t *s = box_physics_space(state, space);
    const PhysicsBody *carrier = box_physics_space_carrier(world, s);
    b3Vec3 gravity = { state->gravity[0], state->gravity[1], state->gravity[2] };
    b3WorldTransform frame;
    if (box_physics_space_frame(world, space, true, &frame)) {
        if (carrier) {
            b3Vec3 speed = b3Body_GetLinearVelocity(carrier->id);
            b3Vec3 change = b3Sub(s->speed, speed);
            bool hit = b3Length(change) > BOX_PHYSICS_HIT * dt;
            b3Vec3 jolt = hit ? b3Add(s->jolt, change) : s->jolt;
            float size = b3Length(jolt);
            float feels = fminf(size, BOX_PHYSICS_JOLT_SPEED);
            float now = fminf(feels, BOX_PHYSICS_JOLT * dt);
            b3Vec3 way = size > 0 ? b3MulSV(1 / size, jolt) : b3Vec3_zero;
            s->speed = speed;
            s->jolt = b3MulSV(feels - now, way);
            gravity = b3MulAdd(gravity, now / dt, way);
        }

        box_physics_space_pull(s, b3InvRotateVector(frame.q, gravity), BOX_PHYSICS_LEAN_WAKE);
    }
}

b3WorldId box_physics_world_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    int32_t spaces[2];
    box_physics_spaces_of(world, e, spaces);

    return box_physics_space(ecs_singleton_get(world, PhysicsState), spaces[0])->world;
}

bool box_physics_space_frame(
    const ecs_world_t *world,
    int32_t space,
    bool stepped,
    b3WorldTransform *out)
{
    ecs_entity_t mover = box_physics_space(ecs_singleton_get(world, PhysicsState), space)->mover;
    WorldTransform buf, frame;
    const WorldTransform *t = mover && ecs_is_alive(world, mover) ?
        box_transform_world(world, mover, &buf) : NULL;
    *out = b3WorldTransform_identity;
    if (t) {
        versor q;
        frame = *t;
        if (stepped) {
            box_physics_carry(world, mover, true, &frame);
        }

        for (int32_t i = 0; i < 3; i ++) {
            glm_vec3_normalize(frame.basis[i]);
        }

        glm_mat3_quat(frame.basis, q);
        glm_quat_normalize(q);
        out->p = (b3Pos){ frame.position[0], frame.position[1], frame.position[2] };
        out->q = (b3Quat){ { q[0], q[1], q[2] }, q[3] };
    }

    return t != NULL;
}

box_physics_motion_t box_physics_space_motion(
    const ecs_world_t *world,
    b3BodyId body,
    int32_t space,
    bool enter,
    box_physics_motion_t motion)
{
    ecs_entity_t mover = box_physics_space(ecs_singleton_get(world, PhysicsState), space)->mover;
    const PhysicsBody *carrier = mover && ecs_is_alive(world, mover) ?
        ecs_get(world, mover, PhysicsBody) : NULL;
    b3WorldTransform frame;
    if (box_physics_space_frame(world, space, false, &frame)) {
        box_physics_motion_t own = {0};
        if (carrier && b3Body_IsValid(carrier->id)) {
            b3Pos at = box_physics_pose_world(world, space, false, b3Body_GetTransform(body)).p;
            own.linear = b3Body_GetWorldPointVelocity(carrier->id, at);
            own.angular = b3Body_GetAngularVelocity(carrier->id);
        }

        if (enter) {
            motion.linear = b3InvRotateVector(frame.q, b3Sub(motion.linear, own.linear));
            motion.angular = b3InvRotateVector(frame.q, b3Sub(motion.angular, own.angular));
        } else {
            motion.linear = b3Add(b3RotateVector(frame.q, motion.linear), own.linear);
            motion.angular = b3Add(b3RotateVector(frame.q, motion.angular), own.angular);
        }
    }

    return motion;
}
