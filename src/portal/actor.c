/**
 * @file portal/actor.c
 * @brief Gives every PortalActor the sector it is in as its owner (InSector), so what it carries
 * is drawn where that sector is seen. The sector is state: it changes where the actor passes an
 * open portal of its sector between two frames (box_portal_index_sector_follow), and is looked
 * up from the position only when the actor appears or its sector no longer holds it.
 *
 * Outdoors too it changes only there: a swimmer along the hull of a ship is not in the hold, whose
 * volume may reach past the hull. A sector that appears or loads round an actor takes it in, and so
 * does one that no portal leads to.
 *
 * In a sector a mover carries, as on a ship under way, the actor is followed in the frame of the
 * mover: its place on the mover now and a frame ago are both put where the index has the mover,
 * so the mover's own travel, and the frame the index's pose of it lags, cross no portal.
 */

#include "portal.h"
#include "../spatial/spatial.h"
#include "../controllers/controllers.h"
#include <float.h>
#include <math.h>

/** Units an actor moves in a frame at the most: one that is further away was put there */
#define BOX_PORTAL_ACTOR_STRIDE (2.0f)

/** Distance from the plane of a portal at which an actor already stands in it: its bounds are
 * those of a frame ago */
#define BOX_PORTAL_ACTOR_NEAR (0.1f)

/** Where an actor was when its sector was last followed */
typedef struct PortalActorAt {
    vec3 at;                /**< World position */
    ecs_entity_t mover;     /**< Mover that carried its sector, 0 for none */
    vec3 local;             /**< Its position in the frame of that mover */
    ecs_entity_t held;      /**< Outdoors, the sector whose volume held it, 0 for none */
    ecs_entity_t due;       /**< Outdoors, the sector it enters as soon as that holds it: it passed
                             *   its portal, or waits in it until it is Loaded, 0 for none */
    int32_t builds;         /**< Times the index was built */
} PortalActorAt;

static ECS_COMPONENT_DECLARE(PortalActorAt);

/** An actor followed this frame */
typedef struct box_portal_actor_move_t {
    ecs_entity_t actor;     /**< The actor */
    ecs_entity_t sector;    /**< Sector it is in now, 0 for the outdoors */
    vec3 at;                /**< Where it is now */
    vec3 seen;              /**< The same as the index sees it, whose movers are where they were
                             *   last drawn: from there it passes a warp */
    ecs_entity_t mover;     /**< Mover that carries its sector, 0 for none */
    vec3 local;             /**< Where it is in the frame of that mover */
    bool changed;           /**< Its sector is not its owner */
    int32_t warp;           /**< Warp it passed, which takes it to its other end, -1 for none */
    ecs_entity_t held;      /**< PortalActorAt.held */
    ecs_entity_t due;       /**< PortalActorAt.due */
} box_portal_actor_move_t;

/** Get where an actor is this frame when no parent places it: its Position, which moved since
 * its WorldTransform was made (PreStore). Without this an actor that walks through a warp would
 * be drawn a frame past it.
 *
 * @param world The world
 * @param e The actor
 * @param at Its world position, overwritten when no parent places it
 */
static void box_portal_actor_now(
    const ecs_world_t *world,
    ecs_entity_t e,
    vec3 at)
{
    const Position *position = ecs_get(world, e, Position);
    ecs_entity_t parent = ecs_get_parent(world, e);
    WorldTransform buf;

    if (position && (!parent || !box_transform_world(world, parent, &buf))) {
        at[0] = (float)position->x;
        at[1] = (float)position->y;
        at[2] = (float)position->z;
    }
}

/** Find a mover of the sector index.
 *
 * @param index The sector index
 * @param e The mover, 0 for none
 * @return The mover, NULL when the index has no such mover
 */
static const box_sector_mover_t* box_portal_actor_mover(
    const box_sector_index_t *index,
    ecs_entity_t e)
{
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    const box_sector_mover_t *result = NULL;
    int32_t i;

    for (i = 0; i < ecs_vec_count(&index->movers) && e && !result; i ++) {
        result = movers[i].entity == e ? &movers[i] : NULL;
    }

    return result;
}

/** Get where a point is in the frame of a mover now. The pose is the mover's Position and
 * Rotation when no parent places it, as box_portal_actor_now reads an actor, since its
 * WorldTransform was made a frame ago.
 *
 * @param world The world
 * @param mover The mover
 * @param at The point, in world space
 * @param local Receives the point in the frame of the mover
 */
