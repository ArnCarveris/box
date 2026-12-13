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

/** Log the error of a modulator once, until it changes.
 *
 * @param world The world
 * @param state The state
 * @param e The modulator
 * @param ms Its state
 * @param error The reason
 */
static void box_audio_modulator_error(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioModulatorState *ms,
    const char *error)
{
    char *path;
    if (!ms->logged) {
        path = ecs_get_path(world, e);
        ecs_err("box.audio: modulator '%s' does nothing: %s", path, error);
        ecs_os_free(path);
        ms->logged = true;
        state->modulators.stats.errors ++;
    }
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
    box_audio_target_t spec;
    const void *ptr;
    int32_t param = 0;
    bool frequency = false;
    char *path, *error = box_audio_target_resolve(world, state, mod->target, mod->component,
        mod->member, &spec);
    ms->resolved = true;
    ms->kind = 0;
    if (error) {
        goto done;
    }

    if (spec.kind == BOX_AUDIO_TARGET_MACRO) {
        if (mod->scale == AudioModOctaves) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to the value "
                "of a macro");
        } else if (mod->source == AudioModFollower && !mod->key) {
            error = flecs_asprintf("a follower of a macro needs a key bus");
        }
    } else if (spec.kind == BOX_AUDIO_TARGET_BUS) {
        if (mod->scale == AudioModOctaves) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to '%s' of "
                "Bus", mod->member);
        }

        param = (int32_t)spec.param;
    } else {
        ptr = ecs_get_id(world, mod->target, mod->component);
        param = box_audio_effect_member_param(mod->component, ptr, spec.member, &frequency);
        if (param < 0) {
            error = flecs_asprintf("member '%s' does not reach the output as the component "
                "is, such as the time of a Delay with a sync", mod->member);
        } else if (mod->scale == AudioModOctaves && !frequency) {
            error = flecs_asprintf("ModOctaves applies to a frequency, not to '%s'",
                mod->member);
        }

        ms->effect = (uint8_t)box_audio_module_effect_params(world, mod->component, NULL,
            NULL);
    }

    if (!error && mod->source == AudioModFollower && mod->key && mod->key != state->master &&
        !(ecs_is_alive(world, mod->key) && ecs_has(world, mod->key, AudioBus)))
    {
        path = ecs_is_alive(world, mod->key) ? ecs_get_path(world, mod->key) : NULL;
        error = flecs_asprintf("the key '%s' is no bus", path ? path : "(deleted)");
        ecs_os_free(path);
    }

    if (!error) {
        ms->kind = (uint8_t)spec.kind;
        ms->param = (uint32_t)param;
    }

done:
    if (error) {
        box_audio_modulator_error(world, state, e, ms, error);
        ecs_os_free(error);
    }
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
    const AudioSettings *settings;
    int32_t index, key, i;
    bool result = false;
    ecs_os_zeromem(cmd);
    index = box_audio_target_index(world, state, ms->kind, mod->target, mod->component, &key);
    if (index < 0) {
        goto done;
    }

    cmd->depth = mod->depth;
    cmd->param = ms->param;
    cmd->scale = BOX_AUDIO_MOD_LINEAR;
    if (ms->kind == BOX_AUDIO_TARGET_MACRO) {
        cmd->target = BOX_AUDIO_MOD_TARGET_MACRO;
    } else if (ms->kind == BOX_AUDIO_TARGET_BUS) {
        cmd->target = BOX_AUDIO_MOD_TARGET_BUS;
        if (mod->target == state->master && ms->param == BOX_AUDIO_PARAM_VOLUME) {
            settings = ecs_singleton_get(world, AudioSettings);
            cmd->depth *= settings ? settings->master_volume : 1.0f;
        }
    } else {
        cmd->target = BOX_AUDIO_MOD_TARGET_EFFECT;
        cmd->kind = ms->effect;
        cmd->scale = mod->scale == AudioModOctaves ? BOX_AUDIO_MOD_OCTAVES :
            BOX_AUDIO_MOD_LINEAR;
    }

    if (mod->source == AudioModFollower && mod->key) {
        key = box_audio_target_bus(world, state, mod->key);
        if (key < 0) {
            goto done;
        }
    }

    cmd->index = (uint32_t)index;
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

/** Find a slot for a modulator: its own, else the first free one.
 *
 * @param mods The modulators
 * @param e The modulator
 * @param ms Its state
 * @return The slot, -1 when every slot is taken
 */
static int32_t box_audio_modulator_slot(
    box_audio_modulators_t *mods,
    ecs_entity_t e,
    AudioModulatorState *ms)
{
    int32_t i, result = -1;
    if (ms->slot && mods->slots[ms->slot - 1].entity == e) {
        result = ms->slot - 1;
        goto done;
    }

    for (i = 0; i < BOX_AUDIO_MOD_MAX && result < 0; i ++) {
        if (!mods->slots[i].entity) {
            result = i;
        }
    }

    if (result >= 0) {
        mods->slots[result].entity = e;
        ms->slot = (uint8_t)(result + 1);
    }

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
    cmd->slot = slot;
    cmd->header = (box_audio_cmd_header_t){0};
    if (sent->sent && !memcmp(&sent->cmd, cmd, sizeof(*cmd))) {
        goto done;
    }

    if (!sent->sent && cmd->target == BOX_AUDIO_MOD_TARGET_NONE) {
        sent->sent = true;
        sent->cmd = *cmd;
        goto done;
    }

    if (box_audio_reserve(state)) {
        box_audio_write_modulator(&state->writer, cmd);
        if (cmd->target == BOX_AUDIO_MOD_TARGET_NONE) {
            state->modulators.stats.releases ++;
        } else {
            state->modulators.stats.commands ++;
        }
    }

    sent->sent = true;
    sent->cmd = *cmd;
done:
    return;
}

