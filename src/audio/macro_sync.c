/**
 * @file audio/macro_sync.c
 * @brief The AudioMacro entities and their AudioMacroMap children: the macro and map slots of
 * the core, the MACRO commands of the values of the components and the MACRO_MAP commands of
 * the maps, whose targets resolve as the ones of automation clips and modulators.
 *
 * The core shapes the value of a macro into the parameters of its maps, so an automation lane
 * of the value (MACRO commands at their frames) and its modulators move them sample accurately,
 * and the module never writes the components of the targets.
 *
 * The module sends the value of a macro at once when its component changes, and a map when
 * what it sends changes.
 */

#include "module.h"
#include <string.h>

int32_t box_audio_macro_slot(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const AudioMacroState *ms = e && ecs_is_alive(world, e) ?
        ecs_get(world, e, AudioMacroState) : NULL;

    return ms && ms->hold.slot && ms->hold.status == BOX_AUDIO_SLOT_RUNS ?
        ms->hold.slot - 1 : -1;
}

/** Get the value of a macro the core gets, 0..1.
 *
 * @param value The value of the component
 * @return The clamped value, 0 for NaN
 */
static float box_audio_macro_value(
    float value)
{
    return value >= 0 ? (value <= 1 ? value : 1.0f) : 0.0f;
}

/** Forget what the value of a macro slot the sweep frees got.
 *
 * @param world The world
 * @param ctx The state
 * @param slot The slot
 * @param hold What its macro holds of it, unused
 */
static void box_audio_macro_release(
    ecs_world_t *world,
    void *ctx,
    int32_t slot,
    box_audio_slot_hold_t *hold)
{
    box_audio_module_t *state = ctx;
    (void)world;
    (void)hold;
    state->macros.slots[slot].sent = false;
}

/** Give every macro a slot, send the values that changed and free the slots of the macros
 * that are gone or disabled.
 *
 * @param world The world
 * @param state The state
 */
static void box_audio_macros_values(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    box_audio_macros_t *macros = &state->macros;
    ecs_iter_t it = ecs_query_iter(world, macros->query);
    uint32_t frame = box_audio_slots_begin(&macros->pool);
    int32_t i, slot;
    char *path;
    while (ecs_query_next(&it)) {
        const AudioMacro *m = ecs_field(&it, AudioMacro, 0);
        AudioMacroState *ms = ecs_field(&it, AudioMacroState, 1);
        bool disabled = ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            box_audio_macro_sent_t *sent;
            float value;
            ms[i].hold.frame = frame;
            if (ms[i].maps <= BOX_AUDIO_MACRO_MAPS) {
                ms[i].maps_logged = false;
            }

            ms[i].maps = 0;
            if (disabled) {
                ms[i].hold.status = BOX_AUDIO_SLOT_DISABLED;
                continue;
            }

            slot = box_audio_slots_acquire(&macros->pool, e, &ms[i].hold, NULL, NULL);
            if (slot < 0) {
                ms[i].hold.status = BOX_AUDIO_SLOT_FULL;
                if (!ms[i].hold.logged) {
                    path = ecs_get_path(world, e);
                    ecs_err("box.audio: more than %d macros, '%s' does nothing",
                        BOX_AUDIO_MACROS, path);
                    ecs_os_free(path);
                    ms[i].hold.logged = true;
                    macros->stats.errors ++;
                }

                continue;
            }

            ms[i].hold.status = BOX_AUDIO_SLOT_RUNS;
            ms[i].hold.logged = false;
            sent = &macros->slots[slot];
            value = box_audio_macro_value(m[i].value);
            if (state->serial && (!sent->sent || sent->value != value) &&
                box_audio_reserve(state))
            {
                box_audio_write_macro(&state->writer, (uint32_t)slot, value, 0);
                macros->stats.values ++;
                sent->sent = true;
                sent->value = value;
            }
        }
    }

    box_audio_slots_sweep(world, &macros->pool, box_audio_macro_release, state);
}

/** Log the error of a map once, until it changes.
 *
 * @param world The world
 * @param state The state
 * @param e The map
 * @param ms Its state
 * @param error The reason
 */
static void box_audio_macro_map_error(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioMacroMapState *ms,
    const char *error)
{
    if (box_audio_slot_error(world, e, &ms->hold, "macro map", error)) {
        state->macros.stats.errors ++;
    }
}

