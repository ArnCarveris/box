/**
 * @file buildings.h
 * @brief The buildings: their footprints, connectors, animated parts, health bars and repair
 * drones, and the imports of src/buildings.c, src/building_fx.c, src/health_bars.c and
 * src/drones.c, included by game.h.
 */

#ifndef OREELSE_BUILDINGS_H
#define OREELSE_BUILDINGS_H

/** Buildings a slot of a connector rule names, the size of the arrays of OreConnectRule */
#define ORE_RULE_SLOT (4)

/** The footprint of a building, on its prefab and inherited: it covers w columns and h rows from
 * its top left tile (the lowest row and column). 1x1 without it.
 */
ECS_STRUCT(OreFootprint, {
    int32_t w;    /**< Columns it covers */
    int32_t h;    /**< Rows it covers */
    bool deposit; /**< It only goes on tiles with a deposit (the drill); every other building
                   *   only goes on tiles without one */
});

/** The most instances of a building the map holds, on its prefab and inherited */
ECS_STRUCT(OreBuildLimit, {
    int32_t max; /**< Most placed buildings of the prefab, 0 for no limit */
});

/** The drones of a drone pad, on its prefab and inherited: placed, the pad gets count drones as
 * its children, drone b docked at the angle (b + 0.5) * 2 PI / count, radius from its center.
 */
ECS_STRUCT(OreDroneBay, {
    ecs_entity_t drone; /**< Prefab of the drones, RepairDrone */
    int32_t count;      /**< Drones of the pad */
    float radius;       /**< Distance of the bays from the pad's center */
    float dock;         /**< Height of a docked drone above the ground */
    ecs_entity_t cost;  /**< Item the repairs are paid in, Iron */
});

/** States of a repair drone, the type of OreDrone.state */
ECS_ENUM(OreDroneState, {
    OreDroneStateDocked,    /**< Parked over its bay, scanning every OreDroneConfig.drone_scan */
    OreDroneStateFlying,    /**< Flying straight to OreDroneConfig.drone_cruise above its target */
    OreDroneStateRepairing, /**< Within OreDroneConfig.drone_arrive of its target, welding it */
    OreDroneStateReturning  /**< Flying back to its bay, scanning every OreDroneConfig.drone_scan */
});

/** Constants of the repair drones, a singleton config.flecs sets */
ECS_STRUCT(OreDroneConfig, {
    float drone_speed;       /**< Units a second a drone flies */
    float drone_cruise;      /**< Height above the ground a drone cruises at */
    float drone_arrive;      /**< Distance to its goal a drone arrives within */
    float drone_ease;        /**< Distance to its goal a drone slows down within */
    float drone_repair;      /**< Hit points a second a drone repairs */
    float drone_hp_per_iron; /**< Hit points repaired for every Iron spent */
    float drone_scan;        /**< Seconds between two target searches of an idle drone */
    float drone_turn;        /**< Most radians a second a drone turns */
    float drone_bob;         /**< Height a welding drone bobs up and down */
    float drone_bob_rate;    /**< Radians of the bob phase a second */
    float drone_rotor;       /**< Radians a second the rotors spin in flight */
    float drone_spin_up;     /**< Factor of drone_rotor a second the rotors gain or lose */
});

/** A repair drone of a drone pad, on the instance: a child of the pad, so it goes with it. Its
 * Position is relative to the pad. Drones have no health: critters never target them.
 */
ECS_STRUCT(OreDrone, {
    ecs_entity_t pad;    /**< The pad, its parent */
    ecs_entity_t target; /**< Building it repairs, 0 for none; no other drone of its pad's */
    OreDroneState state; /**< What it does */
    int32_t bay;         /**< Its bay, 0 to OreDroneBay.count - 1 */
    float scan;          /**< Seconds to the next look for a target while docked or returning */
    float credit;        /**< Hit points welded not yet paid for, kept between targets */
    float phase;         /**< Phase of the bob of the weld in radians */
});

