/**
 * @file render/particle_space.c
 * @brief The space of the particle extract: the space a pool keeps its particles in, and the
 * model and place of a pool that rides a mover.
 */

#include "draw.h"
#include "particles.h"

box_render_particle_space_t box_render_particles_space(
    const ecs_world_t *world,
    ecs_entity_t e,
    const ParticleEmitter *emitter,
    ecs_entity_t *mover)
{
    box_render_particle_space_t result = BOX_RENDER_PARTICLE_WORLD;
    *mover = 0;
    if (emitter->local) {
        result = BOX_RENDER_PARTICLE_EMITTER;
    } else if (emitter->ride) {
        ecs_entity_t m = box_transform_mover_of(world, ecs_get_parent(world, e));
        if (m && ecs_has(world, m, WorldTransform)) {
            *mover = m;
            result = BOX_RENDER_PARTICLE_MOVER;
        }
    }

    return result;
}

void box_render_particles_ride(
    const ecs_world_t *world,
    box_render_particle_space_t space,
    ecs_entity_t mover,
    const WorldTransform *transform,
    box_render_particle_block_t *out)
{
    WorldTransform buf;
    mat4 turn, inverse, emitter, place, model;
    double origin[3];
    out->local = (uint32_t)space;
    if (space != BOX_RENDER_PARTICLE_MOVER) {
        goto done;
    }

    const WorldTransform *m = box_transform_world(world, mover, &buf);
    if (!m) {
        goto done;
    }

    box_transform_mat4(m, m->position, turn);
    box_transform_mat4(transform, m->position, emitter);
    glm_mat4_inv(turn, inverse);
    glm_mat4_mul(inverse, emitter, place);
    ecs_os_memcpy_t(out->place, place, mat4);
    box_render_origin(world, origin);
    box_transform_mat4(m, origin, model);
    ecs_os_memcpy_t(out->model, model, mat4);
done:
    return;
}

bool box_render_particles_respace(
    box_render_particle_space_t *space,
    ecs_entity_t *mover,
    box_render_particle_space_t now,
    ecs_entity_t now_mover)
{
    bool result = *space != now || *mover != now_mover;
    *space = now;
    *mover = now_mover;

    return result;
}

void box_render_particles_carry(
    const ecs_world_t *world,
    box_render_particle_space_t space,
    ecs_entity_t mover,
    const double *origin,
    box_render_particle_block_t *out)
{
    WorldTransform buf;
    const WorldTransform *m = NULL;
    if (space == BOX_RENDER_PARTICLE_MOVER && ecs_is_alive(world, mover)) {
        m = box_transform_world(world, mover, &buf);
    }

    if (m) {
        box_transform_mat4(m, origin, out->model);
    }
}