static void box_portal_actor_local(
    const ecs_world_t *world,
    ecs_entity_t mover,
    const vec3 at,
    vec3 local)
{
    const Position *position = ecs_get(world, mover, Position);
    ecs_entity_t parent = ecs_get_parent(world, mover);
    WorldTransform buf, pose, inverse;
    const WorldTransform *transform = box_transform_world(world, mover, &buf);
    dvec3 out;

    if (position && (!parent || !box_transform_world(world, parent, &pose))) {
        box_transform_local(position, ecs_get(world, mover, Rotation),
            ecs_get(world, mover, Scale), &pose);
    } else if (transform) {
        pose = *transform;
    } else {
        box_transform_local(&(Position){0, 0, 0}, NULL, NULL, &pose);
    }

    box_transform_inverse(&pose, &inverse);
    box_transform_point(&inverse, at, out);
    local[0] = (float)out[0];
    local[1] = (float)out[1];
    local[2] = (float)out[2];
}

/** Get where an actor was as the index sees it now: its place on the mover that carried its
 * sector put where the index has the mover, else its world position.
 *
 * @param index The sector index
 * @param last Where it was
 * @param out Receives the point
 */
static void box_portal_actor_was(
    const box_sector_index_t *index,
    const PortalActorAt *last,
    vec3 out)
{
    const box_sector_mover_t *mover = box_portal_actor_mover(index, last->mover);

    if (mover) {
        glm_mat4_mulv3(ECS_CONST_CAST(vec4*, mover->placed),
            ECS_CONST_CAST(float*, last->local), 1, out);
    } else {
        glm_vec3_copy(ECS_CONST_CAST(float*, last->at), out);
    }
}

/** Keep an actor outdoors that got into the volume of a sector past its walls: it was not in it a
 * frame ago and passed no portal. A camera that flies through walls is in what holds it.
 *
 * @param world The world
 * @param index The index
 * @param last Where the actor was, which was outdoors
 * @param was The same as the index sees it
 * @param seen Where it is, as the index sees it
 * @param sector Index of the sector it would be in
 * @param m The move of the actor, its held and due are written
 * @return Index of the sector it is in, 0 when it stays outdoors
 */
static int32_t box_portal_actor_outdoors(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    const PortalActorAt *last,
    const vec3 was,
    const vec3 seen,
    int32_t sector,
    box_portal_actor_move_t *m)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);
    ecs_entity_t scene = box_view_scene_of(world, m->actor);
    int32_t due = box_sector_index_of(index->sector, last->due);
    int32_t held = box_sector_index_at(index->sector, scene, seen);
    int32_t passed = box_portal_index_sector_walk(index, scene, was, seen, due > 0 ? due : 0);
    const CameraController *camera = ecs_get(world, m->actor, CameraController);
    bool near = glm_vec3_distance(ECS_CONST_CAST(float*, was),
        ECS_CONST_CAST(float*, seen)) < BOX_PORTAL_ACTOR_STRIDE;
    bool appeared = last->builds != index->builds && last->held != sectors[held].entity;

    passed = held > 0 && sectors[held].closed ? held : passed;
    m->held = sectors[held].entity;
    m->due = sectors[passed].entity;

    return sector > 0 && sector != passed && near && !appeared &&
        (!camera || camera->collide) && box_portal_sector_links(index, sector).count > 0
        ? 0 : sector;
}

/** Follow an actor from where it was into the sector it is in now.
 *
 * @param world The world
 * @param index The index
 * @param e The actor
 * @param moves Receives the actor, its sector and its position (box_portal_actor_move_t)
 */