/** A rotor of a drone, on its part in RepairDrone: OreDroneRotors moves the speed of its
 * OreSpinner toward OreDroneConfig.drone_rotor times dir in flight and toward 0 docked
 */
ECS_STRUCT(OreDroneRotor, {
    float dir; /**< 1 for a rotor that spins one way, -1 for one that spins the other way */
});

/** Marks the weld of a drone, its part in RepairDrone where the WeldSparks play while the drone
 * repairs
 */
extern ECS_TAG_DECLARE(OreDroneWeld);

/** The work of a placed building, added with OreBuilding, which its animated parts, work lights
 * and status lamps read: OreWorkRates computes it while playing and marks it changed only when
 * it changes.
 */
ECS_STRUCT(OreWorkRate, {
    float value;   /**< The original's oreWorkRate: 0 for a starved consumer, a drill that does
                    *   not mine and an idle crafter, else the multiplier of its category, 1
                    *   without one */
    int32_t level; /**< Level of its category, -1 without one */
    bool starved;  /**< It draws power in a blackout */
});

/** A part of a building that spins about its y while the building works, the original's Spinner
 * (the factory's roller drums and flywheels, the drill's bit). Its Rotation.y advances speed
 * times the work rate of the building a second; it stops where it is when the rate is 0.
 */
ECS_STRUCT(OreSpinner, {
    float speed;        /**< Radians a second at work rate 1 */
});

/** A part of a building that strokes while the building works, the original's Piston (the
 * factory's ram, the drill's carriage and slider).
 *
 * Its phase advances speed times the work rate of the building a second and the part sits at
 * rest - travel * (0.5 - 0.5 * cos(phase)) along y, or z for a slide.
 *
 * At the bottom of every stroke (phase crossing PI) burst and spark play impact above the part.
 */
ECS_STRUCT(OrePiston, {
    float rest;         /**< Position of the part at the top of the stroke */
    float travel;       /**< Length of the stroke */
    float speed;        /**< Radians of the phase a second at work rate 1 */
    float phase;        /**< Phase of the stroke in radians, 0 at rest */
    float impact;       /**< Height of the plays at the bottom of the stroke above the part */
    ecs_entity_t burst; /**< One shot effect played at the bottom of the stroke, 0 for none */
    ecs_entity_t spark; /**< Second one shot effect played with it, 0 for none */
    bool slide;         /**< The part moves along z instead of y */
});

/** A part of a building that shakes up and down while the building works, the original's Shake
 * (the drill's bit): rest + amplitude * (0.7 + 0.3 * sin(0.37 * phase)) * sin(phase) along y,
 * back at rest when the work rate is 0.
 */
ECS_STRUCT(OreShake, {
    float amplitude;    /**< Height of the shake */
    float frequency;    /**< Shakes a second at work rate 1 */
    float phase;        /**< Phase of the shake in radians */
    float rest;         /**< Position.y of the part at rest, taken when it first runs */
    bool ready;         /**< rest was taken */
});

/** A vent of a building that puffs a one shot effect at a beat while the building works, the
 * original's Vent (the factory's smoke stacks): the timer counts down by the work rate and at 0
 * the burst plays at the vent and the timer starts again from interval.
 */
ECS_STRUCT(OreVent, {
    float interval;     /**< Seconds between two puffs at work rate 1, 0.5 for 0 or less */
    float timer;        /**< Seconds to the next puff at work rate 1 */
    ecs_entity_t burst; /**< The one shot effect, SmokePuff */
});

/** An emitter of a building that plays while the building works, the original's WorkEmitter
 * (the factory's vent steam, the drill's dust): OreWorkEmitters plays its ParticlePlayback while
 * the work rate is above 0 and stops it otherwise.
 */
extern ECS_TAG_DECLARE(OreWorkEmitter);