/** Resolve the target of a map into its state, and log why one that cannot run cannot.
 *
 * @param world The world
 * @param state The state
 * @param e The map
 * @param map The map
 * @param ms Its state
 */
static void box_audio_macro_map_resolve(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    const AudioMacroMap *map,
    AudioMacroMapState *ms)
{
    box_audio_mod_resolved_t target;
    float min = map->min, max = map->max;
    char *error = box_audio_mod_target_resolve(world, state, map->target, map->component,
        map->member, map->scale, &target);
    if (error) {
        goto done;
    }

    if (!(min == min) || !(max == max)) {
        error = flecs_asprintf("min and max must be numbers");
    } else if (target.kind == BOX_AUDIO_TARGET_MACRO) {
        error = flecs_asprintf("a map cannot move the value of a macro");
    } else if (map->scale == AudioModOctaves && !(min > 0 && max > 0)) {
        error = flecs_asprintf("ModOctaves needs a min and a max above 0, not %g "
            "and %g", (double)min, (double)max);
    }

done:
    if (error) {
        target.kind = 0;
        box_audio_macro_map_error(world, state, e, ms, error);
        ecs_os_free(error);
    }

    ms->target = target;
}

/** Build the command of a map with a resolved target, its slot aside.
 *
 * @param world The world
 * @param state The state
 * @param map The map
 * @param ms Its state
 * @param macro Slot of its macro
 * @param cmd Receives the command
 * @return Whether the command can be sent: false while its target is not in the output
 */
static bool box_audio_macro_map_build(
    ecs_world_t *world,
    box_audio_module_t *state,
    const AudioMacroMap *map,
    const AudioMacroMapState *ms,
    int32_t macro,
    box_audio_cmd_macro_map_t *cmd)
{
    box_audio_mod_place_t place;
    bool result = false;
    ecs_os_zeromem(cmd);
    if (!box_audio_mod_target_place(world, state, &ms->target, map->target, map->component,
        map->scale, &place))
    {
        goto done;
    }

    cmd->target = place.target;
    cmd->index = place.index;
    cmd->param = place.param;
    cmd->kind = place.kind;
    cmd->scale = place.scale;
    cmd->macro = (uint32_t)macro;
    cmd->min = map->min * place.gain;
    cmd->max = map->max * place.gain;
    cmd->curve = map->curve == map->curve ? (map->curve < -1 ? -1.0f :
        (map->curve > 1 ? 1.0f : map->curve)) : 0.0f;
    result = true;
done:
    return result;
}

/** Write a map command, when it differs from what the slot got.
 *
 * @param state The state
 * @param slot The slot
 * @param cmd The command, its slot set here
 */
static void box_audio_macro_map_send(
    box_audio_module_t *state,
    uint32_t slot,
    box_audio_cmd_macro_map_t *cmd)
{
    box_audio_map_sent_t *sent = &state->macros.maps[slot];
    bool release = cmd->target == BOX_AUDIO_MOD_TARGET_NONE;
    cmd->slot = slot;
    cmd->header = (box_audio_cmd_header_t){0};
    if (box_audio_slot_changed(&sent->sent, &sent->cmd, cmd, ECS_SIZEOF(*cmd), release) &&
        box_audio_reserve(state))
    {
        box_audio_write_macro_map(&state->writer, cmd);
        if (release) {
            state->macros.stats.releases ++;
        } else {
            state->macros.stats.maps ++;
        }
    }
}

/** Take off the map of a slot the sweep frees.
 *
 * @param world The world
 * @param ctx The state
 * @param slot The slot
 * @param hold What its map holds of it, unused
 */
static void box_audio_macro_map_release(
    ecs_world_t *world,
    void *ctx,
    int32_t slot,
    box_audio_slot_hold_t *hold)
{
    box_audio_module_t *state = ctx;
    box_audio_cmd_macro_map_t cmd;
    (void)world;
    (void)hold;
    if (state->macros.maps[slot].sent &&
        state->macros.maps[slot].cmd.target != BOX_AUDIO_MOD_TARGET_NONE)
    {
        ecs_os_zeromem(&cmd);
        cmd.target = BOX_AUDIO_MOD_TARGET_NONE;
        box_audio_macro_map_send(state, (uint32_t)slot, &cmd);
    }
}

