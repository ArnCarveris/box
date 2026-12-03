/**
 * @file mining.h
 * @brief Mining: the swing at a deposit or a building, its tile markers and the import of
 * src/mining.c, included by game.h.
 */

#ifndef OREELSE_MINING_H
#define OREELSE_MINING_H

/** The mining of the astronaut: the target of the swing and its progress, which the HUD shows.
 * Modified when the progress or the target changes.
 */
ECS_STRUCT(OreMining, {
    ecs_entity_t target; /**< Entity the swing is keyed to, 0 for none */
    float left;          /**< Seconds left of the swing */
    float progress;      /**< Progress of the swing from 0 to 1, 1 - left / time */
});

/** The tile markers of mining, a singleton oreelse.flecs sets: an instance of each marker
 * prefab, disabled while it is not shown.
 */
ECS_STRUCT(OreMineMarker, {
    ecs_entity_t good; /**< The TileMarker, shown on a target in reach */
    ecs_entity_t bad;  /**< The TileMarkerBad, shown on a target out of reach */
});

/** Show a tile marker at a position or hide it; it is only written when that changes.
 *
 * @param world The world
 * @param stage The stage of the system
 * @param marker The marker entity, 0 for none
 * @param show Whether to show it
 * @param x X of the tile center
 * @param y Height of the marker
 * @param z Z of the tile center
 */
void ore_marker_show(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t marker,
    bool show,
    float x,
    float y,
    float z);

/** Constants of mining, a singleton config.flecs sets */
ECS_STRUCT(OreMiningConfig, {
    float doze_time;         /**< Seconds a swing at a building takes to demolish it */
    int32_t deposit_amount;  /**< Ore of a new deposit, its amount and its capacity */
    float deposit_scale_min; /**< Scale of an empty deposit */
    float mine_burst_y;      /**< Height above a deposit MineBurst plays at every yield */
    float deposit_poof_y;    /**< Height above a used up deposit PoofBurst plays at */
    float demolish_poof_y;   /**< Height above the tile of a demolished building PoofBurst plays
                              *   at */
});

/** Mine 1 off a deposit into the inventory: at 0 the deposit is deleted. When its item is a
 * new kind and the inventory is full nothing is mined and the full warning shows.
 *
 * Every yield plays MineBurst OreMiningConfig.mine_burst_y above it and shrinks it to
 * OreMiningConfig.deposit_scale_min + (1 - OreMiningConfig.deposit_scale_min) * amount /
 * capacity; at 0 PoofBurst plays OreMiningConfig.deposit_poof_y above it.
 *
 * @param world The world or the stage of a system
 * @param deposit The deposit
 * @return Whether the deposit is still there to mine, false once it is deleted or gone
 */
bool ore_deposit_mine(
    ecs_world_t *world,
    ecs_entity_t deposit);

/** Hide the tile markers of mining when the game leaves play: like the original's markers,
 * which it drew every frame of play, they do not stay on the pause or end screens.
 *
 * @param world The world
 */
void ore_mining_hide(
    ecs_world_t *world);

/** Register mining: the swing at the deposit or the building on the hover tile and its
 * marker.
 *
 * @param world The world
 */
void ore_mining_import(
    ecs_world_t *world);

#endif