static void box_portal_actor_place(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    ecs_vec_t *moves)
{
    WorldTransform buf;
    const WorldTransform *transform = box_transform_world(world, e, &buf);
    ecs_entity_t scene = box_view_scene_of(world, e);
    const PortalActorAt *last = ecs_get(world, e, PortalActorAt);
    ecs_entity_t current = ecs_get_target(world, e, InSector, 0);
    box_portal_actor_move_t *m = NULL;
    int32_t sector = 0;

    if (!transform) {
        goto done;
    }

    vec3 at = {
        (float)transform->position[0], (float)transform->position[1],
        (float)transform->position[2]
    };
    box_portal_actor_now(world, e, at);
    int32_t from = box_sector_index_of(index->sector, current);
    int32_t slot = from >= 0
        ? ecs_vec_get_t(&index->sector->sectors, box_sector_t, from)->mover
        : -1;
    const box_sector_mover_t *mover = slot >= 0
        ? ecs_vec_get_t(&index->sector->movers, box_sector_mover_t, slot)
        : NULL;
    vec3 local = {0, 0, 0}, seen, was;

    glm_vec3_copy(at, seen);
    if (mover) {
        box_portal_actor_local(world, mover->entity, at, local);
        glm_mat4_mulv3(ECS_CONST_CAST(vec4*, mover->placed), local, 1, seen);
    }

    if (last) {
        box_portal_actor_was(index->sector, last, was);
    } else {
        glm_vec3_copy(seen, was);
    }

    int32_t warp = last && from >= 0
        ? box_portal_index_warp_crossed(index, scene, from, was, seen)
        : -1;

    sector = box_portal_index_sector_follow(index, scene, was, seen, from);

    m = ecs_vec_append_t(NULL, moves, box_portal_actor_move_t);
    m->actor = e;
    m->warp = warp;
    m->mover = mover ? mover->entity : 0;
    glm_vec3_copy(local, m->local);
    m->held = 0;
    m->due = 0;
    if (last && from == 0) {
        sector = box_portal_actor_outdoors(world, index, last, was, seen, sector, m);
    }

    m->sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, sector)->entity;
    m->changed = m->sector != current;
    glm_vec3_copy(at, m->at);
    glm_vec3_copy(seen, m->seen);
done:
    return;
}

/** Take the mover of the sector an actor warped into, and its place on it, as where it is.
 *
 * The warp leads to where the mover was last drawn: the actor goes along to where it is now, and a
 * walker is carried by it from here on, not only once it stood on its floor.
 *
 * @param world The world
 * @param index The index
 * @param m The move, its at where the warp put the actor, written
 */
static void box_portal_actor_landed(
    ecs_world_t *world,
    const box_portal_index_t *index,
    box_portal_actor_move_t *m)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, m->warp);
    const box_portal_portal_t *far = ecs_vec_get_t(&index->portals, box_portal_portal_t,
        p->link);
    int32_t slot = ecs_vec_get_t(&index->sector->sectors, box_sector_t, far->front)->mover;
    const box_sector_mover_t *mover = slot >= 0
        ? ecs_vec_get_t(&index->sector->movers, box_sector_mover_t, slot)
        : NULL;
    FirstPersonController *fp = ecs_id(FirstPersonController)
        ? ecs_get_mut(world, m->actor, FirstPersonController)
        : NULL;
    Position *p_at = ecs_get_mut(world, m->actor, Position);
    Rotation *r = ecs_get_mut(world, m->actor, Rotation);
    ecs_entity_t carrier = mover ? mover->entity : 0;
    mat4 pose;

    m->mover = carrier;
    if (mover && p_at) {
        Position was = *p_at;
        glm_mat4_copy(ECS_CONST_CAST(vec4*, mover->placed), pose);
        box_controller_ride(world, 0, &carrier, (float*)pose, p_at, r);
        m->at[0] += (float)(p_at->x - was.x);
        m->at[1] += (float)(p_at->y - was.y);
        m->at[2] += (float)(p_at->z - was.z);
        ecs_modified(world, m->actor, Position);
        if (r) {
            ecs_modified(world, m->actor, Rotation);
        }
    }

    if (mover) {
        box_portal_actor_local(world, mover->entity, m->at, m->local);
    }

    if (mover && p_at && fp) {
        fp->carrier = carrier;
        ecs_os_memcpy(fp->carrier_pose, pose, ECS_SIZEOF(mat4));
    }
}

/** Follow every actor into the sector it is in. The pairs and positions change after the actors
 * were iterated, outside of readonly mode, as a pair to a sector may be new to the world.
 *
 * @param it The system iterator
 */
static void BoxPortalActorSectors(
    ecs_iter_t *it)
{
    const box_portal_index_t *index = box_portal_index(it->world);
    ecs_vec_t *moves = it->ctx;
    int32_t i;

    ecs_vec_clear(moves);

    while (ecs_query_next(it)) {
        for (i = 0; i < it->count && index; i ++) {
            box_portal_actor_place(it->world, index, it->entities[i], moves);
        }
    }

    for (i = 0; i < ecs_vec_count(moves); i ++) {
        box_portal_actor_move_t *m = ecs_vec_get_t(moves, box_portal_actor_move_t, i);

        if (m->warp >= 0) {
            Position *p = ecs_get_mut(it->world, m->actor, Position);
            if (p) {
                p->x += m->seen[0] - m->at[0];
                p->y += m->seen[1] - m->at[1];
                p->z += m->seen[2] - m->at[2];
            }

            box_portal_warp_body(it->world, index, m->actor, m->warp, m->at);
            box_portal_actor_landed(it->world, index, m);
        }

        ecs_set(it->world, m->actor, PortalActorAt, {
            .at = { m->at[0], m->at[1], m->at[2] },
            .mover = m->mover,
            .local = { m->local[0], m->local[1], m->local[2] },
            .held = m->held,
            .due = m->due,
            .builds = index->builds
        });

        if (m->warp >= 0) {
            continue;
        } else if (m->changed && m->sector) {
            ecs_add_pair(it->world, m->actor, InSector, m->sector);
        } else if (m->changed) {
            ecs_remove_pair(it->world, m->actor, InSector, EcsWildcard);
        }
    }
}