/** Collect the maps that can run this frame: each with a macro that has a slot, a target in
 * the output and room among the maps of its macro.
 *
 * @param world The world
 * @param state The state
 * @param frame The frame of the map pool
 * @return Number of candidates
 */
static int32_t box_audio_macro_maps_collect(
    ecs_world_t *world,
    box_audio_module_t *state,
    uint32_t frame)
{
    box_audio_macros_t *macros = &state->macros;
    ecs_iter_t it = ecs_query_iter(world, macros->map_query);
    box_audio_cmd_macro_map_t cmd;
    int32_t i, macro, count = 0;
    char *path, *map_path;
    while (ecs_query_next(&it)) {
        const AudioMacroMap *m = ecs_field(&it, AudioMacroMap, 0);
        AudioMacroMapState *ms = ecs_field(&it, AudioMacroMapState, 1);
        bool disabled = ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i], parent;
            AudioMacroState *owner;
            box_audio_map_candidate_t *cand;
            ms[i].hold.frame = frame;
            if (disabled) {
                ms[i].hold.status = BOX_AUDIO_SLOT_DISABLED;
                continue;
            }

            parent = ecs_get_parent(world, e);
            owner = parent && ecs_has(world, parent, AudioMacro) ?
                ecs_get_mut(world, parent, AudioMacroState) : NULL;
            if (!owner) {
                ms[i].hold.status = BOX_AUDIO_SLOT_ERROR;
                box_audio_macro_map_error(world, state, e, &ms[i],
                    "it is not a child of an entity with Macro");
                continue;
            }

            macro = box_audio_macro_slot(world, parent);
            if (macro < 0) {
                ms[i].hold.status = BOX_AUDIO_SLOT_WAITS;
                continue;
            }

            if (!ms[i].target.resolved) {
                box_audio_macro_map_resolve(world, state, e, &m[i], &ms[i]);
            }

            if (!ms[i].target.kind) {
                ms[i].hold.status = BOX_AUDIO_SLOT_ERROR;
                continue;
            }

            if (!box_audio_macro_map_build(world, state, &m[i], &ms[i], macro, &cmd)) {
                ms[i].hold.status = BOX_AUDIO_SLOT_WAITS;
                continue;
            }

            owner->maps ++;
            if (owner->maps > BOX_AUDIO_MACRO_MAPS || count >= BOX_AUDIO_MACRO_MAP_MAX) {
                ms[i].hold.status = BOX_AUDIO_SLOT_EXCESS;
                if (!owner->maps_logged) {
                    path = ecs_get_path(world, parent);
                    map_path = ecs_get_path(world, e);
                    ecs_err("box.audio: macro '%s' has more than %d maps, '%s' does nothing",
                        path, BOX_AUDIO_MACRO_MAPS, map_path);
                    ecs_os_free(path);
                    ecs_os_free(map_path);
                    owner->maps_logged = true;
                    macros->stats.errors ++;
                }

                continue;
            }

            ms[i].hold.status = BOX_AUDIO_SLOT_RUNS;
            cand = &macros->candidates[count ++];
            cand->entity = e;
            cand->macro = parent;
            cand->cmd = cmd;
            cand->taken = false;
        }
    }

    return count;
}

/** Sort out the maps of one member: the newest map, the one with the higher entity id, moves
 * it, and each other logs one warning that names both.
 *
 * @param world The world
 * @param state The state
 * @param count Number of candidates
 */
static void box_audio_macro_maps_claim(
    ecs_world_t *world,
    box_audio_module_t *state,
    int32_t count)
{
    box_audio_map_candidate_t *cands = state->macros.candidates;
    int32_t i, j, winner;
    for (i = 0; i < count; i ++) {
        const box_audio_cmd_macro_map_t *a = &cands[i].cmd;
        AudioMacroMapState *ms;
        winner = -1;
        for (j = 0; j < count; j ++) {
            const box_audio_cmd_macro_map_t *b = &cands[j].cmd;
            if (j != i && a->target == b->target && a->index == b->index &&
                a->param == b->param && a->kind == b->kind &&
                cands[j].entity > cands[i].entity &&
                (winner < 0 || cands[j].entity > cands[winner].entity))
            {
                winner = j;
            }
        }

        if (winner < 0) {
            continue;
        }

        cands[i].taken = true;
        ms = ecs_get_mut(world, cands[i].entity, AudioMacroMapState);
        if (ms) {
            ms->hold.status = BOX_AUDIO_SLOT_TAKEN;
            if (!ms->warned) {
                const AudioMacroMap *m = ecs_get(world, cands[i].entity, AudioMacroMap);
                char *loser = ecs_get_path(world, cands[i].entity);
                char *newer = ecs_get_path(world, cands[winner].entity);
                ecs_warn("box.audio: macro maps '%s' and '%s' move the same member '%s', the "
                    "newer '%s' wins", loser, newer, m && m->member ? m->member : "", newer);
                ecs_os_free(loser);
                ecs_os_free(newer);
                ms->warned = true;
                state->macros.stats.warnings ++;
            }
        }
    }
}

