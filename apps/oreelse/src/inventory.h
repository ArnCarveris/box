/**
 * @file inventory.h
 * @brief The items, the inventory and the inventory screen and the imports of src/inventory.c and
 * src/inventory_screen.c, included by game.h.
 */

#ifndef OREELSE_INVENTORY_H
#define OREELSE_INVENTORY_H

/** Slots of the inventory, the size of OreInventory.slots and the most kinds it holds */
#define ORE_INVENTORY_SLOTS (15)

/** Inputs a recipe can have, the size of OreRecipe.inputs */
#define ORE_RECIPE_INPUTS (6)

/** An amount of an item: an input of a recipe or a slot of the inventory */
ECS_STRUCT(OreStack, {
    ecs_entity_t item; /**< Item prefab, 0 for none */
    int32_t amount;    /**< How many */
});

/** An item, on its prefab in resources.flecs (or a building's): what the UI shows of it.
 * Instances inherit it.
 */
ECS_STRUCT(OreItem, {
    char *name;   /**< Display name */
    char *detail; /**< One line of detail text */
});

/** The icon of an item, on its prefab in resources.flecs (or a building's), which the UI draws
 * for the item. Instances inherit it.
 */
ECS_STRUCT(OreIcon, {
    ecs_entity_t texture; /**< Texture of the icon, an entity of icons (etc/ui/icons.flecs) */
});

/** A mined item, on its prefab: a swing at a deposit of it yields 1 */
ECS_STRUCT(OreMined, {
    float time;   /**< Seconds a swing takes */
    int32_t rank; /**< Place of the ore in lists of raw ore (OreNeeds), Iron first */
});

/** A crafted item, on its prefab: the inputs a craft takes and what it yields */
ECS_STRUCT(OreRecipe, {
    OreStack inputs[6]; /**< Items and amounts a craft takes, item 0 after the last */
    int32_t yield;      /**< Items one craft makes */
    float time;         /**< Seconds one craft takes */
});

/** Constants of the inventory, a singleton config.flecs sets */
ECS_STRUCT(OreInventoryConfig, {
    int32_t inventory_slots; /**< Kinds of items the inventory holds at most, up to
                              *   ORE_INVENTORY_SLOTS */
});

/** The player's pack, a singleton run.flecs sets to the starting crate: any amount of an item
 * kind, at most OreInventoryConfig.inventory_slots kinds. Modified when an amount changes.
 *
 * A new kind takes the first free slot and keeps it until its count drops to 0, so the slot
 * order is the order the inventory screen shows.
 */
ECS_STRUCT(OreInventory, {
    OreStack slots[15]; /**< The slots in order, item 0 for a free one, else amount above 0 */
});

/** Tabs of the construct section of the inventory screen, the range of OreInventoryScreen.tab:
 * 0 the buildings, 1 the rocket parts
 */
#define ORE_INVENTORY_TABS (2)

/** The inventory screen (E), a singleton run.flecs resets: closed on the Buildings tab. It shows
 * while open and playing. Modified when a value changes.
 */
ECS_STRUCT(OreInventoryScreen, {
    bool open;   /**< The screen is open: the right button does not mine, the left one does
                  *   not place, the pipette does nothing and the preview hides */
    int32_t tab; /**< The tab of the construct section, 0 Buildings, 1 Rocket */
});

/** The item the info panel of the inventory screen shows, a singleton run.flecs resets. The UI
 * says what the pointer is over (oreelse.inventory_hover()), OreItemInfoUpdate derives the item
 * and names it in OreNeeds. Modified when a value changes.
 */
ECS_STRUCT(OreItemInfo, {
    int32_t slot;        /**< Stock slot under the pointer, -1 for none (set by the UI) */
    ecs_entity_t button; /**< Item of the slot button under the pointer, 0 for none (set by the
                          *   UI) */
    ecs_entity_t item;   /**< Item the info panel shows: of the slot while it holds one, else
                          *   of the button, 0 for none and while the screen is closed */
    bool place;          /**< item is a building in a stock slot: Ready to place, no needs */
});

/** Get the amount of an item in the inventory.
 *
 * @param world The world or a stage
 * @param item The item
 * @return The amount, 0 when the inventory does not hold the item
 */
int32_t ore_inventory_count(
    const ecs_world_t *world,
    ecs_entity_t item);

/** Check whether a set of additions fits: the kinds the inventory would hold after adding
 * every new kind with a positive amount are at most ORE_INVENTORY_SLOTS.
 *
 * @param world The world or a stage
 * @param stacks The items and amounts to add, an item may appear more than once
 * @param count Number of stacks
 * @return Whether the additions fit
 */
bool ore_inventory_fits(
    const ecs_world_t *world,
    const OreStack *stacks,
    int32_t count);

/** Add an amount of an item to the inventory. A new kind takes the first free slot; when every
 * slot is taken nothing changes and the inventory full warning shows.
 *
 * @param world The world or the stage of a system
 * @param item The item
 * @param amount How many, nothing changes for 0 or less
 * @return Whether the amount was added, true for 0
 */
bool ore_inventory_add(
    ecs_world_t *world,
    ecs_entity_t item,
    int32_t amount);

/** Remove an amount of an item from the inventory. At 0 the slot of the item frees up.
 *
 * @param world The world or the stage of a system
 * @param item The item
 * @param amount How many, nothing changes for 0 or less
 * @return Whether the amount was removed: false, and nothing changes, when the inventory holds
 * less of the item, true for 0
 */
bool ore_inventory_remove(
    ecs_world_t *world,
    ecs_entity_t item,
    int32_t amount);

/** Get the display name of an item.
 *
 * @param world The world or a stage
 * @param item The item
 * @return Its OreItem name, else its entity name, never NULL
 */
const char* ore_item_name(
    const ecs_world_t *world,
    ecs_entity_t item);

/** Register the inventory, the item components and the script functions
 * oreelse.inventory_add(item, amount) and oreelse.inventory_remove(item, amount).
 *
 * @param world The world
 */
void ore_inventory_import(
    ecs_world_t *world);

/** Check whether the inventory screen is open while playing, which keeps the right button from
 * mining, the left one from placing and the pipette from picking, and hides the preview.
 *
 * @param world The world or a stage
 * @return Whether OreInventoryScreen is open and the game is playing
 */
bool ore_inventory_screen_open(
    const ecs_world_t *world);

/** Open or close the inventory screen, only while playing. Opening throws away the placement
 * drag in flight; closing forgets what the pointer was over.
 *
 * @param world The world
 * @param open Whether to open it
 * @return Whether it opened or closed
 */
bool ore_inventory_screen_set(
    ecs_world_t *world,
    bool open);

/** Cancel step: close the inventory screen.
 *
 * @param world The world
 * @return Whether it was open
 */
bool ore_inventory_screen_cancel(
    ecs_world_t *world);

/** Register the inventory screen: OreInventoryScreen, the item of its info panel (OreItemInfo)
 * and the script functions oreelse.inventory_toggle(), inventory_tab(tab), inventory_pick(slot),
 * inventory_order(item, batch) and inventory_hover(slot, item, over).
 *
 * @param world The world
 */
void ore_inventory_screen_import(
    ecs_world_t *world);

#endif
