/**
 * @file critters.h
 * @brief The critters: the waves that spawn them, their attacks, moves, deaths and corpses, the
 * spatial index and the imports of src/critters.c and src/critter_fx.c, included by game.h.
 */

#ifndef OREELSE_CRITTERS_H
#define OREELSE_CRITTERS_H

/** Tiers of critters the waves spawn, the size of the arrays of OreArsenal, OreWaveMix and
 * OreWaveState.spawn: mite, skitter, brute and behemoth
 */
#define ORE_WAVE_TIERS (4)

/** Neighbors a critter keeps for the crowd separation, the most of
 * OreCritterConfig.crowd_neighbors
 */
#define ORE_CROWD_NEAR (12)

/** Walking speed of a critter in units per second, on its prefab and copied */
ECS_STRUCT(OreSpeed, {
    float value; /**< Units per second */
});

/** Damage of a critter, on its prefab and copied: per second, applied as value * dt while its
 * target is in range. Also the damage of a weapon (on a turret prefab and the astronaut, copied):
 * per shot, per second for a beam; and of a projectile, set when it is fired.
 */
ECS_STRUCT(OreDamage, {
    float value; /**< Hit points per second, or per shot of a weapon that fires projectiles */
});

/** Attack range of a critter, on its prefab and copied: the XZ distance between the centers of
 * the critter and its target at which it attacks. Also the range of a weapon (on a turret prefab
 * and the astronaut, copied): it targets the critters within it on XZ.
 */
ECS_STRUCT(OreRange, {
    float value; /**< Units */
});

/** Body radius of a critter, on its prefab and copied: the crowd separation keeps two critters
 * the sum of their radii apart, and its mass is radius squared
 */
ECS_STRUCT(OreRadius, {
    float value; /**< Units */
});

/** What a critter costs a wave, on its prefab and inherited */
ECS_STRUCT(OreWaveTier, {
    float cost;   /**< Budget a critter of the tier takes */
    int32_t wave; /**< First wave that can spawn the tier */
});

/** The walk of a critter, on its prefab and inherited: its walk cycle advances step radians per
 * unit walked and its body bobs up to bob units over it (OreCritterFx)
 */
ECS_STRUCT(OreGait, {
    float step; /**< Radians of the walk cycle per unit walked */
    float bob;  /**< Height of the bob in units, |sin(anim)| * bob */
});

/** The effect a critter dies in, on its prefab and inherited: ore_combust plays it at the
 * critter's radius; a critter without one, or with burst 0, dies in OreArsenal.splat
 */
ECS_STRUCT(OreDeathBurst, {
    ecs_entity_t burst; /**< The effect template, CombustBurst, 0 for the splat */
});

/** The critter prefabs of the tiers and the effects of their deaths, a singleton oreelse.flecs
 * sets: Mite, Skitter, Brute and Behemoth, in the order of the tiers of OreWaveMix and
 * OreWaveState.spawn
 */
ECS_STRUCT(OreArsenal, {
    ecs_entity_t critters[4]; /**< Prefab of every tier */
    ecs_entity_t splat;       /**< Effect of a death without OreDeathBurst, SplatBurst */
    ecs_entity_t embers;      /**< Template that smolders on a corpse, CorpseEmbers */
});

/** A share of every tier, the type of the style mixes of OreWaveConfig */
ECS_STRUCT(OreWaveMix, {
    float tier[4]; /**< Share of the tier in the wave's budget */
});