void box_audio_macros_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_macros_t *macros = &state->macros;
    box_audio_map_candidate_t *cands = macros->candidates;
    box_audio_cmd_macro_map_t cmd;
    int32_t count, i, slot;
    (void)t;
    box_audio_macros_values(world, state);
    count = box_audio_macro_maps_collect(world, state,
        box_audio_slots_begin(&macros->map_pool));
    box_audio_macro_maps_claim(world, state, count);
    for (i = 0; i < count; i ++) {
        AudioMacroMapState *ms;
        if (cands[i].taken) {
            continue;
        }

        ms = ecs_get_mut(world, cands[i].entity, AudioMacroMapState);
        slot = ms ? box_audio_slots_acquire(&macros->map_pool, cands[i].entity, &ms->hold,
            NULL, NULL) : -1;
        if (slot < 0) {
            if (ms) {
                ms->hold.status = BOX_AUDIO_SLOT_FULL;
            }

            continue;
        }

        ms->warned = false;
        cmd = cands[i].cmd;
        box_audio_macro_map_send(state, (uint32_t)slot, &cmd);
    }

    box_audio_slots_sweep(world, &macros->map_pool, box_audio_macro_map_release, state);
}

/** Resolve a map again when it changes, and forget that its error or its warning was logged,
 * so a new one logs.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioMacroMapSet(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        AudioMacroMapState *ms = ecs_get_mut(it->world, it->entities[i],
            AudioMacroMapState);
        if (ms) {
            ms->hold.logged = false;
            ms->warned = false;
            ms->target.resolved = false;
        }
    }
}

/** Resolve again the maps whose target gains or loses its component, or whose effect target
 * changes.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioMacroMapTarget(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    ecs_iter_t qit;
    int32_t i, j;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    qit = ecs_query_iter(it->world, state->macros.map_query);
    while (ecs_query_next(&qit)) {
        const AudioMacroMap *m = ecs_field(&qit, AudioMacroMap, 0);
        AudioMacroMapState *ms = ecs_field(&qit, AudioMacroMapState, 1);
        for (i = 0; i < qit.count; i ++) {
            for (j = 0; j < it->count; j ++) {
                if (m[i].target == it->entities[j] && m[i].component == it->event_id) {
                    ms[i].target.resolved = false;
                }
            }
        }
    }

done:
    return;
}

void box_audio_macros_init(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    box_audio_slots_init(&state->macros.pool, BOX_AUDIO_MACRO_MAX, ecs_id(AudioMacroState));
    box_audio_slots_init(&state->macros.map_pool, BOX_AUDIO_MACRO_MAP_MAX,
        ecs_id(AudioMacroMapState));
    state->macros.query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Macros" }),
        .terms = {
            { .id = ecs_id(AudioMacro), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioMacroState), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    state->macros.map_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "MacroMaps" }),
        .terms = {
            { .id = ecs_id(AudioMacroMap), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioMacroMapState), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "MacroMapSet" }),
        .query.flags = EcsQueryMatchDisabled,
        .query.terms = {{ .id = ecs_id(AudioMacroMap), .src.id = EcsSelf }},
        .events = { EcsOnSet },
        .callback = BoxAudioMacroMapSet
    });

    box_audio_target_observers(world, BoxAudioMacroMapTarget, true);
}

void box_audio_macros_fini(
    box_audio_module_t *state)
{
    ecs_os_zeromem(&state->macros.slots);
    ecs_os_zeromem(&state->macros.maps);
    ecs_os_zeromem(&state->macros.pool.owner);
    ecs_os_zeromem(&state->macros.map_pool.owner);
}
