/**
 * @file audio/sectors.c
 * @brief How the listener hears what is in another sector: along the shortest way through the
 * portals, from the opening of its own sector that way starts at, muffled by the covers on it.
 *
 * Without a way it does not hear a sector that shares its position with one of its place, nor an
 * apart one (box_portal_place). A room beside it that no portal leads to is heard as without
 * sectors.
 */

#include "module.h"
#include <math.h>

/** Gain left of what is heard through a cover that is shut */
#define BOX_AUDIO_SHUT_GAIN (0.5f)

/** Cutoff in Hz of what is heard through a cover that is shut */
#define BOX_AUDIO_SHUT_CUTOFF (2200.0f)

void box_audio_sectors_init(
    box_audio_sectors_t *s)
{
    ecs_vec_init_t(NULL, &s->paths.steps, box_portal_step_t, 0);
    ecs_vec_init_t(NULL, &s->last, box_portal_step_t, 0);
    ecs_vec_init_t(NULL, &s->place, bool, 0);
}

void box_audio_sectors_fini(
    box_audio_sectors_t *s)
{
    ecs_vec_fini_t(NULL, &s->paths.steps, box_portal_step_t);
    ecs_vec_fini_t(NULL, &s->last, box_portal_step_t);
    ecs_vec_fini_t(NULL, &s->place, bool);
}

bool box_audio_sectors_update(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    box_audio_sectors_t *s = &state->sectors;
    ecs_entity_t e = state->listener.entity;
    ecs_entity_t scene = e ? box_view_scene_of(world, e) : 0;
    const box_portal_index_t *index = e ? box_portal_index(world) : NULL;
    const double *position = state->listener.t.position;
    vec3 from = { (float)position[0], (float)position[1], (float)position[2] };
    int32_t sector, count;
    bool result = false;

    if (index && !box_sector_index_has(index->sector, scene)) {
        index = NULL;
    }

    result = (index != NULL) != (s->index != NULL);
    s->index = index;

    if (!index) {
        goto done;
    }

    sector = box_portal_sector_standing(world, index, scene, e, from);
    result |= sector != s->paths.sector || scene != s->paths.scene || index->builds != s->builds;
    s->builds = index->builds;

    ecs_vec_t last = s->last;
    s->last = s->paths.steps;
    s->paths.steps = last;
    box_portal_paths_find(index, scene, sector, from, &s->paths);

    count = ecs_vec_count(&s->paths.steps);
    result |= count != ecs_vec_count(&s->last) ||
        ecs_os_memcmp(ecs_vec_first(&s->paths.steps), ecs_vec_first(&s->last),
            count * ECS_SIZEOF(box_portal_step_t)) != 0;

    if (result) {
        count = ecs_vec_count(&index->sector->sectors);
        ecs_vec_set_count_t(NULL, &s->place, bool, count);
        box_portal_place(index, scene, sector, ecs_vec_first_t(&s->place, bool));
    }

done:
    return result;
}

int32_t box_audio_sectors_of(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t e,
    const dvec3 position)
{
    const box_audio_sectors_t *s = &state->sectors;
    const box_portal_index_t *index = s->index;
    vec3 at = { (float)position[0], (float)position[1], (float)position[2] };
    int32_t result = -1;
    bool alive = e && ecs_is_alive(world, e);

    if (!index || (alive && box_view_scene_of(world, e) != s->paths.scene)) {
        goto done;
    }

    if (alive && box_sector_entity_admits(world, index->sector, e, s->paths.sector)) {
        result = s->paths.sector;
    } else if (alive) {
        result = box_portal_sector_owned(world, index, e, at);
        result = result < 0 ? box_sector_carried(world, index->sector, e) : result;
    }

    if (result < 0) {
        const box_sector_t *in = ecs_vec_get_t(&index->sector->sectors, box_sector_t,
            s->paths.sector);
        result = box_sector_index_kept(index->sector, s->paths.scene, at,
            alive && in->apart ? 0 : s->paths.sector);
    }

done:
    return result;
}

float box_audio_sectors_place(
    const box_audio_module_t *state,
    const AudioSpatial *spatial,
    int32_t sector,
    const dvec3 position,
    float *pan,
    float *cutoff)
{
    const box_audio_sectors_t *s = &state->sectors;
    const WorldTransform *listener = &state->listener.t;
    vec3 to = { (float)position[0], (float)position[1], (float)position[2] };
    dvec3 at = { position[0], position[1], position[2] };
    box_portal_heard_t path = { .open = 1.0f };
    bool other = s->index && sector >= 0 && sector < ecs_vec_count(&s->place) &&
        sector != s->paths.sector;
    bool led = other && box_portal_paths_to(s->index, &s->paths, sector, to, &path);
    float result = 0, length;
    int32_t k;

    *pan = 0;
    *cutoff = 0;

    if (other && !led && !*ecs_vec_get_t(&s->place, bool, sector)) {
        goto done;
    }

    if (led) {
        length = glm_vec3_distance(ECS_CONST_CAST(float*, s->paths.from), path.at);
        for (k = 0; k < 3; k ++) {
            float toward = length > 1e-4f ? (path.at[k] - s->paths.from[k]) / length : 0.0f;
            at[k] = listener->position[k] + (double)(toward * path.distance);
        }
    }

    result = box_audio_spatial_place(spatial, listener, at, pan, cutoff);

    if (led && path.open < 1.0f) {
        float shut = 1.0f - glm_max(path.open, 0.0f);
        float muffled = BOX_AUDIO_SPATIAL_OPEN *
            powf(BOX_AUDIO_SHUT_CUTOFF / BOX_AUDIO_SPATIAL_OPEN, shut);

        result *= 1.0f - shut * (1.0f - BOX_AUDIO_SHUT_GAIN);
        *cutoff = *cutoff > 0 ? glm_min(*cutoff, muffled) : muffled;
    }

done:
    return result;
}
