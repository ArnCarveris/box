/**
 * @file flow.c
 * @brief The game flow: states, the clock, the blink signals, the toast, the seed of a run and
 * the script functions oreelse.seed(), oreelse.cancel() and oreelse.restart().
 *
 * The game boots into Title, where any key or a left or right click starts it. ESC calls
 * cancel(), one step back of a chain that ends in pausing; R calls restart(), which once the
 * run is won or lost reloads the scripts of the run and plays again.
 *
 * The gameplay systems are children of the Gameplay scope and the title screen's of the
 * TitleScreen scope. One observer of the state enables each scope only in its state, and pauses
 * the GameClock outside of play, so the particles stand still with the game.
 */

#include "game.h"
#include <math.h>
#include <stdarg.h>

/** One step of the cancel chain: back out of one thing.
 *
 * @param world The world
 * @return Whether the step applied, which ends the chain
 */
typedef bool (*ore_cancel_step_t)(
    ecs_world_t *world);

bool ore_state_is(
    const ecs_world_t *world,
    OreGameState state)
{
    ecs_entity_t s = ecs_constant_to_entity(world, OreGameState, state);

    return s && ecs_has_pair(world, ecs_id(OreGameState), ecs_id(OreGameState), s);
}

void ore_state_set(
    ecs_world_t *world,
    OreGameState state)
{
    ecs_add_pair(world, ecs_id(OreGameState), ecs_id(OreGameState),
        ecs_constant_to_entity(world, OreGameState, state));
}

ecs_entity_t ore_gameplay(
    const ecs_world_t *world)
{
    return ecs_lookup_child(world, ecs_get_parent(world, ecs_id(OreGameState)), "Gameplay");
}

uint64_t ore_seed_get(
    const ecs_world_t *world,
    int32_t stream)
{
    const OreSeed *s = ecs_singleton_get(world, OreSeed);
    uint64_t seed = s ? s->seed : 0;
    uint64_t run = s ? (uint64_t)s->run : 0;
    uint64_t result = box_random_mix(box_random_mix(box_random_mix(seed + BOX_RANDOM_GOLDEN) +
        run + BOX_RANDOM_GOLDEN) + (uint64_t)stream + BOX_RANDOM_GOLDEN);

    return result ? result : 1;
}

float ore_random01(
    ecs_world_t *world)
{
    OreRandom *r = ecs_singleton_get_mut(world, OreRandom);

    return r ? box_random01(&r->state) : 0.0f;
}

void ore_toast(
    ecs_world_t *world,
    bool warn,
    const char *fmt,
    ...)
{
    OreToast *toast = ecs_singleton_get_mut(world, OreToast);
    va_list args;
    if (toast) {
        va_start(args, fmt);
        ecs_os_free(toast->text);
        toast->text = flecs_vasprintf(fmt, args);
        va_end(args);
        toast->warn = warn;
        toast->age = 0;
        ecs_singleton_modified(world, OreToast);
    }
}

/** Count the play time.
 *
 * @param it Iterator with the OreClock singleton
 */
static void OreClockUpdate(
    ecs_iter_t *it)
{
    OreClock *clock = ecs_field(it, OreClock, 0);
    if (it->delta_time > 0) {
        clock->elapsed += it->delta_time;
        ecs_singleton_modified(it->stage, OreClock);
    }
}

/** Compute the blink signals from the play time and signal those that flipped.
 *
 * @param it Iterator with OreClock, OreBlink and OreFlowConfig
 */
static void OreBlinkUpdate(
    ecs_iter_t *it)
{
    const OreClock *clock = ecs_field(it, OreClock, 0);
    const OreBlink *blink = ecs_field(it, OreBlink, 1);
    const OreFlowConfig *cfg = ecs_field(it, OreFlowConfig, 2);
    float t = clock->elapsed;
    float lamp = t * cfg->lamp_rate;
    OreBlink next = {
        .fast = sinf(t * cfg->blink_fast) > 0.0f,
        .slow = sinf(t * cfg->blink_slow) > 0.0f,
        .lamp = lamp - floorf(lamp) < 0.5f
    };

    if (next.fast != blink->fast || next.slow != blink->slow || next.lamp != blink->lamp) {
        ecs_singleton_set_ptr(it->stage, OreBlink, &next);
    }
}

/** Age the toast and clear it once it was shown OreFlowConfig.warn_toast (a warning) or
 * OreFlowConfig.info_toast seconds of play.
 *
 * @param it Iterator with the OreToast and OreFlowConfig singletons
 */
static void OreToastUpdate(
    ecs_iter_t *it)
{
    OreToast *toast = ecs_field(it, OreToast, 0);
    const OreFlowConfig *cfg = ecs_field(it, OreFlowConfig, 1);
    float duration = 0;
    if (toast->text && toast->text[0]) {
        duration = toast->warn ? cfg->warn_toast : cfg->info_toast;
        toast->age += it->delta_time;
        if (toast->age >= duration) {
            ecs_os_free(toast->text);
            toast->text = ecs_os_strdup("");
            ecs_singleton_modified(it->stage, OreToast);
        }
    }
}

/** Start the game on the title screen when any key or the left or right mouse button went
 * down. It runs after the gameplay systems and the actions, so the key does nothing else in
 * the frame it starts the game.
 *
 * @param it Iterator with the Input singleton
 */
static void OreTitleStart(
    ecs_iter_t *it)
{
    const Input *input = ecs_field(it, Input, 0);
    bool pressed = false;
    int32_t k;
    for (k = KeyNone + 1; k < BOX_KEY_COUNT && !pressed; k ++) {
        pressed = k != KeyMouseMiddle && input->keys[k].pressed;
    }

    if (pressed) {
        ore_state_set(it->stage, OreGameStatePlaying);
    }
}

