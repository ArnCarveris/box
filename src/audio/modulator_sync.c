/**
 * @file audio/modulator_sync.c
 * @brief The AudioModulator entities: their targets resolved as the ones of automation clips,
 * their slots of the modulators of the core, the commands that start, change and release them,
 * and the beat clock of the core they need.
 *
 * The module sends a modulator once, and again only when what it sends changes. The core runs
 * the modulator from there on, on a bus, an effect slot or a macro before its maps shape it.
 */

#include "module.h"

char* box_audio_mod_target_resolve(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t target,
    ecs_entity_t component,
    const char *member,
    int32_t scale,
    box_audio_mod_resolved_t *out)
{
    box_audio_target_t spec;
    bool frequency = false;
    int32_t param = 0;
    char *error = box_audio_target_resolve(world, state, target, component, member, &spec);
    ecs_os_zeromem(out);
    out->resolved = true;
    if (error) {
        goto done;
    }

    if (spec.kind == BOX_AUDIO_TARGET_BUS) {
        if (scale == AudioModOctaves) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to '%s' of "
                "Bus", member);
        }

        param = (int32_t)spec.param;
    } else if (spec.kind == BOX_AUDIO_TARGET_EFFECT) {
        param = box_audio_effect_member_param(component, ecs_get_id(world, target, component),
            spec.member, &frequency);
        if (param < 0) {
            error = flecs_asprintf("member '%s' does not reach the output as the component "
                "is, such as the time of a Delay with a sync", member);
        } else if (scale == AudioModOctaves && !frequency) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to '%s'", member);
        }

        out->effect = (uint8_t)box_audio_module_effect_params(world, component, NULL, NULL);
    }

    out->kind = (uint8_t)spec.kind;
    out->param = (uint32_t)param;
done:
    return error;
}

bool box_audio_mod_target_place(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_mod_resolved_t *resolved,
    ecs_entity_t target,
    ecs_entity_t component,
    int32_t scale,
    box_audio_mod_place_t *out)
{
    const AudioSettings *settings;
    int32_t index = box_audio_target_index(world, state, resolved->kind, target, component,
        &out->bus);
    out->index = (uint32_t)index;
    out->param = resolved->param;
    out->kind = 0;
    out->scale = BOX_AUDIO_MOD_LINEAR;
    out->gain = 1.0f;
    if (resolved->kind == BOX_AUDIO_TARGET_MACRO) {
        out->target = BOX_AUDIO_MOD_TARGET_MACRO;
    } else if (resolved->kind == BOX_AUDIO_TARGET_BUS) {
        out->target = BOX_AUDIO_MOD_TARGET_BUS;
        if (target == state->master && resolved->param == BOX_AUDIO_PARAM_VOLUME) {
            settings = ecs_singleton_get(world, AudioSettings);
            out->gain = settings ? settings->master_volume : 1.0f;
        }
    } else {
        out->target = BOX_AUDIO_MOD_TARGET_EFFECT;
        out->kind = resolved->effect;
        out->scale = scale == AudioModOctaves ? BOX_AUDIO_MOD_OCTAVES : BOX_AUDIO_MOD_LINEAR;
    }

    return index >= 0;
}

/** Resolve the target and the key of a modulator into its state, and log why one that cannot
 * run cannot.
 *
 * @param world The world
 * @param state The state
 * @param e The modulator
 * @param mod The modulator
 * @param ms Its state
 */
static void box_audio_modulator_resolve(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    const AudioModulator *mod,
    AudioModulatorState *ms)
{
    box_audio_mod_resolved_t target;
    char *path, *error = box_audio_mod_target_resolve(world, state, mod->target,
        mod->component, mod->member, mod->scale, &target);
    if (!error && target.kind == BOX_AUDIO_TARGET_MACRO) {
        if (mod->scale == AudioModOctaves) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to the value "
                "of a macro");
        } else if (mod->source == AudioModFollower && !mod->key) {
            error = flecs_asprintf("a follower of a macro needs a key bus");
        }
    }

    if (!error && mod->source == AudioModFollower && mod->key && mod->key != state->master &&
        !(ecs_is_alive(world, mod->key) && ecs_has(world, mod->key, AudioBus)))
    {
        path = ecs_is_alive(world, mod->key) ? ecs_get_path(world, mod->key) : NULL;
        error = flecs_asprintf("the key '%s' is no bus", path ? path : "(deleted)");
        ecs_os_free(path);
    }

    if (error) {
        target.kind = 0;
        if (box_audio_slot_error(world, e, &ms->hold, "modulator", error)) {
            state->modulators.stats.errors ++;
        }

        ecs_os_free(error);
    }

    ms->target = target;
}

