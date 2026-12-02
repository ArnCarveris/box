/**
 * @file placement.h
 * @brief Placement: the selection, the click and drag placement, its preview and the import of
 * src/placement.c, included by game.h.
 */

#ifndef OREELSE_PLACEMENT_H
#define OREELSE_PLACEMENT_H

/** Cells a placement drag covers at most, the most OrePlacementConfig.drag_max */
#define ORE_DRAG_MAX (64)

/** Constants of placement, a singleton config.flecs sets */
ECS_STRUCT(OrePlacementConfig, {
    int32_t drag_max;       /**< Cells a drag covers at most, up to ORE_DRAG_MAX */
    float preview_marker_y; /**< Height of the tile markers of the preview */
    float ghost_y;          /**< Height of a ghost of the preview */
    float ghost_scale;      /**< Scale of a ghost */
    Tint ghost_good;        /**< Tint of a ghost on a cell that can be placed */
    Tint ghost_bad;         /**< Tint of a ghost on a cell that cannot */
    float ghost_opacity;    /**< Opacity of a ghost */
    float place_poof_y;     /**< Height above the center of its footprint a placed building's
                             *   PoofBurst plays at */
});

/** Placement, a singleton run.flecs resets: the building selected for placement and the drag in
 * flight. Modified when a value changes, so the inventory screen can show the selection.
 */
ECS_STRUCT(OrePlacement, {
    ecs_entity_t root;     /**< Parent of the placed buildings and connectors, an entity of the
                            *   run, so a restart deletes them */
    ecs_entity_t selected; /**< Building prefab selected for placement, 0 for none */
    bool dragging;         /**< A press of Place on a tile with a selection, until its release */
    int32_t anchor_row;    /**< Row of the tile the drag was pressed on */
    int32_t anchor_col;    /**< Column of the tile the drag was pressed on */
});

/** The preview of placement, a singleton oreelse.flecs sets: the good markers, the bad markers
 * and the ghosts of the cells the selected building would go on are pooled children of their
 * roots.
 */
ECS_STRUCT(OrePreview, {
    ecs_entity_t good_root;  /**< Parent of the markers of the tiles of good cells */
    ecs_entity_t bad_root;   /**< Parent of the markers of the tiles of bad cells */
    ecs_entity_t ghost_root; /**< Parent of the ghosts */
    ecs_entity_t good;       /**< Marker prefab of a tile of a cell that can be placed,
                              *   TileMarker */
    ecs_entity_t bad;        /**< Marker prefab of a tile of a cell that cannot, TileMarkerBad */
});

/** Selects a building for placement, on the actions of the digit keys (input.flecs) */
ECS_STRUCT(OreSelectKey, {
    ecs_entity_t building; /**< Building prefab the key selects */
});

/** Cancel step: throw away the placement drag in flight with the toast Placement cancelled.
 *
 * @param world The world
 * @return Whether a drag was in flight
 */
bool ore_placement_cancel_drag(
    ecs_world_t *world);

/** Cancel step: clear the selection of a building for placement.
 *
 * @param world The world
 * @return Whether a building was selected
 */
bool ore_placement_deselect(
    ecs_world_t *world);

/** Register placement: the selection, the click and drag placement, the preview and the script
 * functions oreelse.select(), oreelse.pipette(), oreelse.placeStart(), oreelse.placeEnd() and
 * oreelse.cancelDrag().
 *
 * @param world The world
 */
void ore_placement_import(
    ecs_world_t *world);

#endif
