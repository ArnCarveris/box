/**
 * @file portal/actor.c
 * @brief Gives every PortalActor the space it is in as its owner (InSpace), so what it carries
 * is drawn where that space is seen. The space is state: it changes where the actor passes an
 * open portal of its space between two frames (box_portal_index_space_follow), and is looked
 * up from the position only when the actor appears or its space no longer holds it.
 */

#include "portal.h"

/** Where an actor was when its space was last followed */
typedef struct PortalActorAt {
    vec3 at; /**< World position */
} PortalActorAt;

static ECS_COMPONENT_DECLARE(PortalActorAt);

/** An actor followed this frame */
typedef struct box_portal_actor_move_t {
    ecs_entity_t actor;     /**< The actor */
    ecs_entity_t space;     /**< Space it is in now, 0 for the outdoors */
    vec3 at;                /**< Where it is now */
    bool changed;           /**< Its space is not its owner */
    int32_t warp;           /**< Warp it passed, which takes it to its other end, -1 for none */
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

/** Follow an actor from where it was into the space it is in now.
 *
 * @param world The world
 * @param index The index
 * @param e The actor
 * @param moves Receives the actor, its space and its position (box_portal_actor_move_t)
 */
static void box_portal_actor_place(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    ecs_vec_t *moves)
{
    WorldTransform buf;
    const WorldTransform *transform = box_transform_world(world, e, &buf);
    ecs_entity_t scene = ecs_get_target_for(world, e, EcsChildOf, Scene);
    const PortalActorAt *last = ecs_get(world, e, PortalActorAt);
    ecs_entity_t current = ecs_get_target(world, e, InSpace, 0);
    box_portal_actor_move_t *m = NULL;
    int32_t space = 0;

    if (!transform) {
        goto done;
    }

    vec3 at = {
        (float)transform->position[0], (float)transform->position[1],
        (float)transform->position[2]
    };
    box_portal_actor_now(world, e, at);
    int32_t from = box_space_index_of(index->space, current);
    int32_t warp = last && from >= 0
        ? box_portal_index_warp_crossed(index, scene, from, last->at, at)
        : -1;

    space = box_portal_index_space_follow(index, scene, last ? last->at : at, at, from);

    m = ecs_vec_append_t(NULL, moves, box_portal_actor_move_t);
    m->actor = e;
    m->warp = warp;
    m->space = ecs_vec_get_t(&index->space->spaces, box_space_t, space)->entity;
    m->changed = m->space != current;
    glm_vec3_copy(at, m->at);
done:
    return;
}

/** Follow every actor into the space it is in. The pairs and positions change after the actors
 * were iterated, outside of readonly mode, as a pair to a space may be new to the world.
 *
 * @param it The system iterator
 */
static void BoxPortalActorSpaces(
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
            box_portal_warp_body(it->world, index, m->actor, m->warp, m->at);
        }

        ecs_set(it->world, m->actor, PortalActorAt, {{ m->at[0], m->at[1], m->at[2] }});

        if (m->warp >= 0) {
            continue;
        } else if (m->changed && m->space) {
            ecs_add_pair(it->world, m->actor, InSpace, m->space);
        } else if (m->changed) {
            ecs_remove_pair(it->world, m->actor, InSpace, EcsWildcard);
        }
    }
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
        .entity = ecs_entity(world, { .name = "ActorSpaces" }),
        .phase = EcsPostUpdate,
        .query.terms = {
            { .id = PortalActor }
        },
        .run = BoxPortalActorSpaces,
        .immediate = true,
        .ctx = moves,
        .ctx_free = box_portal_actor_moves_free
    });
}