/** Build the command of a modulator with a resolved target, its slot aside.
 *
 * @param world The world
 * @param state The state
 * @param mod The modulator
 * @param ms Its state
 * @param cmd Receives the command
 * @return Whether the command can be sent: false while its target or key is not in the output
 */
static bool box_audio_modulator_build(
    ecs_world_t *world,
    box_audio_module_t *state,
    const AudioModulator *mod,
    const AudioModulatorState *ms,
    box_audio_cmd_modulator_t *cmd)
{
    box_audio_mod_place_t place;
    int32_t key, i;
    bool result = false;
    ecs_os_zeromem(cmd);
    if (!box_audio_mod_target_place(world, state, &ms->target, mod->target, mod->component,
        mod->scale, &place))
    {
        goto done;
    }

    key = place.bus;
    if (mod->source == AudioModFollower && mod->key) {
        key = box_audio_target_bus(world, state, mod->key);
        if (key < 0) {
            goto done;
        }
    }

    cmd->target = place.target;
    cmd->index = place.index;
    cmd->param = place.param;
    cmd->kind = place.kind;
    cmd->scale = place.scale;
    cmd->depth = mod->depth * place.gain;
    cmd->source = mod->source == AudioModSteps ? BOX_AUDIO_MOD_STEPS :
        (mod->source == AudioModFollower ? BOX_AUDIO_MOD_FOLLOWER : BOX_AUDIO_MOD_LFO);
    cmd->wave = (uint32_t)mod->wave <= (uint32_t)AudioModRandom ? (uint32_t)mod->wave :
        BOX_AUDIO_MOD_SINE;
    cmd->unipolar = mod->unipolar ? 1u : 0u;
    cmd->key = mod->source == AudioModFollower ? (uint32_t)key : BOX_AUDIO_BUS_NONE;
    cmd->step_count = mod->step_count < 1 ? 1u : (mod->step_count > BOX_AUDIO_MOD_STEP_MAX ?
        BOX_AUDIO_MOD_STEP_MAX : (uint32_t)mod->step_count);
    cmd->rate = mod->rate;
    cmd->sync = mod->sync;
    cmd->phase = mod->phase;
    cmd->smooth = mod->smooth;
    cmd->attack = mod->attack;
    cmd->release = mod->release;
    for (i = 0; i < BOX_AUDIO_MOD_STEP_MAX; i ++) {
        cmd->steps[i] = mod->steps[i];
    }

    result = true;
done:
    return result;
}

/** Write a modulator command, when it differs from what the slot got.
 *
 * @param state The state
 * @param slot The slot
 * @param cmd The command, its slot set here
 */
static void box_audio_modulator_send(
    box_audio_module_t *state,
    uint32_t slot,
    box_audio_cmd_modulator_t *cmd)
{
    box_audio_mod_sent_t *sent = &state->modulators.slots[slot];
    bool release = cmd->target == BOX_AUDIO_MOD_TARGET_NONE;
    cmd->slot = slot;
    cmd->header = (box_audio_cmd_header_t){0};
    if (box_audio_slot_changed(&sent->sent, &sent->cmd, cmd, ECS_SIZEOF(*cmd), release) &&
        box_audio_reserve(state))
    {
        box_audio_write_modulator(&state->writer, cmd);
        if (release) {
            state->modulators.stats.releases ++;
        } else {
            state->modulators.stats.commands ++;
        }
    }
}

/** Take off the modulator of a slot the sweep frees.
 *
 * @param world The world
 * @param ctx The state
 * @param slot The slot
 * @param hold What its modulator holds of it, unused
 */
static void box_audio_modulator_release(
    ecs_world_t *world,
    void *ctx,
    int32_t slot,
    box_audio_slot_hold_t *hold)
{
    box_audio_module_t *state = ctx;
    box_audio_cmd_modulator_t cmd;
    (void)world;
    (void)hold;
    if (state->modulators.slots[slot].sent &&
        state->modulators.slots[slot].cmd.target != BOX_AUDIO_MOD_TARGET_NONE)
    {
        ecs_os_zeromem(&cmd);
        cmd.target = BOX_AUDIO_MOD_TARGET_NONE;
        box_audio_modulator_send(state, (uint32_t)slot, &cmd);
    }
}

