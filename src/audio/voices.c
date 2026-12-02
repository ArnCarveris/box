/**
 * @file audio/voices.c
 * @brief The voice table of box.audio.
 */

#include "voices.h"

/** Count the flags of a record in or out of the counts of the table.
 *
 * @param v The table
 * @param flags The box_audio_voice_flag_t bits
 * @param delta 1 to count them in, -1 to count them out
 */
static void box_audio_voices_tally(
    box_audio_voices_t *v,
    uint8_t flags,
    int32_t delta)
{
    int32_t i;
    for (i = 0; i < BOX_AUDIO_VOICE_FLAGS; i ++) {
        if (flags & (1u << i)) {
            v->counts[i] += delta;
        }
    }
}

void box_audio_voices_init(
    box_audio_voices_t *v)
{
    ecs_vec_init_t(NULL, &v->records, box_audio_voice_t, 0);
    ecs_map_init(&v->index, NULL);
    ecs_os_memset_n(v->counts, 0, int32_t, BOX_AUDIO_VOICE_FLAGS);
}

void box_audio_voices_fini(
    box_audio_voices_t *v)
{
    ecs_vec_fini_t(NULL, &v->records, box_audio_voice_t);
    ecs_map_fini(&v->index);
}

void box_audio_voices_clear(
    box_audio_voices_t *v)
{
    ecs_vec_clear(&v->records);
    ecs_map_clear(&v->index);
    ecs_os_memset_n(v->counts, 0, int32_t, BOX_AUDIO_VOICE_FLAGS);
}

box_audio_voice_t* box_audio_voices_get(
    box_audio_voices_t *v,
    uint32_t handle)
{
    ecs_map_val_t *i = ecs_map_get(&v->index, handle);

    return i ? ecs_vec_get_t(&v->records, box_audio_voice_t, (int32_t)i[0]) : NULL;
}

box_audio_voice_t* box_audio_voices_add(
    box_audio_voices_t *v,
    uint32_t handle,
    box_audio_voice_kind_t kind,
    uint8_t flags)
{
    box_audio_voice_t *result = box_audio_voices_get(v, handle);
    if (!result) {
        ecs_map_insert(&v->index, handle, (ecs_map_val_t)ecs_vec_count(&v->records));
        result = ecs_vec_append_t(NULL, &v->records, box_audio_voice_t);
        *result = (box_audio_voice_t){ .handle = handle, .kind = (uint8_t)kind };
    }

    box_audio_voices_tally(v, flags & (uint8_t)~result->flags, 1);
    result->flags |= flags;

    return result;
}

void box_audio_voices_unset_at(
    box_audio_voices_t *v,
    int32_t index,
    uint8_t flags)
{
    box_audio_voice_t *records = ecs_vec_first(&v->records);
    int32_t last = ecs_vec_count(&v->records) - 1;
    box_audio_voices_tally(v, flags & records[index].flags, -1);
    records[index].flags &= (uint8_t)~flags;
    if (!records[index].flags) {
        ecs_map_remove(&v->index, records[index].handle);
        if (index != last) {
            records[index] = records[last];
            ecs_map_ensure(&v->index, records[index].handle)[0] = (ecs_map_val_t)index;
        }

        ecs_vec_remove_last(&v->records);
    }
}

void box_audio_voices_unset(
    box_audio_voices_t *v,
    uint32_t handle,
    uint8_t flags)
{
    ecs_map_val_t *i = ecs_map_get(&v->index, handle);
    if (i) {
        box_audio_voices_unset_at(v, (int32_t)i[0], flags);
    }
}

int32_t box_audio_voices_count(
    const box_audio_voices_t *v,
    box_audio_voice_flag_t flag)
{
    int32_t i = 0;
    while (i < BOX_AUDIO_VOICE_FLAGS - 1 && !((uint32_t)flag & (1u << i))) {
        i ++;
    }

    return v->counts[i];
}