void box_audio_modulators_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_modulators_t *mods = &state->modulators;
    box_audio_cmd_modulator_t cmd, none;
    uint32_t keys[BOX_AUDIO_MOD_MAX][3];
    int32_t key_count = 0, i, j, slot, same;
    ecs_iter_t it;
    bool wanted = false;
    char *error, *path;
    (void)t;
    mods->frame ++;
    mods->frame = mods->frame ? mods->frame : 1;
    it = ecs_query_iter(world, mods->query);
    while (ecs_query_next(&it)) {
        const AudioModulator *m = ecs_field(&it, AudioModulator, 0);
        AudioModulatorState *ms = ecs_field(&it, AudioModulatorState, 1);
        bool disabled = ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            ms[i].frame = mods->frame;
            if (disabled) {
                ms[i].status = BOX_AUDIO_MOD_STATUS_DISABLED;
                continue;
            }

            if (!ms[i].resolved) {
                box_audio_modulator_resolve(world, state, e, &m[i], &ms[i]);
            }

            if (!ms[i].kind) {
                ms[i].status = BOX_AUDIO_MOD_STATUS_ERROR;
                continue;
            }

            if (!box_audio_modulator_build(world, state, &m[i], &ms[i], &cmd)) {
                ms[i].status = BOX_AUDIO_MOD_STATUS_WAITS;
                continue;
            }

            for (j = 0, same = 0; j < key_count; j ++) {
                same += keys[j][0] == cmd.target && keys[j][1] == cmd.index &&
                    keys[j][2] == cmd.param;
            }

            if (same >= BOX_AUDIO_MOD_PER_TARGET) {
                ms[i].status = BOX_AUDIO_MOD_STATUS_CROWDED;
                error = flecs_asprintf("more than %d modulators move '%s' of its target",
                    BOX_AUDIO_MOD_PER_TARGET, m[i].member);
                box_audio_modulator_error(world, state, e, &ms[i], error);
                ecs_os_free(error);
                continue;
            }

            slot = box_audio_modulator_slot(mods, e, &ms[i]);
            if (slot < 0) {
                ms[i].status = BOX_AUDIO_MOD_STATUS_FULL;
                if (!ms[i].logged) {
                    path = ecs_get_path(world, e);
                    ecs_err("box.audio: more than %d modulators, '%s' does nothing",
                        BOX_AUDIO_MOD_MAX, path);
                    ecs_os_free(path);
                    ms[i].logged = true;
                    mods->stats.errors ++;
                }

                continue;
            }

            keys[key_count][0] = cmd.target;
            keys[key_count][1] = cmd.index;
            keys[key_count][2] = cmd.param;
            key_count ++;
            ms[i].status = BOX_AUDIO_MOD_STATUS_RUNS;
            wanted = true;
            box_audio_modulator_send(state, (uint32_t)slot, &cmd);
        }
    }

    ecs_os_zeromem(&none);
    none.target = BOX_AUDIO_MOD_TARGET_NONE;
    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        box_audio_mod_sent_t *sent = &mods->slots[i];
        ecs_entity_t e = sent->entity;
        AudioModulatorState *ms = e && ecs_is_alive(world, e) ?
            ecs_get_mut(world, e, AudioModulatorState) : NULL;
        if (!e || (ms && ms->slot == i + 1 && ms->frame == mods->frame &&
            ms->status == BOX_AUDIO_MOD_STATUS_RUNS && ecs_has(world, e, AudioModulator)))
        {
            continue;
        }

        if (sent->sent && sent->cmd.target != BOX_AUDIO_MOD_TARGET_NONE) {
            cmd = none;
            box_audio_modulator_send(state, (uint32_t)i, &cmd);
        }

        if (ms && ms->slot == i + 1) {
            ms->slot = 0;
        }

        sent->entity = 0;
    }

    state->timeline.beat_wanted = wanted || state->effect_beat;
}

const char* box_audio_modulator_status(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const AudioModulatorState *ms = e && ecs_is_alive(world, e) ?
        ecs_get(world, e, AudioModulatorState) : NULL;
    const char *result = "not looked at yet";
    switch (ms ? ms->status : BOX_AUDIO_MOD_STATUS_NONE) {
    case BOX_AUDIO_MOD_STATUS_RUNS:
        result = "runs";
        break;
    case BOX_AUDIO_MOD_STATUS_WAITS:
        result = "waits: its target is not in the output";
        break;
    case BOX_AUDIO_MOD_STATUS_ERROR:
        result = "does nothing: see the error it logged";
        break;
    case BOX_AUDIO_MOD_STATUS_FULL:
        result = "does nothing: every modulator of the core is taken";
        break;
    case BOX_AUDIO_MOD_STATUS_CROWDED:
        result = "does nothing: too many modulators move its member";
        break;
    case BOX_AUDIO_MOD_STATUS_DISABLED:
        result = "disabled";
        break;
    default:
        break;
    }

    return result;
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
            ms->logged = false;
            ms->resolved = false;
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
                    ms[i].resolved = false;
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
}
