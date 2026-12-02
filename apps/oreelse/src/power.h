/**
 * @file power.h
 * @brief Power: production, demand and the allocation of the categories, the drills, the factories,
 * the status lamps and the import of src/power.c, included by game.h.
 */

#ifndef OREELSE_POWER_H
#define OREELSE_POWER_H

/** Categories of the power allocation (OrePowerKind), the size of OrePowerAlloc.level */
#define ORE_POWER_KINDS (3)

/** Levels of a category of the power allocation, the bars of its column */
#define ORE_POWER_LEVELS (4)

/** Constants of the power, a singleton config.flecs sets */
ECS_STRUCT(OrePowerConfig, {
    int32_t power_bars; /**< Most bars of the allocation in total */
    float power_step;   /**< Multiplier of a level of a category */
    float drill_speed;  /**< Mining time a drill adds a second at multiplier 1 */
});

/** Power a building draws all the time it stands, on its prefab and inherited (OrePower) */
ECS_STRUCT(OrePowerConsumer, {
    float watts; /**< Watts it draws */
});

/** Power a building generates, on its prefab and inherited (OrePower) */
ECS_STRUCT(OrePowerProducer, {
    float watts; /**< Watts it generates */
});

/** Categories of the power allocation, the type of OrePowerCategory.kind */
ECS_ENUM(OrePowerKind, {
    OrePowerKindMining,      /**< Drills */
    OrePowerKindWeapons,     /**< Turrets */
    OrePowerKindConstruction /**< Factories */
});

/** The power category of a building, on its prefab and inherited (OrePower) */
ECS_STRUCT(OrePowerCategory, {
    OrePowerKind kind; /**< Category its power comes out of */
});

/** The power allocation, a singleton run.flecs sets to [2, 2, 2]: the level of every category,
 * 0 to ORE_POWER_LEVELS, at most OrePowerConfig.power_bars in total. Modified when a level changes.
 */
ECS_STRUCT(OrePowerAlloc, {
    int32_t level[3]; /**< Level of Mining, Weapons and Construction, indexed by OrePowerKind */
});

/** The power of the base, a singleton run.flecs resets, for the HUD and the systems that stop
 * in a blackout. Modified when a value changes.
 */
ECS_STRUCT(OrePowerState, {
    float production; /**< Watts the producers generate */
    float demand;     /**< Watts of the consumers times the bars assigned /
                       *   OrePowerConfig.power_bars */
    float ratio;      /**< production / demand capped at 1, 1 without demand */
    bool blackout;    /**< demand above 0 and production below it: every consumer stops */
});

/** The mining of a drill, on its prefab and copied to every instance */
ECS_STRUCT(OreDrill, {
    float timer;  /**< Seconds of mining toward the next ore, kept through a blackout */
    bool running; /**< It mines: a live deposit on its tile, power and Mining above 0 */
});

/** A building that is a worker of the order book (the factory), on its prefab and inherited:
 * placed, it gets an OreCrafter of speed times the multiplier of its category.
 */
ECS_STRUCT(OreWorker, {
    float speed; /**< Speed of its crafter at multiplier 1 */
});

/** The bulb of a status lamp, which the Light template (etc/props/light.flecs) sets with the
 * colors of its props: OrePower colors it by the power of the building it is part of.
 */
ECS_STRUCT(OreStatusLamp, {
    Rgb live;            /**< Color at level 3 and 4, and without a category */
    Rgb dead;            /**< Color in a blackout (a consumer) or at level 0 */
    Rgb warn;            /**< Color at level 1 */
    Rgb ok;              /**< Color at level 2 */
    float strength;      /**< Emissive strength while lit */
    float light;         /**< Intensity of the bulb's point light while lit */
});

/** Get the level of a power category.
 *
 * @param alloc The allocation, NULL for none
 * @param cat The category of a building, NULL for none
 * @return The level, -1 without a category or allocation
 */
int32_t ore_power_kind_level(
    const OrePowerAlloc *alloc,
    const OrePowerCategory *cat);

/** Get the multiplier of a power category: its level times step. A system over many
 * buildings reads OrePowerAlloc and OrePowerConfig.power_step once.
 *
 * @param alloc The allocation, NULL for none
 * @param cat The category of a building, NULL for none
 * @param step Multiplier of a level, OrePowerConfig.power_step
 * @return The level times step, 1 without a category, 0 at level 0
 */
float ore_power_kind_mul(
    const OrePowerAlloc *alloc,
    const OrePowerCategory *cat,
    float step);

/** Get the category of the entity of a row of a field matched on the entity or its prefab.
 *
 * @param it The iterator
 * @param index Index of the optional OrePowerCategory field
 * @param row Row of the entity
 * @return The category, NULL for none
 */
const OrePowerCategory* ore_power_field_category(
    ecs_iter_t *it,
    int8_t index,
    int32_t row);

/** Click bar level of the column of a category: the topmost lit bar steps the category down
 * one level, any other sets it to level, an increase capped by the free bars. When nothing can
 * be raised the warning that the bars are all assigned shows.
 *
 * @param world The world
 * @param kind The category, an OrePowerKind
 * @param level The bar clicked, 1 to ORE_POWER_LEVELS
 * @return Whether the level of the category changed
 */
bool ore_power_set(
    ecs_world_t *world,
    int32_t kind,
    int32_t level);

/** Register power: production, demand and the blackout, the drills, the factories' crafters,
 * the status lamps and the script function oreelse.power_set(category, level).
 *
 * @param world The world
 */
void ore_power_import(
    ecs_world_t *world);

#endif