/** Constants of the lamps of the buildings, a singleton config.flecs sets */
ECS_STRUCT(OreLampConfig, {
    float status_lamp_light; /**< Intensity of the point light of a lit status lamp */
    float status_lamp_range; /**< Range of the point light of a status lamp */
    float work_light_rate;   /**< Fraction of the distance to its level a work light covers per
                              *   second */
});

/** An emissive part of a building that glows while the building works, the original's
 * WorkLight (the factory's hot plate and work glow, the bulbs of the work lamps).
 *
 * Its level eases toward 1 while the building works (or has power, with power) and toward 0
 * hold seconds after it stops, at OreLampConfig.work_light_rate; a blackout kills it at once. A
 * blinking light (blink above 0) snaps to its level and blinks blink times the work rate a
 * second.
 *
 * Its Emissive strength is off + (on - off) * level and its PointLight light * level, the share
 * pulse of it following the stroke of the building's piston.
 */
ECS_STRUCT(OreWorkLight, {
    float on;            /**< Emissive strength while lit */
    float off;           /**< Emissive strength while dark */
    float blink;         /**< Blinks a second at work rate 1, 0 for a steady light */
    float light;         /**< Intensity of its point light while lit */
    float pulse;         /**< Share of the point light that follows the stroke of the piston */
    float hold;          /**< Seconds it stays lit after the work stops */
    float hot;           /**< Seconds of hold left */
    float level;         /**< How lit it is, 0 to 1 */
    ecs_entity_t piston; /**< The piston of the building the pulse follows, 0 until found */
    bool power;          /**< It lights while the building has power, working or not */
});

/** A placed building, on the instance: its footprint starts at (row, col), every tile of it maps
 * to the building in the tile grid of OreMap while it is set. Its Position is the center of the
 * footprint.
 */
ECS_STRUCT(OreBuilding, {
    int32_t row; /**< Row of its top left tile */
    int32_t col; /**< Column of its top left tile */
});

/** The model box of a building (on its prefab) or the astronaut (from its Astronaut template),
 * its health bar's anchor: centered, up from 0 */
ECS_STRUCT(OreModelBox, {
    float w; /**< Width along x */
    float d; /**< Depth along z */
    float h; /**< Height above the ground */
});

/** Constants of the health bars (etc/ui/health_bar.flecs), a singleton config.flecs sets */
ECS_STRUCT(OreHealthBarConfig, {
    float hp_bar_height;    /**< Height of a bar in pixels */
    float hp_bar_margin;    /**< Pixels above the projection of the building's model box */
    float hp_bar_min_width; /**< Narrowest bar shown in pixels */
    rgba hp_bar_back;       /**< Color of the plate */
    rgba hp_bar_edge;       /**< Color of the edge of the plate */
    Rgb hp_bar_full;        /**< Color of the fill at full health */
    Rgb hp_bar_mid;         /**< Color of the fill at half health */
    Rgb hp_bar_low;         /**< Color of the fill without health */
});

/** The HealthBar of a building or the astronaut (0 while undamaged), deleted with it through
 * (OreBarOf, owner) */
ECS_STRUCT(OreHealthBar, {
    ecs_entity_t bar; /**< The bar, 0 for none */
    float frac;       /**< Fraction of the health the bar shows */
});

/** The health bars' UI scene, between the world view and the HUD, shown while playing */
ECS_STRUCT(OreHealthBars, {
    ecs_entity_t bar;    /**< The HealthBar template */
    ecs_entity_t root;   /**< Parent of the bars, in the scene of the bars */
    ecs_entity_t view;   /**< View of the scene of the bars */
    ecs_entity_t camera; /**< Camera of the view of the bars */
    ecs_entity_t world;  /**< World view the bars project their buildings through */
});

/** An auto tiling rule of rules.flecs, the BuildingRule2x1 of the original: out joins two
 * buildings on orthogonally neighboring tiles.
 *
 * A slot names the buildings it accepts, 0 after the last; an empty slot accepts any tile. left
 * and right match a pair in a row, top and bottom one in a column; with rotate the pair matches
 * swapped too, and a rule with only left and right also matches a column, turned by PI / 2.
 */