/** Enable the systems of the new state: those of the Gameplay scope in Playing and those of the
 * TitleScreen scope on the title screen. Outside of play the GameClock pauses and the markers and
 * laser beams hide.
 *
 * @param it Iterator over the OreGameState entity, whose state was set
 */
static void OreStateChange(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    ecs_entity_t module = ecs_get_parent(world, ecs_id(OreGameState));
    ecs_entity_t state = ecs_pair_second(world, ecs_field_id(it, 0));
    bool playing = state == ecs_constant_to_entity(world, OreGameState, OreGameStatePlaying);
    bool title = state == ecs_constant_to_entity(world, OreGameState, OreGameStateTitle);
    GameClock clock = *ecs_singleton_get(world, GameClock);
    ecs_enable(world, ecs_lookup_child(world, module, "Gameplay"), playing);
    ecs_enable(world, ecs_lookup_child(world, module, "TitleScreen"), title);
    if (clock.paused == playing) {
        clock.paused = !playing;
        ecs_singleton_set_ptr(world, GameClock, &clock);
    }

    if (!playing) {
        ore_mining_hide(world);
        ore_weapons_hide(world);
    }
}

/** Cancel step: resume a paused game.
 *
 * @param world The world
 * @return Whether the game was paused
 */
static bool ore_cancel_resume(
    ecs_world_t *world)
{
    bool result = ore_state_is(world, OreGameStatePaused);
    if (result) {
        ore_state_set(world, OreGameStatePlaying);
    }

    return result;
}

/** Cancel step, the last one: pause the game while it is playing.
 *
 * @param world The world
 * @return Whether the game was playing
 */
static bool ore_cancel_pause(
    ecs_world_t *world)
{
    bool result = ore_state_is(world, OreGameStatePlaying);
    if (result) {
        ore_state_set(world, OreGameStatePaused);
    }

    return result;
}

/** The cancel chain in order; the first step that applies ends it: resume, cancel the
 * placement drag in flight, close the inventory screen, clear the selection of a building,
 * pause.
 */
static const ore_cancel_step_t ore_cancel_steps[] = {
    ore_cancel_resume,
    ore_placement_cancel_drag,
    ore_inventory_screen_cancel,
    ore_placement_deselect,
    ore_cancel_pause
};

/** Back out of one thing: the first step of the cancel chain that applies.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param future Resolves with whether a step applied
 */
static void ore_cancel(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    int32_t i, count = (int32_t)(sizeof(ore_cancel_steps) / sizeof(ore_cancel_steps[0]));
    bool result = false;
    (void)argc;
    (void)argv;

    for (i = 0; i < count && !result; i ++) {
        result = ore_cancel_steps[i](ctx->world);
    }

    box_script_resolve_bool(future, result);
}

/** Start a new run once the game is won or lost: count the run in OreSeed, so it draws from a
 * seed of its own, reload the scripts of the run and play. The camera keeps its zoom level.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param future Resolves with whether a new run started
 */
static void ore_restart(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    ecs_world_t *world = ctx->world;
    OreSeed *seed = ecs_singleton_get_mut(world, OreSeed);
    bool result = seed &&
        (ore_state_is(world, OreGameStateWon) || ore_state_is(world, OreGameStateLost));
    (void)argc;
    (void)argv;

    if (result) {
        seed->run ++;
        ecs_singleton_modified(world, OreSeed);
        result = box_app_restart(world) > 0;
        ore_map_sync(world);
    }

    if (result) {
        ore_state_set(world, OreGameStatePlaying);
    }

    box_script_resolve_bool(future, result);
}

/** The seed of a stream of the current run, for the Rng of the scripts.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The stream, an i32
 * @param result Receives the seed, a u64
 */
static void ore_seed_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(uint64_t*)result->ptr = ore_seed_get(ctx->world, *(int32_t*)argv[0].ptr);
}

void ore_flow_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t play = ecs_entity(world, { .name = "Gameplay" });
    ecs_entity_t title = ecs_entity(world, { .name = "TitleScreen" });
    ecs_entity_t config = ecs_id(OreFlowConfig);
    ecs_enable(world, play, false);
    ecs_enable(world, title, false);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreStateChange" }),
        .query.terms = {{ .id = ecs_pair(ecs_id(OreGameState), EcsWildcard) }},
        .events = { EcsOnAdd },
        .callback = OreStateChange
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreClockUpdate", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreClock), .src.id = ecs_id(OreClock), .inout = EcsInOut }
        },
        .callback = OreClockUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreBlinkUpdate", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreClock), .src.id = ecs_id(OreClock), .inout = EcsIn },
            { .id = ecs_id(OreBlink), .src.id = ecs_id(OreBlink), .inout = EcsIn },
            { .id = config, .src.id = config, .inout = EcsIn }
        },
        .callback = OreBlinkUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreToastUpdate", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreToast), .src.id = ecs_id(OreToast), .inout = EcsInOut },
            { .id = config, .src.id = config, .inout = EcsIn }
        },
        .callback = OreToastUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreTitleStart", .parent = title }),
        .phase = EcsPostUpdate,
        .query.terms = {
            { .id = ecs_id(Input), .src.id = ecs_id(Input), .inout = EcsIn }
        },
        .callback = OreTitleStart
    });

    ecs_function(world, {
        .name = "seed",
        .parent = module,
        .return_type = ecs_id(ecs_u64_t),
        .params = {{ .name = "stream", .type = ecs_id(ecs_i32_t) }},
        .callback = ore_seed_function
    });

    ecs_async_function(world, {
        .name = "cancel",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .callback = ore_cancel
    });

    ecs_async_function(world, {
        .name = "restart",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .callback = ore_restart
    });
}
