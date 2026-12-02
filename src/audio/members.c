/**
 * @file audio/members.c
 * @brief The ranges and units of the members of the audio components, on their member
 * entities.
 */

#include "module.h"

/** Get the Flecs unit of a box_audio_unit_t.
 *
 * @param unit A box_audio_unit_t
 * @return The unit entity, 0 for none
 */
static ecs_entity_t box_audio_unit(
    box_audio_unit_t unit)
{
    ecs_entity_t result = 0;
    switch (unit) {
    case BOX_AUDIO_UNIT_SECONDS: result = EcsSeconds; break;
    case BOX_AUDIO_UNIT_MILLISECONDS: result = EcsMilliSeconds; break;
    case BOX_AUDIO_UNIT_HERTZ: result = EcsHertz; break;
    case BOX_AUDIO_UNIT_DECIBELS: result = EcsDeciBel; break;
    case BOX_AUDIO_UNIT_METERS: result = EcsMeters; break;
    case BOX_AUDIO_UNIT_DEGREES: result = EcsDegrees; break;
    case BOX_AUDIO_UNIT_NONE: break;
    }

    return result;
}

/** Check whether a type is a number a range applies to.
 *
 * @param world The world
 * @param type The type
 * @return Whether it is an integer or a float primitive
 */
static bool box_audio_member_is_number(
    const ecs_world_t *world,
    ecs_entity_t type)
{
    const EcsPrimitive *p = ecs_get(world, type, EcsPrimitive);
    bool result = false;
    if (p) {
        switch (p->kind) {
        case EcsU8: case EcsU16: case EcsU32: case EcsU64:
        case EcsI8: case EcsI16: case EcsI32: case EcsI64:
        case EcsF32: case EcsF64:
            result = true;
            break;
        default:
            break;
        }
    }

    return result;
}

void box_audio_member_set(
    ecs_world_t *world,
    ecs_entity_t member,
    float min,
    float max,
    box_audio_unit_t unit)
{
    const EcsMember *m = member ? ecs_get(world, member, EcsMember) : NULL;
    EcsMember with_unit;
    if (!m || !box_audio_member_is_number(world, m->type)) {
        goto done;
    }

    with_unit = *m;
    if (min != max) {
        ecs_set(world, member, EcsMemberRanges, { .value = { min, max } });
    }

    if (unit != BOX_AUDIO_UNIT_NONE) {
        with_unit.unit = box_audio_unit(unit);
        ecs_set_ptr(world, member, EcsMember, &with_unit);
    }

done:
    return;
}

ecs_entity_t box_audio_member_at(
    const ecs_world_t *world,
    ecs_entity_t type,
    int32_t offset)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
    ecs_entity_t result = 0;
    for (i = 0; i < count && !result; i ++) {
        const ecs_member_t *m = &members[i];
        const EcsComponent *c = ecs_get(world, m->type, EcsComponent);
        int32_t size = c ? c->size : 0, n = m->count > 0 ? m->count : 1;
        if (size <= 0 || offset < m->offset || offset >= m->offset + size * n) {
            continue;
        }

        if (ecs_has(world, m->type, EcsStruct)) {
            result = box_audio_member_at(world, m->type, (offset - m->offset) % size);
        } else if ((offset - m->offset) % size == 0) {
            result = m->member;
        }

        break;
    }

    return result;
}

void box_audio_members_set(
    ecs_world_t *world,
    ecs_entity_t type,
    const box_audio_member_t *members,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        const box_audio_member_t *m = &members[i];
        ecs_entity_t member = ecs_lookup_child(world, type, m->name);
        ecs_assert(member != 0, ECS_INVALID_PARAMETER, m->name);
        box_audio_member_set(world, member, m->min, m->max, (box_audio_unit_t)m->unit);
    }
}