void box_audio_modulators_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_modulators_t *mods = &state->modulators;
    box_audio_cmd_modulator_t cmd;
    uint32_t keys[BOX_AUDIO_MOD_MAX][3], frame = box_audio_slots_begin(&mods->pool);
    int32_t key_count = 0, i, j, slot, same;
    ecs_iter_t it;
    bool wanted = false;
    char *error, *path;
    (void)t;
    it = ecs_query_iter(world, mods->query);
    while (ecs_query_next(&it)) {
        const AudioModulator *m = ecs_field(&it, AudioModulator, 0);
        AudioModulatorState *ms = ecs_field(&it, AudioModulatorState, 1);
        bool disabled = ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            ms[i].hold.frame = frame;
            if (disabled) {
                ms[i].hold.status = BOX_AUDIO_SLOT_DISABLED;
                continue;
            }

            if (!ms[i].target.resolved) {
                box_audio_modulator_resolve(world, state, e, &m[i], &ms[i]);
            }

            if (!ms[i].target.kind) {
                ms[i].hold.status = BOX_AUDIO_SLOT_ERROR;
                continue;
            }

            if (!box_audio_modulator_build(world, state, &m[i], &ms[i], &cmd)) {
                ms[i].hold.status = BOX_AUDIO_SLOT_WAITS;
                continue;
            }

            for (j = 0, same = 0; j < key_count; j ++) {
                same += keys[j][0] == cmd.target && keys[j][1] == cmd.index &&
                    keys[j][2] == cmd.param;
            }

            if (same >= BOX_AUDIO_MOD_PER_TARGET) {
                ms[i].hold.status = BOX_AUDIO_SLOT_CROWDED;
                error = flecs_asprintf("more than %d modulators move '%s' of its target",
                    BOX_AUDIO_MOD_PER_TARGET, m[i].member);
                if (box_audio_slot_error(world, e, &ms[i].hold, "modulator", error)) {
                    mods->stats.errors ++;
                }

                ecs_os_free(error);
                continue;
            }

            slot = box_audio_slots_acquire(&mods->pool, e, &ms[i].hold, NULL, NULL);
            if (slot < 0) {
                ms[i].hold.status = BOX_AUDIO_SLOT_FULL;
                if (!ms[i].hold.logged) {
                    path = ecs_get_path(world, e);
                    ecs_err("box.audio: more than %d modulators, '%s' does nothing",
                        BOX_AUDIO_MOD_MAX, path);
                    ecs_os_free(path);
                    ms[i].hold.logged = true;
                    mods->stats.errors ++;
                }

                continue;
            }

            keys[key_count][0] = cmd.target;
            keys[key_count][1] = cmd.index;
            keys[key_count][2] = cmd.param;
            key_count ++;
            ms[i].hold.status = BOX_AUDIO_SLOT_RUNS;
            wanted = true;
            box_audio_modulator_send(state, (uint32_t)slot, &cmd);
        }
    }

    box_audio_slots_sweep(world, &mods->pool, box_audio_modulator_release, state);
    state->timeline.beat_wanted = wanted || state->effect_beat;
}

/** Resolve a modulator again when it changes, and forget that its error was logged, so a new
 * error logs.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioModulatorSet(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        AudioModulatorState *ms = ecs_get_mut(it->world, it->entities[i],
            AudioModulatorState);
        if (ms) {
            ms->hold.logged = false;
            ms->target.resolved = false;
        }
    }
}

/** Resolve again the modulators whose target or key gains or loses its component, or whose
 * effect target changes.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioModulatorTarget(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    ecs_iter_t qit;
    int32_t i, j;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    qit = ecs_query_iter(it->world, state->modulators.query);
    while (ecs_query_next(&qit)) {
        const AudioModulator *m = ecs_field(&qit, AudioModulator, 0);
        AudioModulatorState *ms = ecs_field(&qit, AudioModulatorState, 1);
        for (i = 0; i < qit.count; i ++) {
            for (j = 0; j < it->count; j ++) {
                ecs_entity_t e = it->entities[j];
                if ((m[i].target == e && m[i].component == it->event_id) ||
                    (m[i].key == e && it->event_id == ecs_id(AudioBus)))
                {
                    ms[i].target.resolved = false;
                }
            }
        }
    }

done:
    return;
}

void box_audio_modulators_init(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    box_audio_slots_init(&state->modulators.pool, BOX_AUDIO_MOD_MAX,
        ecs_id(AudioModulatorState));
    state->modulators.query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Modulators" }),
        .terms = {
            { .id = ecs_id(AudioModulator), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioModulatorState), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "ModulatorSet" }),
        .query.flags = EcsQueryMatchDisabled,
        .query.terms = {{ .id = ecs_id(AudioModulator), .src.id = EcsSelf }},
        .events = { EcsOnSet },
        .callback = BoxAudioModulatorSet
    });

    box_audio_target_observers(world, BoxAudioModulatorTarget, true);
}

void box_audio_modulators_fini(
    box_audio_module_t *state)
{
    ecs_os_zeromem(&state->modulators.slots);
    ecs_os_zeromem(&state->modulators.pool.owner);
}
