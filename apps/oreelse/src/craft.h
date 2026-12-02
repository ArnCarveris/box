/**
 * @file craft.h
 * @brief Crafting: the order book, its workers, what can be ordered and the raw ore of an item, and
 * the import of src/craft.c, included by game.h.
 */

#ifndef OREELSE_CRAFT_H
#define OREELSE_CRAFT_H

/** Orders the order book holds, the size of OreCraftBook.orders and the most
 * OreCraftConfig.craft_orders */
#define ORE_CRAFT_ORDERS (8)

/** Entries an order holds, the size of OreCraftOrder.entries and the most
 * OreCraftConfig.craft_entries */
#define ORE_CRAFT_ENTRIES (8)

/** Item kinds a pool of an order holds, the size of OreCraftBag.stacks */
#define ORE_CRAFT_BAG (24)

/** Rows of the queue, the size of OreCraftBook.rows and the most OreCraftConfig.craft_rows */
#define ORE_CRAFT_ROWS (16)

/** Raw ores, the size of OreNeeds.ores */
#define ORE_RAW_ORES (4)

/** Constants of the order book, a singleton config.flecs sets. Placing or growing an order that
 * breaks a limit is refused.
 */
ECS_STRUCT(OreCraftConfig, {
    int32_t craft_orders;  /**< Orders at most, up to ORE_CRAFT_ORDERS */
    int32_t craft_entries; /**< Crafted items of an order at most, up to ORE_CRAFT_ENTRIES */
    int32_t craft_hold;    /**< Item kinds an order holds at most, up to ORE_CRAFT_BAG */
    int32_t craft_rows;    /**< Rows of the queue at most, up to ORE_CRAFT_ROWS */
    int32_t craft_depth;   /**< Levels of recipes planned at most */
    int32_t craft_batch;   /**< Units a batch order asks for */
});

/** A worker of the order book: the astronaut, later every factory. An idle worker starts the
 * first startable entry of the oldest order; a craft takes the recipe's time divided by speed.
 */
ECS_STRUCT(OreCrafter, {
    ecs_entity_t item; /**< Item of the entry it crafts, 0 when idle */
    int32_t order;     /**< Id of the order of the entry, 0 when idle */
    float left;        /**< Work left in seconds at speed 1; 0 with an item: done, waiting to
                        *   deliver it to a full inventory */
    float total;       /**< Work of the craft in seconds at speed 1, the recipe's time */
    float speed;       /**< Work done per second, 1 for 0 or less */
    bool paused;       /**< Stopped: it neither works nor starts and keeps its craft */
});

/** Amounts of item kinds, the pool of an order: any amount of at most ORE_CRAFT_BAG kinds */
ECS_STRUCT(OreCraftBag, {
    OreStack stacks[24]; /**< The kinds, the first count of them with an amount above 0 */
    int32_t count;       /**< Kinds held */
});

/** A crafted item of an order and its crafts */
ECS_STRUCT(OreCraftEntry, {
    ecs_entity_t item; /**< The crafted item */
    int32_t count;     /**< Crafts left, those running included */
    int32_t running;   /**< Crafts workers are on */
    bool active;       /**< A worker is on it */
    float progress;    /**< Progress of the furthest worker on it, 0 to 1 */
    bool full;         /**< Blocked by a full inventory: it cannot start or deliver */
    bool stalled;      /**< The order is stalled and this entry has work or is blocked */
});

/** An order of the order book: the demand of one item, paid when placed, with its own pool */
ECS_STRUCT(OreCraftOrder, {
    int32_t id;              /**< Stable id, never reused within a run */
    ecs_entity_t item;       /**< The ordered item */
    int32_t demand;          /**< Units still to deliver, cancel takes one off */
    int32_t count;           /**< Crafts of the ordered item left plus running */
    int32_t entry_count;     /**< Entries held */
    OreCraftEntry entries[8]; /**< Crafted items, inputs before their parent, the ordered item
                               *   last */
    OreCraftBag pool;        /**< Materials the order paid and the surplus of its crafts */
    bool stalled;            /**< No worker live on it, nothing can start, and there is work
                              *   left or delivery is blocked */
    bool full;               /**< Its leftover pool does not fit the inventory */
    bool wrapping;           /**< No entries left, the leftover pool still to deliver */
});

