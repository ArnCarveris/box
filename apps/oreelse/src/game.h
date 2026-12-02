/**
 * @file game.h
 * @brief The oreelse module: the game flow, the components and functions every area shares and
 * the headers of the areas (map.h, player.h, ..., rocket.h, stresstest.h, look.h).
 *
 * The scene (apps/oreelse/etc) holds the constants cfg.*, the models, the items, the singletons
 * and the entities of a run.
 *
 * The systems of each area (flow.c, map.c, player.c, ..., power.c, critters.c, critter_fx.c,
 * buildings.c, drones.c, flora.c, placement.c, rocket.c, look.c, particles.c) play the game.
 */

#ifndef OREELSE_GAME_H
#define OREELSE_GAME_H

#include <oreelse.h>

#ifdef OREELSE_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

/** Read the float constant cfg.<name> of the scene (etc/config.flecs) */
#define ORE_CFG(world, name) ecs_const_var_get_t(world, "cfg." name, ecs_f32_t)

/** Read the integer constant cfg.<name> of the scene (etc/config.flecs) */
#define ORE_CFG_I32(world, name) ecs_const_var_get_t(world, "cfg." name, ecs_i32_t)

/** State of the game, an exclusive relationship on its own singleton entity: scripts test it
 * with `OreGameState?[(OreGameState, Paused)]`. The game boots into Title and restart()
 * starts a new run in Playing. Gameplay systems match (OreGameState, Playing).
 */
ECS_ENUM(OreGameState, {
    OreGameStateTitle,   /**< The title screen, any key or a left or right click starts */
    OreGameStatePlaying, /**< The game runs */
    OreGameStatePaused,  /**< Everything stands still until cancel() resumes */
    OreGameStateWon,     /**< The astronaut left on a rocket with life support */
    OreGameStateLost     /**< The swarm killed the astronaut */
});

/** Seed of the session, a singleton main.c sets from --seed or the time. Run k after the start
 * draws from a seed derived from seed and k, see ore_seed_get.
 */
ECS_STRUCT(OreSeed, {
    uint64_t seed; /**< Seed of the session */
    int32_t run;   /**< Runs started before the current one, restart() counts it up */
});

/** The generator of the random choices C makes, a splitmix64 state that run.flecs seeds with
 * oreelse.seed(0) at the start of every run and every draw of ore_random01 advances.
 */
ECS_STRUCT(OreRandom, {
    uint64_t state; /**< State of the generator */
});

/** Play time of the run, counted while playing; run.flecs sets it to 0 */
ECS_STRUCT(OreClock, {
    float elapsed; /**< Seconds played, the survival time of the end screen */
});

/** Constants of the game flow: the toasts and the blink signals, a singleton config.flecs sets */
ECS_STRUCT(OreFlowConfig, {
    float warn_toast; /**< Seconds of play a warning toast is shown */
    float info_toast; /**< Seconds of play any other toast is shown */
    float blink_fast; /**< Radians a second of the fast blink signal */
    float blink_slow; /**< Radians a second of the slow blink signal */
    float lamp_rate;  /**< Blinks a second of the lamp signal */
});

/** Blink signals of the UI and the building lamps, computed from OreClock.elapsed, so they
 * freeze while paused. Modified only when one of them flips.
 */
ECS_STRUCT(OreBlink, {
    bool fast; /**< sin(elapsed * OreFlowConfig.blink_fast) > 0 */
    bool slow; /**< sin(elapsed * OreFlowConfig.blink_slow) > 0 */
    bool lamp; /**< On for the first half of every 1 / OreFlowConfig.lamp_rate seconds */
});

/** How fast the animations of the UI run, a singleton the UI scripts read: 1 in play, 0 shows
 * every element in its final state at once.
 */
ECS_STRUCT(OreUiMotion, {
    float scale; /**< Multiplier of the durations and delays of the UI's transitions */
});

/** The one line message at the bottom of the screen, shown with ore_toast. Modified when a
 * message starts and when it ends, not while it counts.
 */