/** Constants of the waves, a singleton config.flecs sets */
ECS_STRUCT(OreWaveConfig, {
    float first_wave_at;       /**< Seconds into the run the first wave starts */
    float wave_gap;            /**< Seconds from the last spawn of a wave to the next wave */
    float wave_budget_base;    /**< Budget of the first wave */
    float wave_budget_growth;  /**< Factor of the budget of every next wave */
    int32_t wave_unit_cap;     /**< Most critters of a wave */
    int32_t wave_behemoth_cap; /**< Most behemoths of a wave */
    float swarm_chance;        /**< Chance of a swarm wave */
    float elite_chance;        /**< Chance of an elite wave */
    OreWaveMix mixed_mix;      /**< Shares of the tiers of a mixed wave */
    OreWaveMix swarm_mix;      /**< Shares of the tiers of a swarm wave */
    OreWaveMix elite_mix;      /**< Shares of the tiers of an elite wave */
    float spawn_stagger;       /**< Most seconds between two spawns of a wave */
    float spawn_window;        /**< Seconds all spawns of a wave fit in */
    float edge_inset;          /**< Distance inside the edge tiles critters spawn at */
    float edge_spawn_jitter;   /**< Most distance a spawn is off on both axes */
});

/** Constants of the critters' behavior, their crowd separation and their corpses, a singleton
 * config.flecs sets
 */
ECS_STRUCT(OreCritterConfig, {
    float aggro_range;          /**< A critter goes for the astronaut within this range */
    float retarget_interval;    /**< Mean seconds between two target searches */
    float critter_jitter;       /**< Factor of the heading jitter of a critter's walk */
    float wall_probe;           /**< Distance ahead a building becomes the target */
    float crowd_cell;           /**< Edge of a cell of the critter spatial index */
    float crowd_push;           /**< Factor of dt of the push of the separation */
    float crowd_max_speed;      /**< Factor of dt of the longest push */
    int32_t crowd_neighbors;    /**< Most overlapping pairs a critter keeps */
    int32_t crowd_bucket;       /**< Most critters of a cell looked at */
    float critter_waddle;       /**< Radians a critter waddles about z */
    float critter_attack_swing; /**< Share of the swing of the legs while attacking */
    float splat_lift;           /**< Height above the feet a splat plays at */
    float corpse_time;          /**< Seconds a corpse lies before it sinks */
    float corpse_sink;          /**< Units a second a corpse sinks */
    int32_t corpse_cap;         /**< Most corpses, the oldest goes first */
    float corpse_tip;           /**< Radians a corpse is tipped about x */
    float corpse_tip_jitter;    /**< Most radians added to the tip */
    float corpse_roll;          /**< Range of the radians a corpse is rolled about z */
    float corpse_squash;        /**< Share of its height a corpse keeps */
    Tint corpse_color;          /**< Tint of the charred corpse */
});

/** Styles of a wave, one draw per wave: the mix of tiers its budget is spent on */
ECS_ENUM(OreWaveStyle, {
    OreWaveStyleMixed, /**< Every tier alike, OreWaveConfig.mixed_mix */
    OreWaveStyleSwarm, /**< Mostly mites, OreWaveConfig.swarm_mix */
    OreWaveStyleElite  /**< Mostly brutes and behemoths, OreWaveConfig.elite_mix */
});

/** The waves of a run, a singleton run.flecs resets. Modified every frame of play, the HUD
 * shows the wave, frac and kills.
 */
ECS_STRUCT(OreWaveState, {
    ecs_entity_t root;   /**< Parent of the critters, an entity of the run, so a restart
                          *   deletes them */
    int32_t wave;        /**< The last wave that started, 0 before the first */
    float timer;         /**< Seconds to the next wave, counted down only while left is 0 */
    float gap;           /**< Seconds the timer started from: OreWaveConfig.first_wave_at,
                          *   then OreWaveConfig.wave_gap */
    float frac;          /**< Part of the gap to the next wave that passed, 1 - timer / gap,
                          *   1 while a wave spawns */
    int32_t left;        /**< Critters of the wave still to spawn */
    int32_t spawn[4];    /**< Critters of every tier still to spawn */
    float spawn_timer;   /**< Seconds to the next spawn of the wave */
    float stagger;       /**< Seconds between two spawns of the wave */
    float budget;        /**< Budget of the last wave */
    OreWaveStyle style;  /**< Style of the last wave */
    int32_t side;        /**< Side of the map the last critter spawned on: 0 north, 1 south,
                          *   2 west, 3 east, -1 for none */
    int32_t kills;       /**< Critters killed in the run */
});