/** A row of the queue panel: a header per order, then one per entry other than the ordered
 * item. (order, item) identifies a row.
 */
ECS_STRUCT(OreCraftRow, {
    int32_t order;     /**< Id of the order */
    ecs_entity_t item; /**< The ordered item for a header, else the entry's item */
    bool sub;          /**< An entry row, indented under its header */
    int32_t count;     /**< Crafts left plus running of the item */
    bool active;       /**< A worker is on it */
    float progress;    /**< Progress of the furthest worker on it, 0 to 1 */
    bool full;         /**< Blocked by a full inventory */
    bool stalled;      /**< Stalled, see OreCraftOrder and OreCraftEntry */
    bool wrapping;     /**< A header of an order wrapping up */
    bool cancel;       /**< A header of an order cancel can take a unit off */
});

/** The order book, a singleton run.flecs resets: the orders oldest first and the rows of the
 * queue panel. Modified when a value changes.
 */
ECS_STRUCT(OreCraftBook, {
    OreCraftOrder orders[8]; /**< The orders oldest first */
    int32_t count;           /**< Orders held */
    int32_t next_id;         /**< Id of the last order placed */
    OreCraftRow rows[16];    /**< The rows of the queue panel in order */
    int32_t row_count;       /**< Rows held */
    bool stalled;            /**< An order is stalled */
});

/** Whether ordering one unit of a crafted item now would succeed: paid from the inventory and
 * within every limit. On every item prefab with a recipe, updated while playing.
 */
ECS_STRUCT(OreCanOrder, {
    bool value; /**< Ordering one unit would succeed */
});

/** The flips of OreCanOrder, a singleton modified when the OreCanOrder of an item flips. The
 * observers of a script do not see the changes of a prefab, so a UI script that shows the
 * OreCanOrder of item prefabs reads count with them, which makes it read them again.
 */
ECS_STRUCT(OreCanOrderFlips, {
    int32_t count; /**< Flips since the start */
});

/** The raw ore of one unit of an item, a row of OreNeeds */
ECS_STRUCT(OreNeed, {
    ecs_entity_t item; /**< The raw ore */
    int32_t need;      /**< The larger of its full raw cost and what is missing */
    int32_t have;      /**< need minus what is missing, parts in the inventory count as ore */
});

/** The raw ore of the item the UI shows, a singleton: the UI sets item, the game the rest.
 * Modified when a value changes.
 */
ECS_STRUCT(OreNeeds, {
    ecs_entity_t item; /**< The item, set by the UI, 0 for none */
    OreNeed ores[4];   /**< The ores with a need above 0 in the order Iron, Copper, Stone,
                        *   Luminite (OreMined.rank) */
    int32_t count;     /**< Ores listed */
});

/** Place an order for units of an item: the first unit creates a new order, every further
 * unit merges into it, until a unit cannot be paid or breaks a limit. Every unit is paid at
 * once: what the order borrows leaves the inventory for its pool.
 *
 * @param world The world
 * @param item The crafted item
 * @param count Units to order
 * @return Units ordered, 0 when the order was refused
 */
int32_t ore_craft_order(
    ecs_world_t *world,
    ecs_entity_t item,
    int32_t count);

/** Register crafting: the order book, the workers, OreCanOrder, OreNeeds and the script
 * functions oreelse.craft_order(item, count) and oreelse.craft_cancel(order).
 *
 * @param world The world
 */
void ore_craft_import(
    ecs_world_t *world);

#endif