ECS_STRUCT(OreToast, {
    char *text; /**< The message, empty when none is shown */
    bool warn;  /**< The message is a warning, shown OreFlowConfig.warn_toast instead of
                 *   OreFlowConfig.info_toast */
    float age;  /**< Seconds the message was shown while playing */
});

/** The held actions the C systems read, a singleton input.flecs sets */
ECS_STRUCT(OreActions, {
    ecs_entity_t forward; /**< Walk toward -Z */
    ecs_entity_t back;    /**< Walk toward +Z */
    ecs_entity_t left;    /**< Walk toward -X */
    ecs_entity_t right;   /**< Walk toward +X */
    ecs_entity_t run;     /**< Run at OrePlayerConfig.run_multiplier times the walk speed; held at
                           *   the release of a placement drag it fills the rectangle */
    ecs_entity_t mine;    /**< Mine the target on the hover tile, or demolish the building there */
    ecs_entity_t place;   /**< Place the selected building; its drag (ActionState.drag) tells a
                           *   click from a drag */
});

/** Hit points of a building (on its prefab, copied to every instance), the astronaut or a
 * critter. A building at 0 or below is destroyed.
 */
ECS_STRUCT(OreHealth, {
    float value; /**< Hit points left */
    float max;   /**< Hit points of the undamaged entity */
});

/** Check whether the game is in a state.
 *
 * @param world The world
 * @param state The state
 * @return Whether (OreGameState, state) is on the singleton
 */
bool ore_state_is(
    const ecs_world_t *world,
    OreGameState state);

/** Switch the game to a state.
 *
 * @param world The world or a stage
 * @param state The state
 */
void ore_state_set(
    ecs_world_t *world,
    OreGameState state);

/** Get the pair of a state, for a query term with OreGameState as its source.
 *
 * @param world The world
 * @param state The state
 * @return The pair (OreGameState, state)
 */
ecs_id_t ore_state_pair(
    const ecs_world_t *world,
    OreGameState state);

/** Derive a seed for the current run from the session seed (OreSeed): run k of a session
 * draws from a seed of its own, and every stream of a run is independent.
 *
 * @param world The world
 * @param stream Stream of the run: 0 the C generator, others the scripts (oreelse.seed)
 * @return The seed, never 0
 */
uint64_t ore_seed_get(
    const ecs_world_t *world,
    int32_t stream);

/** Draw the next number of the generator of the run (OreRandom).
 *
 * @param world The world
 * @return A number from 0 up to but not including 1
 */
float ore_random01(
    ecs_world_t *world);

/** Show a one line message at the bottom of the screen, replacing the current one.
 *
 * Warnings last OreFlowConfig.warn_toast seconds of play, other messages
 * OreFlowConfig.info_toast.
 *
 * @param world The world, or the stage of a system
 * @param warn Whether the message is a warning
 * @param fmt printf format of the message
 * @param ... Arguments of the format
 */
void ore_toast(
    ecs_world_t *world,
    bool warn,
    const char *fmt,
    ...);

/** Check whether an action is held.
 *
 * @param world The world
 * @param action The action entity, 0 for none
 * @return Whether the action is down this frame
 */
bool ore_action_down(
    const ecs_world_t *world,
    ecs_entity_t action);

/** Register the game flow: states, clock, blink, toast, cancel() and restart().
 *
 * @param world The world
 */
void ore_flow_import(
    ecs_world_t *world);

#include "player.h"
#include "map.h"
#include "particles.h"
#include "inventory.h"
#include "mining.h"
#include "craft.h"
#include "power.h"
#include "buildings.h"
#include "placement.h"
#include "critters.h"
#include "weapons.h"
#include "rocket.h"
#include "stresstest.h"
#include "look.h"

/** Register the oreelse module.
 *
 * Registers the components, the systems of every area and the script functions
 * oreelse.seed(), oreelse.cancel(), oreelse.restart(), oreelse.cycleQuality(),
 * oreelse.explosion(), oreelse.combust(), oreelse.spawn_critter() and oreelse.corpse().
 *
 * @param world The world
 */
void OreelseImport(
    ecs_world_t *world);

#undef ECS_META_IMPL

#endif
