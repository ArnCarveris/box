/**
 * @file player.h
 * @brief The astronaut: its walk, the camera that follows it and the import of src/player.c,
 * included by game.h.
 */

#ifndef OREELSE_PLAYER_H
#define OREELSE_PLAYER_H

/** Zoom levels of the camera, the size of the arrays of OreZoom */
#define ORE_ZOOM_LEVELS (3)

/** The zoom levels of the camera, the type of cfg.zoom: level i sits height above the
 * astronaut and back behind it, looking at look above it.
 */
ECS_STRUCT(OreZoom, {
    float height[3]; /**< Height of the camera above the ground per level */
    float back[3];   /**< Distance of the camera behind the astronaut along +Z per level */
    float look[3];   /**< Height of the point the camera looks at per level */
});

/** The camera that follows the astronaut, a singleton scene.flecs sets. A restart keeps it,
 * and so the zoom level. Modified when the level or the glide changes.
 */
ECS_STRUCT(OreView, {
    ecs_entity_t camera; /**< Camera entity the view moves */
    ecs_entity_t view;   /**< The world view of the camera, whose cursor ray gives OreHover */
    int32_t level;       /**< Zoom level, 0 to ORE_ZOOM_LEVELS - 1, the wheel steps it */
    float height;        /**< Height of the camera, gliding to the level's; 0 snaps to it */
    float back;          /**< Distance behind the astronaut, gliding to the level's */
    float look;          /**< Height of the look point, gliding to the level's */
});

/** The astronaut the player walks with WASD. Modified when a member changes */
ECS_STRUCT(OrePlayer, {
    bool moving;  /**< A walk key is held while playing */
    bool running; /**< Moving with the run key held */
    float hover;  /**< Height of the jetpack above the ground, its Position.y: it rises to
                   *   cfg.hoverHeight over a tile with a building and falls back to 0 */
    bool airborne; /**< hover is above cfg.airborne, the jetpack fires */
});

/** The astronaut of the run, a singleton run.flecs sets with the astronaut it creates */
ECS_STRUCT(OrePlayerRef, {
    ecs_entity_t entity; /**< The astronaut */
});

/** A limb pivot of a model; its Rotation.x swings with the walk (OreLimbs for the astronaut,
 * OreCritterLimbs for a critter's legs)
 */
ECS_STRUCT(OreLimb, {
    float phase; /**< Offset of the limb in the walk cycle */
    float swing; /**< Largest angle of the swing in radians */
});

/** The walk cycle of the astronaut, the state of its animation (OrePlayerFx), on the astronaut.
 * It comes with OrePlayer and starts at 0 with every run.
 */
ECS_STRUCT(OrePlayerGait, {
    float cycle;  /**< Phase of the walk cycle in radians, from 0 up to 2 PI: it advances the
                   *   astronaut's speed times cfg.stepRate a second while it moves */
    int32_t step; /**< Half of the cycle it is in, floor(cycle / PI): a new half step on the
                   *   ground kicks up FootDust */
});

/** Kill the astronaut, the end of the original's orePlayerDamage: SplatBurst plays
 * cfg.playerSplatLift above it, it falls over (turned cfg.deathPitch about x) and the game is lost.
 * OrePlayerHealth calls it when the astronaut's hit points drop to 0.
 *
 * @param world The world or the stage of a system
 * @param player The astronaut
 */
void ore_player_die(
    ecs_world_t *world,
    ecs_entity_t player);

/** Get the astronaut of the run, OrePlayerRef.
 *
 * @param world The world or a stage
 * @return The astronaut, 0 when there is none or it is gone
 */
ecs_entity_t ore_player(
    const ecs_world_t *world);

/** Register the player: walking, the camera that follows the astronaut and the astronaut's
 * animation (its walk cycle, bob, foot dust, jet plume and limbs).
 *
 * @param world The world
 */
void ore_player_import(
    ecs_world_t *world);

#endif