/** A critter of a wave, on the instance: the instance of a critter prefab that walks to its
 * target and chews it. Its OreTarget and OreVelocity come with it.
 */
ECS_STRUCT(OreCritter, {
    float retarget;  /**< Seconds to the next acquisition of a target */
    float jitter;    /**< Heading jitter from -1 to 1, drawn at the spawn: the critter walks
                      *   jitter * OreCritterConfig.critter_jitter radians off the direction to
                      *   its goal */
    bool attacking;  /**< Its target is in range and it chews it */
    float anim;      /**< Phase of the walk cycle in radians, drawn from U(0, 2 PI) at the spawn
                      *   and advanced while it walks (OreCritterFx) */
});

/** A dead critter's corpse, on the corpse: an instance of the critter's prefab that is no critter
 * (no OreCritter, so no AI, no target, no separation and not in OreCritterIndex), tipped over and
 * charred, with the CorpseEmbers on it.
 *
 * It lies OreCritterConfig.corpse_time seconds of play, sinks at OreCritterConfig.corpse_sink
 * units a second and is deleted depth below the ground; at most OreCritterConfig.corpse_cap
 * corpses, the oldest goes first (OreCorpses).
 */
ECS_STRUCT(OreCorpse, {
    float age;   /**< Seconds of play since the critter died */
    float depth; /**< Depth below the ground at which it is deleted, 2 r + 1 of its radius r */
});

/** What a critter goes for: the astronaut or a building */
ECS_STRUCT(OreTarget, {
    ecs_entity_t value; /**< The target, 0 for none */
});

/** Velocity of a critter on the ground in units per second, 0 while it attacks: the gun turret
 * leads its shots with it
 */
ECS_STRUCT(OreVelocity, {
    float x; /**< Along X */
    float z; /**< Along Z */
});

/** The time since the astronaut was last hurt, on the astronaut: after
 * OreCombatConfig.player_regen_delay seconds it regenerates OreCombatConfig.player_regen hit
 * points a second
 */
ECS_STRUCT(OreHurt, {
    float since; /**< Seconds of play since the last damage */
});

/** The critter spatial index, a singleton: the critters with hit points left in a uniform grid of
 * cells of OreCritterConfig.crowd_cell over the map. OreCrowd rebuilds it every frame of play
 * after the separation, so the systems after it find critters near a point (ore_critter_each).
 */
ECS_STRUCT(OreCritterIndex, {
    int32_t count;          /**< Critters indexed */
    int32_t dim_x;          /**< Cells along X */
    int32_t dim_z;          /**< Cells along Z */
    float cell;             /**< Edge of a cell, OreCritterConfig.crowd_cell */
    float x0;               /**< X of the west edge of the map, the first cell */
    float z0;               /**< Z of the north edge of the map, the first cell */
ECS_PRIVATE                 /**< The cells are not reflected */
    ecs_entity_t *entities; /**< Critter of every slot */
    float *x;               /**< X of every slot */
    float *z;               /**< Z of every slot */
    float *r;               /**< Radius of every slot */
    float *px;              /**< Push of the separation along X of every slot */
    float *pz;              /**< Push of the separation along Z of every slot */
    Position **pos;         /**< Position of the critter of every slot, valid within OreCrowd */
    int32_t *cell_of;       /**< Cell of every slot, row major */
    int32_t *order;         /**< Slots sorted by cell */
    int32_t *start;         /**< First entry of order of every cell, and the end after the last */
    int32_t cap;            /**< Slots allocated */
    int32_t cells;          /**< Entries of start allocated */
});

