/**
 * @file rocket.h
 * @brief The rocket: its pad, its parts, the launch and the score, and the import of src/rocket.c,
 * included by game.h.
 */

#ifndef OREELSE_ROCKET_H
#define OREELSE_ROCKET_H

/** Phases of a rocket on the pad, the type of OreRocketState.phase */
ECS_ENUM(OreLaunchPhase, {
    OreLaunchPhaseIdle,     /**< On the pad: parts can be installed, Luminite loaded */
    OreLaunchPhaseIgnition, /**< Launched, the engines fire for OreRocketConfig.ignition_time */
    OreLaunchPhaseAscent    /**< Climbing, OreRocketConfig.launch_accel faster every second */
});

/** The launch pad of a rocket, on the RocketPad prefab and inherited */
ECS_STRUCT(OreLaunchPad, {
    float base_y; /**< Height of the bottom of the rocket above the pad's origin */
});

/** The items a rocket is built from and ships, a singleton launch.flecs sets */
ECS_STRUCT(OreRocketKit, {
    ecs_entity_t engine;       /**< The rocket engine item */
    ecs_entity_t fuel;         /**< The rocket fuel storage item */
    ecs_entity_t cargo;        /**< The rocket cargo bay item */
    ecs_entity_t life_support; /**< The rocket life support item */
    ecs_entity_t luminite;     /**< The Luminite a rocket ships */
    ecs_entity_t flame;        /**< FlameBurst, under the engines through the flight */
    ecs_entity_t smoke;        /**< SmokeBurst, played with every FlameBurst */
    ecs_entity_t clamp;        /**< PadClamp, the template of the clamps of the pad */
});

/** Which part of a rocket an action applies to, a member per part */
ECS_STRUCT(OreRocketParts, {
    bool engine;       /**< A rocket engine */
    bool fuel;         /**< A rocket fuel storage */
    bool cargo;        /**< A rocket cargo bay */
    bool life_support; /**< A rocket life support */
});

/** Constants of the rocket and its launch, a singleton config.flecs sets */
ECS_STRUCT(OreRocketConfig, {
    int32_t cargo_capacity;   /**< Luminite a cargo bay holds */
    int32_t max_cargo_bays;   /**< Cargo bays a rocket takes */
    int32_t max_life_support; /**< Life supports a rocket takes */
    int32_t engines_per_unit; /**< Engines and fuel storages a unit needs */
    float ignition_time;      /**< Seconds the engines fire before the climb */
    float launch_accel;       /**< Units a second the climb speeds up every second */
    float launch_altitude;    /**< Height the rocket arrives at */
    float launch_shake;       /**< Radians the rocket shakes during the ignition */
    float launch_fx_interval; /**< Seconds between two flames and smokes of the flight */
    float clamp_tilt;         /**< Radians the clamps of the pad swing out in flight */
});

/** The rocket on the pad and the score, a singleton run.flecs resets. Modified when a value
 * changes: every frame of a flight, else when a part, the Luminite, the pad or what can be done
 * changes. The UI formats every text from it; launch.flecs keeps the Rocket model in step.
 *
 * A unit is a cargo bay or the life support; a rocket is valid with units,
 * OreRocketConfig.engines_per_unit engines and one fuel storage per unit.
 */
ECS_STRUCT(OreRocketState, {
    ecs_entity_t pad;     /**< The rocket pad, 0 without one */
    OreLaunchPhase phase; /**< Idle on the pad, or the phase of the flight */
    int32_t engines;      /**< Rocket engines installed */
    int32_t fuel;         /**< Rocket fuel storages installed */
    int32_t cargo;        /**< Rocket cargo bays installed */
    int32_t life_support; /**< Rocket life supports installed */
    int32_t loaded;       /**< Luminite in the cargo bays */
    int32_t shipped;      /**< Luminite shipped to orbit in the run, the score */
    int32_t held;         /**< Luminite in the inventory, which the status bar shows */
    bool aboard;          /**< The astronaut rides the rocket: launched with life support */
    int32_t units;        /**< cargo + life_support */
    int32_t capacity;     /**< Luminite the cargo bays hold, OreRocketConfig.cargo_capacity
                           *   per bay */
    bool valid;           /**< The rocket can launch */
    OreRocketParts install;   /**< The part can be installed now */
    OreRocketParts uninstall; /**< The part can be uninstalled now */
    bool load;            /**< Loading would move Luminite into the rocket now */
    bool launch;          /**< The rocket can launch now */
    float x;              /**< X of the bottom of the rocket */
    float y;              /**< Height of the bottom of the rocket, rising in the ascent */
    float z;              /**< Z of the bottom of the rocket */
    float timer;          /**< Seconds of ignition left */
    float speed;          /**< Climbing speed of the ascent in units per second */
    float altitude;       /**< Height climbed in the ascent */
});

/** An item a key applies to, on the actions of the rocket keys (input.flecs) */
ECS_STRUCT(OreItemKey, {
    ecs_entity_t item; /**< Item prefab of the key */
});

/** Check whether the astronaut rides the rocket: it is hidden, cannot move, mine, shoot or
 * regenerate, is invulnerable and no target.
 *
 * @param world The world or a stage
 * @return Whether the astronaut is aboard
 */
bool ore_rocket_aboard(
    const ecs_world_t *world);

/** Register the rocket: the rocket state, the flight and the script functions
 * oreelse.rocket_install(), oreelse.rocket_uninstall(), oreelse.rocket_load(),
 * oreelse.rocket_launch() and oreelse.craft_key().
 *
 * @param world The world
 */
void ore_rocket_import(
    ecs_world_t *world);

#endif