ECS_STRUCT(OreConnectRule, {
    ecs_entity_t left[4];   /**< Buildings of the west tile of a pair in a row */
    ecs_entity_t right[4];  /**< Buildings of the east tile of a pair in a row */
    ecs_entity_t top[4];    /**< Buildings of the north tile of a pair in a column */
    ecs_entity_t bottom[4]; /**< Buildings of the south tile of a pair in a column */
    ecs_entity_t out;       /**< Prefab of the connector placed on the shared edge */
    bool rotate;            /**< The rule matches either order and turns for a column */
});

/** Marks the root of a ghost, the translucent preview of a building: the parts below it draw
 * without emission (OreGhostDim)
 */
extern ECS_TAG_DECLARE(OreGhost);

/** Relationship of a health bar to its building: deleting the building deletes the bar */
extern ECS_TAG_DECLARE(OreBarOf);

/** Get the footprint of a building or its prefab, 1x1 without OreFootprint.
 *
 * @param world The world or a stage
 * @param building The building or its prefab
 * @param w Receives the columns it covers
 * @param h Receives the rows it covers
 */
void ore_footprint(
    const ecs_world_t *world,
    ecs_entity_t building,
    int32_t *w,
    int32_t *h);

/** Get the building prefab of a placed building, its IsA target with OreFootprint or OreItem.
 *
 * @param world The world or a stage
 * @param building The building
 * @return The prefab, 0 for none
 */
ecs_entity_t ore_building_prefab(
    const ecs_world_t *world,
    ecs_entity_t building);

/** Place a building: an instance of its prefab under the root of OrePlacement, with its
 * footprint from (row, col) registered in the tile grid. Nothing is checked or spent.
 *
 * @param world The world or a stage
 * @param prefab The building prefab
 * @param row Row of the top left tile
 * @param col Column of the top left tile
 * @return The building
 */
ecs_entity_t ore_building_place(
    ecs_world_t *world,
    ecs_entity_t prefab,
    int32_t row,
    int32_t col);

/** Demolish a building into the inventory: an undamaged one as its item, a damaged one as the
 * salvage of its recipe at its health. Refused with a warning when the inventory has no room,
 * else the building is deleted.
 *
 * @param world The world or the stage of a system
 * @param building The building
 * @return Whether the building was demolished
 */
bool ore_building_demolish(
    ecs_world_t *world,
    ecs_entity_t building);

/** Place, keep or remove the connectors of the edges of tiles whose cells changed by the rules
 * of rules.flecs, under the run's root of OrePlacement. A connector registers in the tile grid
 * with an OreTile in the LinkEast or LinkSouth layer.
 *
 * @param world The world or a stage
 * @param map The tile grid
 * @param grid The grid of cfg
 * @param tiles The tiles, row major indices
 * @param count Number of tiles
 */
void ore_connectors_sync(
    ecs_world_t *world,
    OreMap *map,
    const OreMapConfig *grid,
    const int32_t *tiles,
    int32_t count);

/** Register the buildings: their registration in the tile grid, the connectors of the rules,
 * destroyed buildings and the look of the ghosts.
 *
 * @param world The world
 */
void ore_buildings_import(
    ecs_world_t *world);

/** Register the health bars: one per damaged building and over the damaged astronaut, its
 * fraction kept in step with the HP.
 *
 * @param world The world
 */
void ore_health_bars_import(
    ecs_world_t *world);

/** Register the buildings' animation and lights: the spinners, pistons, shakes, vents, work
 * emitters and work lights, driven by the work rate of their building.
 *
 * @param world The world
 */
void ore_building_fx_import(
    ecs_world_t *world);

/** Register the repair drones: the drones a placed drone pad parks and the system that flies
 * them to the damaged buildings and welds them, paid from the inventory.
 *
 * @param world The world
 */
void ore_drones_import(
    ecs_world_t *world);

#endif