/** Check whether a box stands in the opening of a portal, across its plane.
 *
 * @param p The portal
 * @param min Smallest corner of the box, in world space
 * @param max Largest corner of the box
 * @param margin How far from the plane it may end and still count
 * @param past Receives how far it reaches past the plane along the normal of the portal
 * @return Whether it does
 */
static bool box_portal_actor_in(
    const box_portal_portal_t *p,
    const vec3 min,
    const vec3 max,
    float margin,
    float *past)
{
    float reach = 0;
    vec3 from;
    int32_t k;

    for (k = 0; k < 3; k ++) {
        float half = (max[k] - min[k]) * 0.5f;
        from[k] = min[k] + half - p->center[k];
        reach += fabsf(p->normal[k]) * half;
    }

    float middle = glm_vec3_dot(from, ECS_CONST_CAST(float*, p->normal));
    *past = middle + reach;

    return fabsf(middle) < reach + margin &&
        fabsf(glm_vec3_dot(from, ECS_CONST_CAST(float*, p->right))) < p->width * 0.5f &&
        fabsf(glm_vec3_dot(from, ECS_CONST_CAST(float*, p->up))) < p->height * 0.5f;
}

int32_t box_portal_actor_across(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    int32_t sector)
{
    box_portal_links_t links = box_portal_sector_links(index, sector);
    ecs_entity_t scene = 0;
    int32_t i, result = -1;
    vec3 min, max;
    float past;

    if (!links.count || !box_spatial_bounds(world, e, &scene, min, max)) {
        goto done;
    }

    for (i = 0; i < links.count && result < 0; i ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t,
            *ecs_vec_get_t(&index->links, int32_t, links.first + i));

        if (p->link < 0 && p->open > 0 && p->scene == scene &&
            box_portal_actor_in(p, min, max, BOX_PORTAL_ACTOR_NEAR, &past))
        {
            result = p->front == sector ? p->back : p->front;
        }
    }

done:
    return result;
}

float box_portal_actors_spill(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    vec3 box[2])
{
    ecs_entity_t sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, p->front)->entity;
    ecs_iter_t it = ecs_each(world, PortalActorAt);
    float result = 0;
    int32_t i;

    glm_vec3_fill(box[0], FLT_MAX);
    glm_vec3_fill(box[1], -FLT_MAX);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i], scene = 0;
            vec3 min, max;
            float past;

            if (ecs_get_target(world, e, InSector, 0) != sector ||
                !box_spatial_bounds(world, e, &scene, min, max) || scene != p->scene)
            {
                continue;
            }

            if (box_portal_actor_in(p, min, max, 0, &past)) {
                result = fmaxf(result, past);
                glm_vec3_minv(box[0], min, box[0]);
                glm_vec3_maxv(box[1], max, box[1]);
            }
        }
    }

    return result;
}

/** Free the moves of the actor system.
 *
 * @param ctx The ecs_vec_t of box_portal_actor_move_t
 */
static void box_portal_actor_moves_free(
    void *ctx)
{
    ecs_vec_t *moves = ctx;
    ecs_vec_fini_t(NULL, moves, box_portal_actor_move_t);
    ecs_os_free(moves);
}

void box_portal_actors_import(
    ecs_world_t *world)
{
    ecs_vec_t *moves = ecs_os_calloc_t(ecs_vec_t);

    ecs_vec_init_t(NULL, moves, box_portal_actor_move_t, 0);
    ECS_COMPONENT_DEFINE(world, PortalActorAt);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "ActorSectors" }),
        .phase = EcsPostUpdate,
        .query.terms = {
            { .id = PortalActor }
        },
        .run = BoxPortalActorSectors,
        .immediate = true,
        .ctx = moves,
        .ctx_free = box_portal_actor_moves_free
    });
}
