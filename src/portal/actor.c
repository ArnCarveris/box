/**
 * @file portal/actor.c
 * @brief Gives every PortalActor the space that holds its position as its owner (InSpace), so
 * what it carries is drawn where that space is seen. The pair changes only when the actor
 * enters another space, which it does through a portal.
 */

#include "portal.h"

/** An actor whose space changed this frame */
typedef struct box_portal_actor_move_t {
    ecs_entity_t actor;     /**< The actor */
    ecs_entity_t space;     /**< Space that holds it now, 0 for the outdoors */
} box_portal_actor_move_t;

/** Find the space that holds an actor and keep it when it is not the owner of the actor.
 *
 * @param world The world
 * @param index The index
 * @param e The actor
 * @param moves Receives the actor and its space when they changed (box_portal_actor_move_t)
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
    ecs_entity_t current = ecs_get_target(world, e, InSpace, 0);
    ecs_entity_t space = 0;

    if (!transform) {
        goto done;
    }

    vec3 at = {
        (float)transform->position[0], (float)transform->position[1],
        (float)transform->position[2]
    };
    space = ecs_vec_get_t(&index->spaces, box_portal_space_t,
        box_portal_index_space_at(index, scene, at))->entity;

    if (space != current) {
        *ecs_vec_append_t(NULL, moves, box_portal_actor_move_t) =
            (box_portal_actor_move_t){ .actor = e, .space = space };
    }
done:
    return;
}

/** Follow every actor into the space that holds it. The pairs change after the actors were
 * iterated, outside of readonly mode, as a pair to a space may be new to the world.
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
        const box_portal_actor_move_t *m = ecs_vec_get_t(moves, box_portal_actor_move_t, i);

        if (m->space) {
            ecs_add_pair(it->world, m->actor, InSpace, m->space);
        } else {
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