/** Spawn a critter: an instance of its prefab under the root of OreWaveState at full health,
 * without a target, its retarget timer at OreCritterConfig.retarget_interval * U(0, 1), its
 * heading jitter drawn from U(-1, 1) and its walk cycle from U(0, 2 PI).
 *
 * @param world The world or a stage
 * @param prefab The critter prefab (Mite, Skitter, Brute, Behemoth)
 * @param x X of the critter
 * @param z Z of the critter
 * @return The critter, 0 when the prefab is no critter
 */
ecs_entity_t ore_critter_spawn(
    ecs_world_t *world,
    ecs_entity_t prefab,
    float x,
    float z);

/** Kill a critter: the kill counter of OreWaveState goes up, its death plays and leaves its corpse
 * (ore_critter_remains) and the critter is deleted. The one place a critter dies,
 * OreCritterDeath calls it for the critters at 0 hit points or below.
 *
 * @param world The world or the stage of a system
 * @param critter The critter
 */
void ore_critter_kill(
    ecs_world_t *world,
    ecs_entity_t critter);

/** Play the death of a critter and leave its corpse (ore_corpse_spawn), the original's
 * oreDamageCritter at 0 hit points: its OreDeathBurst at its position and radius (ore_combust),
 * or OreArsenal.splat OreCritterConfig.splat_lift above it without one. ore_critter_kill deletes
 * it after.
 *
 * @param world The world or the stage of a system
 * @param critter The critter
 */
void ore_critter_remains(
    ecs_world_t *world,
    ecs_entity_t critter);

/** Lay the corpse of a critter: a new instance of its prefab with OreCorpse under the root of
 * OreWaveState, on the ground, tipped over in the original's pose turned by the critter's heading,
 * squashed to OreCritterConfig.corpse_squash and charred with the Tint
 * OreCritterConfig.corpse_color (OreCorpseChar).
 *
 * An instance of OreArsenal.embers on it is scaled by its radius. Nothing is laid when
 * OreCritterConfig.corpse_time is 0 or less.
 *
 * @param world The world or the stage of a system
 * @param prefab The critter prefab
 * @param x X of the corpse
 * @param z Z of the corpse
 * @param yaw Heading of the critter, its Rotation.y
 * @return The corpse, 0 for none
 */
ecs_entity_t ore_corpse_spawn(
    ecs_world_t *world,
    ecs_entity_t prefab,
    float x,
    float z,
    float yaw);

/** Visit a critter of the spatial index, see ore_critter_each.
 *
 * @param ctx The context of the caller
 * @param critter The critter
 * @param d2 Its squared distance to the point on XZ
 */
typedef void (*ore_critter_visit_t)(
    void *ctx,
    ecs_entity_t critter,
    float d2);

/** Visit every critter of the spatial index within a range of a point on the ground, distance
 * range included. The index holds the critters that had hit points left when it was rebuilt;
 * the visitor checks their health when damage since then matters.
 *
 * @param index The index, OreCrowd rebuilt it this frame
 * @param x X of the point
 * @param z Z of the point
 * @param range Largest distance on XZ
 * @param visit Called for every critter within range
 * @param ctx Passed to visit
 */
void ore_critter_each(
    const OreCritterIndex *index,
    float x,
    float z,
    float range,
    ore_critter_visit_t visit,
    void *ctx);

/** Register the critters: the waves that spawn them, their targets, attacks and moves, the
 * crowd separation and the spatial index, their deaths, the astronaut's health and its regen,
 * and the script function oreelse.spawn_critter(prefab, x, z).
 *
 * @param world The world
 */
void ore_critters_import(
    ecs_world_t *world);

/** Register the critters' animation, deaths and corpses: the walk, bob and waddle, the legs,
 * the corpses' char, aging, sinking and cap, and the script function oreelse.corpse(prefab,
 * position, yaw).
 *
 * @param world The world
 */
void ore_critter_fx_import(
    ecs_world_t *world);

#endif
