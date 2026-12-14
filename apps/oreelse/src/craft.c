/**
 * @file craft.c
 * @brief The order book: orders paid when placed and planned down to the raw ore, each an entity
 * with a pool of its own and its entries as children, the workers (OreCrafter) that craft their
 * entries oldest order first, cancel and refunds, OreCanOrder on the item prefabs with its flips
 * (OreCanOrderFlips) and the raw ore of OreNeeds.
 */

#include "game.h"

/** Seconds of a craft whose recipe has no time */
#define ORE_CRAFT_TIME (0.5f)

/** The limits of the order book, read from OreCraftConfig once per system run or call */
typedef struct ore_craft_limits_t {
    int32_t orders;  /**< Orders at most, OreCraftConfig.craft_orders */
    int32_t entries; /**< Entries of an order at most, OreCraftConfig.craft_entries */
    int32_t hold;    /**< Item kinds an order holds at most, OreCraftConfig.craft_hold */
    int32_t rows;    /**< Rows of the queue at most, OreCraftConfig.craft_rows */
    int32_t depth;   /**< Levels of recipes planned at most, OreCraftConfig.craft_depth */
} ore_craft_limits_t;

/** What the workers on an order do, collected while refreshing the order book */
typedef struct ore_order_marks_t {
    bool live;                              /**< A worker is working on it */
    bool active[ORE_CRAFT_ENTRIES];         /**< A worker is on the entry */
    bool waiting[ORE_CRAFT_ENTRIES];        /**< A worker on the entry waits to deliver */
    float progress[ORE_CRAFT_ENTRIES];      /**< Progress of the furthest worker on the entry */
} ore_order_marks_t;

/** The context of OreCraftUpdate */
typedef struct ore_craft_update_t {
    ecs_query_t *crafters; /**< The workers, whose change detection triggers a refresh */
    ecs_vec_t marks;       /**< ore_order_marks_t per order, reused by every refresh */
} ore_craft_update_t;

/** The plan of the demand of an order */
typedef struct ore_plan_t {
    ecs_entity_t items[ORE_CRAFT_ENTRIES]; /**< Crafted items, inputs before their parent */
    int32_t crafts[ORE_CRAFT_ENTRIES];     /**< Crafts of every item */
    int32_t count;                         /**< Items planned */
    OreCraftBag avail;                     /**< What the plan draws on first: the pool, the
                                            *   outputs of running crafts and surplus yield */
    OreCraftBag draw;                      /**< What the plan borrows from the inventory */
    OreCraftBag incoming;                  /**< Outputs of the crafts running */
    OreCraftBag lack;                      /**< Raw items missing, in a tolerant plan */
    bool borrow;                           /**< The plan borrows from the inventory */
    bool tolerant;                         /**< Missing raw items go to lack instead of
                                            *   failing the plan */
} ore_plan_t;

/** Clamp a limit of OreCraftConfig to 0 and the size of its array.
 *
 * @param value The limit
 * @param max The size of the array, INT32_MAX for none
 * @return value within 0 and max
 */
static int32_t ore_craft_clamp(
    int32_t value,
    int32_t max)
{
    return value < 0 ? 0 : (value > max ? max : value);
}

/** Read the limits of the order book from OreCraftConfig.
 *
 * @param world The world or a stage
 * @return The limits
 */
static ore_craft_limits_t ore_craft_limits(
    const ecs_world_t *world)
{
    const OreCraftConfig *cfg = ecs_singleton_get(world, OreCraftConfig);
    ore_craft_limits_t result = {
        .orders = ore_craft_clamp(cfg->craft_orders, INT32_MAX),
        .entries = ore_craft_clamp(cfg->craft_entries, ORE_CRAFT_ENTRIES),
        .hold = ore_craft_clamp(cfg->craft_hold, ORE_CRAFT_BAG),
        .rows = ore_craft_clamp(cfg->craft_rows, INT32_MAX),
        .depth = cfg->craft_depth
    };

    return result;
}

/** Get the items a craft of a recipe yields.
 *
 * @param recipe The recipe
 * @return The yield, 1 when the recipe gives none
 */
static int32_t ore_recipe_yield(
    const OreRecipe *recipe)
{
    return recipe->yield > 0 ? recipe->yield : 1;
}

/** Check whether a recipe crafts something: it has inputs.
 *
 * @param recipe The recipe, NULL for none
 * @return Whether it has an input
 */
static bool ore_recipe_crafts(
    const OreRecipe *recipe)
{
    return recipe && recipe->inputs[0].item != 0;
}

/** Get the amount of an item in a bag.
 *
 * @param bag The bag
 * @param item The item
 * @return The amount, 0 when the bag does not hold it
 */
static int32_t ore_bag_get(
    const OreCraftBag *bag,
    ecs_entity_t item)
{
    int32_t i, result = 0;
    for (i = 0; i < bag->count; i ++) {
        if (bag->stacks[i].item == item) {
            result = bag->stacks[i].amount;
        }
    }

    return result;
}

/** Add an amount of an item to a bag, or take it off for a negative amount. A kind that drops
 * to 0 leaves the bag, the last kind takes its place.
 *
 * @param bag The bag
 * @param item The item
 * @param amount How many, negative to take off
 * @return Whether it was added: false when a new kind does not fit the bag
 */
static bool ore_bag_add(
    OreCraftBag *bag,
    ecs_entity_t item,
    int32_t amount)
{
    int32_t i, slot = -1;
    bool result = true;
    for (i = 0; i < bag->count && slot < 0; i ++) {
        if (bag->stacks[i].item == item) {
            slot = i;
        }
    }

    if (!amount || (slot < 0 && amount < 0)) {
        result = true;
    } else if (slot >= 0) {
        bag->stacks[slot].amount += amount;
        if (bag->stacks[slot].amount <= 0) {
            bag->count --;
            bag->stacks[slot] = bag->stacks[bag->count];
            bag->stacks[bag->count] = (OreStack){ 0 };
        }
    } else if (bag->count >= ORE_CRAFT_BAG) {
        result = false;
    } else {
        bag->stacks[bag->count] = (OreStack){ .item = item, .amount = amount };
        bag->count ++;
    }

    return result;
}

/** Take up to an amount of an item off a bag.
 *
 * @param bag The bag
 * @param item The item
 * @param need How many are needed
 * @return How many are still needed after taking what the bag holds
 */
static int32_t ore_bag_draw(
    OreCraftBag *bag,
    ecs_entity_t item,
    int32_t need)
{
    int32_t have = ore_bag_get(bag, item);
    int32_t take = have < need ? have : need;
    ore_bag_add(bag, item, -take);

    return need - take;
}

/** Check whether a bag holds the inputs of one craft of a recipe.
 *
 * @param bag The bag
 * @param recipe The recipe
 * @return Whether every input is there
 */
static bool ore_bag_affords(
    const OreCraftBag *bag,
    const OreRecipe *recipe)
{
    int32_t i;
    bool result = true;
    for (i = 0; i < ORE_RECIPE_INPUTS && recipe->inputs[i].item; i ++) {
        if (recipe->inputs[i].amount > 0 &&
            ore_bag_get(bag, recipe->inputs[i].item) < recipe->inputs[i].amount)
        {
            result = false;
        }
    }

    return result;
}

/** Add the inputs of crafts of a recipe to a bag, or take them off.
 *
 * @param bag The bag
 * @param recipe The recipe
 * @param times Crafts, negative to take the inputs off
 */
static void ore_bag_recipe(
    OreCraftBag *bag,
    const OreRecipe *recipe,
    int32_t times)
{
    int32_t i;
    for (i = 0; i < ORE_RECIPE_INPUTS && recipe->inputs[i].item; i ++) {
        if (recipe->inputs[i].amount > 0) {
            ore_bag_add(bag, recipe->inputs[i].item, recipe->inputs[i].amount * times);
        }
    }
}

/** Get the orders of the order book, oldest first.
 *
 * @param world The world or a stage
 * @param book The order book
 * @return The orders, none when the book has no root
 */
static ecs_entities_t ore_craft_orders(
    const ecs_world_t *world,
    const OreCraftBook *book)
{
    ecs_entities_t result = {0};
    if (book && book->root && ecs_is_alive(world, book->root) &&
        ecs_has_id(world, book->root, EcsOrderedChildren))
    {
        result = ecs_get_ordered_children(world, book->root);
    }

    return result;
}

/** Get the entries of an order in the order they are crafted.
 *
 * @param world The world or a stage
 * @param order The order
 * @return The entries
 */
static ecs_entities_t ore_order_entries(
    const ecs_world_t *world,
    ecs_entity_t order)
{
    return ecs_get_ordered_children(world, order);
}

/** Find the entry of an item in an order.
 *
 * @param world The world or a stage
 * @param order The order
 * @param item The item
 * @return The entry, 0 when there is none
 */
static ecs_entity_t ore_order_entry(
    const ecs_world_t *world,
    ecs_entity_t order,
    ecs_entity_t item)
{
    ecs_entities_t entries = ore_order_entries(world, order);
    ecs_entity_t result = 0;
    int32_t i;
    for (i = 0; i < entries.count && !result; i ++) {
        if (ecs_get(world, entries.ids[i], OreCraftEntry)->item == item) {
            result = entries.ids[i];
        }
    }

    return result;
}

/** Collect the crafts running for an order per item.
 *
 * @param world The world or a stage
 * @param order The order
 * @param bag Receives the running crafts per item
 */
static void ore_order_running(
    const ecs_world_t *world,
    ecs_entity_t order,
    OreCraftBag *bag)
{
    ecs_entities_t entries = ore_order_entries(world, order);
    const OreCraftEntry *entry;
    int32_t i;
    ecs_os_memset_t(bag, 0, OreCraftBag);
    for (i = 0; i < entries.count; i ++) {
        entry = ecs_get(world, entries.ids[i], OreCraftEntry);
        if (entry->running > 0) {
            ore_bag_add(bag, entry->item, entry->running);
        }
    }
}

/** Get the queue rows an order counts.
 *
 * @param world The world or a stage
 * @param order The order
 * @return max(1, entries)
 */
static int32_t ore_order_rows(
    const ecs_world_t *world,
    ecs_entity_t order)
{
    int32_t count = ore_order_entries(world, order).count;

    return count > 0 ? count : 1;
}

/** Get the queue rows of every order.
 *
 * @param world The world or a stage
 * @param orders The orders
 * @return The sum of the rows the orders count
 */
static int32_t ore_book_rows(
    const ecs_world_t *world,
    ecs_entities_t orders)
{
    int32_t i, result = 0;
    for (i = 0; i < orders.count; i ++) {
        result += ore_order_rows(world, orders.ids[i]);
    }

    return result;
}

/** Add crafts of an item to a plan.
 *
 * @param plan The plan
 * @param item The item
 * @param count Crafts
 * @return Whether they were added: false when the plan holds as many items as it can
 */
static bool ore_plan_push(
    ore_plan_t *plan,
    ecs_entity_t item,
    int32_t count)
{
    int32_t i, slot = -1;
    bool result = true;
    for (i = 0; i < plan->count && slot < 0; i ++) {
        if (plan->items[i] == item) {
            slot = i;
        }
    }

    if (slot >= 0) {
        plan->crafts[slot] += count;
    } else if (plan->count >= ORE_CRAFT_ENTRIES) {
        result = false;
    } else {
        plan->items[plan->count] = item;
        plan->crafts[plan->count] = count;
        plan->count ++;
    }

    return result;
}

static bool ore_plan_provide(
    const ecs_world_t *world,
    ore_plan_t *plan,
    ecs_entity_t item,
    int32_t need,
    int32_t depth);

/** Plan the inputs of crafts of a recipe.
 *
 * @param world The world or a stage
 * @param plan The plan
 * @param recipe The recipe
 * @param times Crafts
 * @param depth Levels of recipes still allowed below
 * @return Whether every input was planned
 */
static bool ore_plan_inputs(
    const ecs_world_t *world,
    ore_plan_t *plan,
    const OreRecipe *recipe,
    int32_t times,
    int32_t depth)
{
    int32_t i;
    bool result = true;
    for (i = 0; i < ORE_RECIPE_INPUTS && recipe->inputs[i].item && result; i ++) {
        if (recipe->inputs[i].amount > 0) {
            result = ore_plan_provide(world, plan, recipe->inputs[i].item,
                recipe->inputs[i].amount * times, depth);
        }
    }

    return result;
}

/** Plan the crafts that make an amount of an item: ceil(need / yield) crafts, their inputs
 * first, the surplus yield to the plan's avail.
 *
 * @param world The world or a stage
 * @param plan The plan
 * @param item The item
 * @param recipe Its recipe
 * @param need How many are needed
 * @param depth Levels of recipes still allowed below
 * @return Whether the crafts were planned
 */
static bool ore_plan_craft(
    const ecs_world_t *world,
    ore_plan_t *plan,
    ecs_entity_t item,
    const OreRecipe *recipe,
    int32_t need,
    int32_t depth)
{
    int32_t yield = ore_recipe_yield(recipe);
    int32_t crafts = (need + yield - 1) / yield;

    return ore_plan_inputs(world, plan, recipe, crafts, depth) &&
        ore_bag_add(&plan->avail, item, crafts * yield - need) &&
        ore_plan_push(plan, item, crafts);
}

/** Plan an amount of an item: from avail first, then borrowed from the inventory when the plan
 * borrows, then crafted. A raw item that is still missing fails the plan, or goes to lack.
 *
 * @param world The world or a stage
 * @param plan The plan
 * @param item The item
 * @param need How many are needed
 * @param depth Levels of recipes still allowed
 * @return Whether the amount was planned
 */
static bool ore_plan_provide(
    const ecs_world_t *world,
    ore_plan_t *plan,
    ecs_entity_t item,
    int32_t need,
    int32_t depth)
{
    const OreRecipe *recipe = NULL;
    int32_t stock, take;
    bool result = true;
    need = ore_bag_draw(&plan->avail, item, need);
    if (need > 0 && plan->borrow) {
        stock = ore_inventory_count(world, item) - ore_bag_get(&plan->draw, item);
        take = stock < need ? stock : need;
        if (take > 0) {
            result = ore_bag_add(&plan->draw, item, take);
            need -= take;
        }
    }

    if (result && need > 0) {
        recipe = ecs_get(world, item, OreRecipe);
        if (depth > 0 && ore_recipe_crafts(recipe)) {
            result = ore_plan_craft(world, plan, item, recipe, need, depth - 1);
        } else {
            result = plan->tolerant && ore_bag_add(&plan->lack, item, need);
        }
    }

    return result;
}

/** Plan the demand of an order: the outputs of its running crafts and its pool are drawn on
 * first, the rest is borrowed or crafted.
 *
 * @param world The world or a stage
 * @param head The ordered item
 * @param pool The pool of the order
 * @param running The crafts running per item
 * @param demand Units to plan
 * @param borrow Whether the plan borrows from the inventory
 * @param tolerant Whether missing raw items go to lack instead of failing
 * @param depth Levels of recipes allowed
 * @param plan Receives the plan
 * @return Whether the demand was planned
 */
static bool ore_plan_order(
    const ecs_world_t *world,
    ecs_entity_t head,
    const OreCraftBag *pool,
    const OreCraftBag *running,
    int32_t demand,
    bool borrow,
    bool tolerant,
    int32_t depth,
    ore_plan_t *plan)
{
    const OreRecipe *recipe = NULL;
    int32_t i, need, made;
    bool result = true;
    ecs_os_memset_t(plan, 0, ore_plan_t);
    plan->avail = *pool;
    plan->borrow = borrow;
    plan->tolerant = tolerant;
    for (i = 0; i < running->count && result; i ++) {
        recipe = ecs_get(world, running->stacks[i].item, OreRecipe);
        if (running->stacks[i].amount <= 0) {
            continue;
        }

        made = recipe ? running->stacks[i].amount * ore_recipe_yield(recipe) : 0;
        result = recipe &&
            ore_bag_add(&plan->incoming, running->stacks[i].item, made) &&
            ore_bag_add(&plan->avail, running->stacks[i].item, made);
    }

    if (result && demand > 0) {
        recipe = ecs_get(world, head, OreRecipe);
        need = ore_recipe_crafts(recipe) ? ore_bag_draw(&plan->avail, head, demand) : 0;
        result = ore_recipe_crafts(recipe) &&
            (need <= 0 || ore_plan_craft(world, plan, head, recipe, need, depth));
    }

    return result;
}

/** Count the entries an order would hold with a plan: the planned items and the items of
 * running crafts the plan no longer needs.
 *
 * @param plan The plan
 * @param running The crafts running per item
 * @return The entries
 */
static int32_t ore_plan_entries(
    const ore_plan_t *plan,
    const OreCraftBag *running)
{
    int32_t i, j, result = plan->count;
    bool found;
    for (i = 0; i < running->count; i ++) {
        found = running->stacks[i].amount <= 0;
        for (j = 0; j < plan->count && !found; j ++) {
            found = plan->items[j] == running->stacks[i].item;
        }

        result += !found;
    }

    return result;
}

/** Check that an order with a plan holds few enough item kinds: its pool, what it borrows and
 * the items it plans.
 *
 * @param plan The plan
 * @param pool The pool of the order
 * @param hold Kinds at most
 * @return Whether the kinds are within hold
 */
static bool ore_plan_holds(
    const ore_plan_t *plan,
    const OreCraftBag *pool,
    int32_t hold)
{
    OreCraftBag kinds;
    int32_t i;
    bool result = true;
    ecs_os_memset_t(&kinds, 0, OreCraftBag);
    for (i = 0; i < pool->count && result; i ++) {
        result = pool->stacks[i].amount <= 0 || ore_bag_add(&kinds, pool->stacks[i].item, 1);
    }

    for (i = 0; i < plan->draw.count && result; i ++) {
        result = plan->draw.stacks[i].amount <= 0 ||
            ore_bag_add(&kinds, plan->draw.stacks[i].item, 1);
    }

    for (i = 0; i < plan->count && result; i ++) {
        result = ore_bag_add(&kinds, plan->items[i], 1);
    }

    return result && kinds.count <= hold;
}

/** Write a component of an entity when the value differs, and mark it modified.
 *
 * @param world The world or the stage of a system
 * @param entity The entity, which has the component
 * @param component The component
 * @param value The value
 * @param size The size of the component
 * @return Whether the value differed
 */
static bool ore_craft_put(
    ecs_world_t *world,
    ecs_entity_t entity,
    ecs_id_t component,
    const void *value,
    ecs_size_t size)
{
    void *ptr = ecs_get_mut_id(world, entity, component);
    bool result = ecs_os_memcmp(ptr, value, size) != 0;
    if (result) {
        ecs_os_memcpy(ptr, value, size);
        ecs_modified_id(world, entity, component);
    }

    return result;
}

/** Set the entries of an order to a plan, keeping the entries of the crafts still running. An
 * entry that stays keeps its marks; the entries end up in the order of the plan.
 *
 * @param world The world, not deferred
 * @param order The order
 * @param plan The plan
 * @param running The crafts running per item
 */
static void ore_order_apply(
    ecs_world_t *world,
    ecs_entity_t order,
    const ore_plan_t *plan,
    const OreCraftBag *running)
{
    OreCraftEntry next[ORE_CRAFT_ENTRIES], entry;
    ecs_entity_t ids[ORE_CRAFT_ENTRIES];
    ecs_entities_t entries;
    int32_t i, j, n = 0;
    bool found;
    ecs_os_memset(next, 0, ECS_SIZEOF(next));
    for (i = 0; i < plan->count && n < ORE_CRAFT_ENTRIES; i ++) {
        next[n].item = plan->items[i];
        next[n].running = ore_bag_get(running, plan->items[i]);
        next[n].count = plan->crafts[i] + next[n].running;
        n ++;
    }

    for (i = 0; i < running->count && n < ORE_CRAFT_ENTRIES; i ++) {
        found = running->stacks[i].amount <= 0;
        for (j = 0; j < n && !found; j ++) {
            found = next[j].item == running->stacks[i].item;
        }

        if (!found) {
            next[n].item = running->stacks[i].item;
            next[n].running = running->stacks[i].amount;
            next[n].count = running->stacks[i].amount;
            n ++;
        }
    }

    entries = ore_order_entries(world, order);
    for (i = entries.count - 1; i >= 0; i --) {
        entry = *ecs_get(world, entries.ids[i], OreCraftEntry);
        found = false;
        for (j = 0; j < n && !found; j ++) {
            found = next[j].item == entry.item;
        }

        if (!found) {
            ecs_delete(world, entries.ids[i]);
            entries = ore_order_entries(world, order);
        }
    }

    for (i = 0; i < n; i ++) {
        ids[i] = ore_order_entry(world, order, next[i].item);
        if (!ids[i]) {
            ids[i] = ecs_new_w_pair(world, EcsChildOf, order);
            next[i].row = -1;
            ecs_set_ptr(world, ids[i], OreCraftEntry, &next[i]);
        } else {
            entry = *ecs_get(world, ids[i], OreCraftEntry);
            entry.count = next[i].count;
            entry.running = next[i].running;
            ore_craft_put(world, ids[i], ecs_id(OreCraftEntry), &entry, ECS_SIZEOF(entry));
        }
    }

    entries = ore_order_entries(world, order);
    if (entries.count == n && n &&
        ecs_os_memcmp(entries.ids, ids, ECS_SIZEOF(ecs_entity_t) * n))
    {
        ecs_set_child_order(world, order, ids, n);
    }
}

/** Make a worker idle; it keeps its speed and whether it is paused.
 *
 * @param crafter The worker
 */
static void ore_crafter_stop(
    OreCrafter *crafter)
{
    crafter->item = 0;
    crafter->order = 0;
    crafter->left = 0;
    crafter->total = 0;
}

/** Check whether a worker has a craft, in progress or waiting to deliver.
 *
 * @param crafter The worker
 * @return Whether it has a craft
 */
static bool ore_crafter_busy(
    const OreCrafter *crafter)
{
    return crafter->item != 0 && crafter->total > 0;
}

/** Find the youngest order when it orders an item.
 *
 * @param world The world or a stage
 * @param orders The orders
 * @param item The item
 * @return The youngest order, 0 when there is none or it orders another item
 */
static ecs_entity_t ore_craft_youngest(
    const ecs_world_t *world,
    ecs_entities_t orders,
    ecs_entity_t item)
{
    ecs_entity_t last = orders.count ? orders.ids[orders.count - 1] : 0;

    return last && ecs_get(world, last, OreCraftOrder)->item == item ? last : 0;
}

/** Plan one more unit of an item: of a new order, or merged into the youngest order when it
 * orders the same item, and check the limits.
 *
 * @param world The world or a stage
 * @param book The order book
 * @param limits The limits
 * @param item The item
 * @param merge Whether the unit merges into the youngest order of the item
 * @param tolerant Whether missing raw items go to lack instead of failing, skipping the limits
 * @param plan Receives the plan
 * @param demand Receives the demand of the order with the unit
 * @return Whether the unit can be ordered
 */
static bool ore_craft_context(
    const ecs_world_t *world,
    const OreCraftBook *book,
    const ore_craft_limits_t *limits,
    ecs_entity_t item,
    bool merge,
    bool tolerant,
    ore_plan_t *plan,
    int32_t *demand)
{
    ecs_entities_t orders = ore_craft_orders(world, book);
    ecs_entity_t order = merge ? ore_craft_youngest(world, orders, item) : 0;
    const OreCraftOrder *o = order ? ecs_get(world, order, OreCraftOrder) : NULL;
    OreCraftBag pool, running;
    int32_t entries, rows;
    bool result;
    ecs_os_memset_t(&pool, 0, OreCraftBag);
    ecs_os_memset_t(&running, 0, OreCraftBag);
    *demand = 1;
    if (o) {
        pool = o->pool;
        ore_order_running(world, order, &running);
        *demand = o->demand + 1;
    }

    result = ore_plan_order(world, item, &pool, &running, *demand, true, tolerant,
        limits->depth, plan);
    if (result && !tolerant) {
        entries = ore_plan_entries(plan, &running);
        rows = ore_book_rows(world, orders) + entries -
            (order ? ore_order_rows(world, order) : 0);
        result = entries <= limits->entries && ore_plan_holds(plan, &pool, limits->hold) &&
            (order || orders.count < limits->orders) && rows <= limits->rows;
    }

    return result;
}

/** Place one unit of an order: plan it, move what it borrows from the inventory to the pool
 * of the order and set the entries.
 *
 * @param world The world, not deferred
 * @param book The order book, with a root
 * @param limits The limits
 * @param item The item
 * @param merge Whether the unit merges into the youngest order of the item
 * @return Whether the unit was ordered
 */
static bool ore_craft_enqueue(
    ecs_world_t *world,
    const OreCraftBook *book,
    const ore_craft_limits_t *limits,
    ecs_entity_t item,
    bool merge)
{
    ecs_entity_t order = 0;
    OreCraftOrder *o;
    OreCraftBag running;
    ore_plan_t plan;
    int32_t i, demand = 0;
    bool result = ore_craft_context(world, book, limits, item, merge, false, &plan, &demand);
    if (!result) {
        goto done;
    }

    if (merge) {
        order = ore_craft_youngest(world, ore_craft_orders(world, book), item);
    }

    if (!order) {
        order = ecs_new_w_pair(world, EcsChildOf, book->root);
        ecs_add_id(world, order, EcsOrderedChildren);
        ecs_set(world, order, OreCraftOrder, { .item = item, .row = -1 });
    }

    for (i = 0; i < plan.draw.count; i ++) {
        if (plan.draw.stacks[i].amount > 0) {
            ore_inventory_remove(world, plan.draw.stacks[i].item, plan.draw.stacks[i].amount);
        }
    }

    o = ecs_get_mut(world, order, OreCraftOrder);
    for (i = 0; i < plan.draw.count; i ++) {
        if (plan.draw.stacks[i].amount > 0) {
            ore_bag_add(&o->pool, plan.draw.stacks[i].item, plan.draw.stacks[i].amount);
        }
    }

    ore_order_running(world, order, &running);
    ore_order_apply(world, order, &plan, &running);
    ecs_get_mut(world, order, OreCraftOrder)->demand = demand;
    ecs_modified(world, order, OreCraftOrder);

done:
    return result;
}

/** Check whether a worker can start an entry of an order: the order still has demand, the entry
 * has crafts left, the pool holds the inputs of one craft and the ordered item fits the
 * inventory.
 *
 * @param world The world or a stage
 * @param order The order
 * @param entry The entry
 * @param blocked Receives whether only a full inventory keeps it from starting, may be NULL
 * @return Whether it can start
 */
static bool ore_craft_startable(
    const ecs_world_t *world,
    const OreCraftOrder *order,
    const OreCraftEntry *entry,
    bool *blocked)
{
    const OreRecipe *recipe = ecs_get(world, entry->item, OreRecipe);
    OreStack out = { .item = entry->item, .amount = 1 };
    bool result = order->demand > 0 && entry->count - entry->running > 0 && recipe &&
        ore_bag_affords(&order->pool, recipe);
    bool full = result && entry->item == order->item && !ore_inventory_fits(world, &out, 1);
    if (blocked) {
        *blocked = full;
    }

    return result && !full;
}

/** Start the first startable entry of the oldest order on an idle worker: the inputs of the
 * craft leave the pool.
 *
 * @param world The world or the stage of a system
 * @param orders The orders
 * @param crafter The worker
 * @return Whether a craft started
 */
static bool ore_craft_begin(
    ecs_world_t *world,
    ecs_entities_t orders,
    OreCrafter *crafter)
{
    const OreRecipe *recipe;
    OreCraftOrder *order;
    OreCraftEntry *entry;
    ecs_entities_t entries;
    int32_t oi, ei;
    bool result = false;
    for (oi = 0; oi < orders.count && !result; oi ++) {
        order = ecs_get_mut(world, orders.ids[oi], OreCraftOrder);
        entries = ore_order_entries(world, orders.ids[oi]);
        for (ei = 0; ei < entries.count && !result; ei ++) {
            entry = ecs_get_mut(world, entries.ids[ei], OreCraftEntry);
            if (!ore_craft_startable(world, order, entry, NULL)) {
                continue;
            }

            recipe = ecs_get(world, entry->item, OreRecipe);
            ore_bag_recipe(&order->pool, recipe, -1);
            entry->running ++;
            crafter->item = entry->item;
            crafter->order = orders.ids[oi];
            crafter->total = recipe->time > 0 ? recipe->time : ORE_CRAFT_TIME;
            crafter->left = crafter->total;
            ecs_modified(world, entries.ids[ei], OreCraftEntry);
            ecs_modified(world, orders.ids[oi], OreCraftOrder);
            result = true;
        }
    }

    return result;
}

/** Work on the craft of a worker. When it completes, an intermediate goes to the pool of the
 * order and the ordered item to the inventory; one that does not fit waits with the worker. An
 * entry it completes stays until the order book is settled.
 *
 * @param world The world or the stage of a system
 * @param crafter The worker
 * @param advance Work done this frame
 * @return Whether the order book changed
 */
static bool ore_craft_work(
    ecs_world_t *world,
    OreCrafter *crafter,
    float advance)
{
    ecs_entity_t oe = crafter->order;
    OreCraftOrder *order = oe && ecs_is_alive(world, oe) ?
        ecs_get_mut(world, oe, OreCraftOrder) : NULL;
    ecs_entity_t ee = order ? ore_order_entry(world, oe, crafter->item) : 0;
    OreCraftEntry *entry = ee ? ecs_get_mut(world, ee, OreCraftEntry) : NULL;
    const OreRecipe *recipe = entry ? ecs_get(world, entry->item, OreRecipe) : NULL;
    OreStack out = { .item = crafter->item, .amount = 1 };
    bool head, result = true;
    if (!entry || entry->running <= 0 || !recipe) {
        ore_crafter_stop(crafter);
        goto done;
    }

    if (crafter->left > 0) {
        crafter->left -= advance;
        crafter->left = crafter->left > 0 ? crafter->left : 0;
    }

    head = entry->item == order->item;
    out.amount = ore_recipe_yield(recipe);
    if (crafter->left > 0) {
        result = false;
    } else if (head) {
        result = ore_inventory_fits(world, &out, 1) &&
            ore_inventory_add(world, out.item, out.amount);
    } else {
        result = ore_bag_add(&order->pool, out.item, out.amount);
    }

    if (!result) {
        goto done;
    }

    entry->count --;
    entry->running --;
    if (head && order->demand > 0) {
        order->demand --;
    }

    ore_crafter_stop(crafter);
    ecs_modified(world, ee, OreCraftEntry);
    ecs_modified(world, oe, OreCraftOrder);

done:
    return result;
}

/** Move the leftover pool of an order into the inventory, each kind only if it fits.
 *
 * @param world The world or the stage of a system
 * @param order The order
 */
static void ore_order_flush(
    ecs_world_t *world,
    OreCraftOrder *order)
{
    OreStack stack;
    int32_t i;
    bool blocked = false;
    for (i = order->pool.count - 1; i >= 0; i --) {
        stack = order->pool.stacks[i];
        if (ore_inventory_fits(world, &stack, 1) &&
            ore_inventory_add(world, stack.item, stack.amount))
        {
            ore_bag_add(&order->pool, stack.item, -stack.amount);
        } else {
            blocked = true;
        }
    }

    order->overflow = blocked;
}

/** Settle the order book: remove the entries without crafts left and, of an order without demand,
 * those no worker is on; wrap up the orders without entries: their leftover pool goes into the
 * inventory, and an order whose pool is empty is removed.
 *
 * @param world The world, not deferred
 * @param book The order book
 * @return Whether an order or an entry changed
 */
static bool ore_craft_settle(
    ecs_world_t *world,
    const OreCraftBook *book)
{
    ecs_entities_t orders = ore_craft_orders(world, book), entries;
    const OreCraftEntry *entry;
    OreCraftOrder order;
    ecs_entity_t e;
    int32_t i, j;
    bool result = false;
    for (i = orders.count - 1; i >= 0; i --) {
        e = ore_craft_orders(world, book).ids[i];
        order = *ecs_get(world, e, OreCraftOrder);
        entries = ore_order_entries(world, e);
        for (j = entries.count - 1; j >= 0; j --) {
            entry = ecs_get(world, entries.ids[j], OreCraftEntry);
            if (entry->count <= 0 || (order.demand <= 0 && entry->running <= 0)) {
                ecs_delete(world, entries.ids[j]);
                entries = ore_order_entries(world, e);
                result = true;
            }
        }

        if (entries.count) {
            continue;
        }

        ore_order_flush(world, &order);
        if (!order.pool.count) {
            ecs_delete(world, e);
            result = true;
        } else {
            result = ore_craft_put(world, e, ecs_id(OreCraftOrder), &order, ECS_SIZEOF(order)) ||
                result;
        }
    }

    return result;
}

/** Find an entry of an item among the entries of an order.
 *
 * @param world The world or a stage
 * @param entries The entries
 * @param item The item
 * @return The index of the entry, -1 when there is none
 */
static int32_t ore_entry_index(
    const ecs_world_t *world,
    ecs_entities_t entries,
    ecs_entity_t item)
{
    int32_t i, result = -1;
    for (i = 0; i < entries.count && result < 0; i ++) {
        if (ecs_get(world, entries.ids[i], OreCraftEntry)->item == item) {
            result = i;
        }
    }

    return result;
}

/** Collect what the workers do on every order: which work on it, which entries they are on,
 * their progress and which wait to deliver.
 *
 * @param world The world
 * @param orders The orders
 * @param ctx The context of OreCraftUpdate, whose query of the workers the iteration syncs
 * @return The marks per order
 */
static ore_order_marks_t* ore_craft_collect(
    ecs_world_t *world,
    ecs_entities_t orders,
    ore_craft_update_t *ctx)
{
    ecs_iter_t it = ecs_query_iter(world, ctx->crafters);
    ore_order_marks_t *result;
    const OreCrafter *crafter;
    int32_t i, j, k;
    float progress;
    ecs_vec_set_count_t(NULL, &ctx->marks, ore_order_marks_t, orders.count);
    result = ecs_vec_first_t(&ctx->marks, ore_order_marks_t);
    if (orders.count) {
        ecs_os_memset_n(result, 0, ore_order_marks_t, orders.count);
    }

    while (ecs_query_next(&it)) {
        crafter = ecs_field(&it, OreCrafter, 0);
        for (j = 0; j < it.count; j ++) {
            k = -1;
            for (i = 0; ore_crafter_busy(&crafter[j]) && i < orders.count && k < 0; i ++) {
                k = orders.ids[i] == crafter[j].order ? i : -1;
            }

            if (k < 0) {
                continue;
            }

            result[k].live = result[k].live || crafter[j].left > 0;
            i = ore_entry_index(world, ore_order_entries(world, orders.ids[k]), crafter[j].item);
            if (i < 0 || i >= ORE_CRAFT_ENTRIES) {
                continue;
            }

            progress = 1.0f - crafter[j].left / crafter[j].total;
            result[k].waiting[i] = result[k].waiting[i] || crafter[j].left <= 0;
            result[k].active[i] = true;
            result[k].progress[i] = progress > result[k].progress[i] ?
                progress : result[k].progress[i];
        }
    }

    return result;
}

/** Update what the order book shows: the marks of its orders and entries, what a full inventory
 * blocks, what is stalled and the rows of the queue panel. Only the orders and entries whose
 * values change are marked modified.
 *
 * @param world The world, not deferred
 * @param book Receives the rows of the queue panel and whether an order is stalled
 * @param ctx The context of OreCraftUpdate
 */
static void ore_craft_refresh(
    ecs_world_t *world,
    OreCraftBook *book,
    ore_craft_update_t *ctx)
{
    ecs_entities_t orders = ore_craft_orders(world, book), entries;
    const ore_order_marks_t *marks = ore_craft_collect(world, orders, ctx);
    OreCraftEntry entry[ORE_CRAFT_ENTRIES];
    OreCraftOrder order;
    int32_t i, k, n, head, row = 0;
    bool work, start, full, blocked;
    book->stalled = false;
    for (k = 0; k < orders.count; k ++) {
        order = *ecs_get(world, orders.ids[k], OreCraftOrder);
        entries = ore_order_entries(world, orders.ids[k]);
        n = entries.count < ORE_CRAFT_ENTRIES ? entries.count : ORE_CRAFT_ENTRIES;
        work = start = false;
        full = order.overflow;
        head = -1;
        for (i = 0; i < n; i ++) {
            entry[i] = *ecs_get(world, entries.ids[i], OreCraftEntry);
            entry[i].active = marks[k].active[i];
            entry[i].progress = marks[k].progress[i];
            work = work || entry[i].count - entry[i].running > 0;
            start = ore_craft_startable(world, &order, &entry[i], &blocked) || start;
            entry[i].full = blocked || marks[k].waiting[i];
            full = full || entry[i].full;
            head = entry[i].item == order.item ? i : head;
        }

        order.stalled = !marks[k].live && !start && (work || full);
        order.count = head >= 0 ? entry[head].count : 0;
        order.wrapping = n == 0;
        order.active = head >= 0 && entry[head].active;
        order.progress = head >= 0 ? entry[head].progress : 0;
        order.full = head >= 0 ? entry[head].full : order.overflow;
        order.row = row ++;
        for (i = 0; i < n; i ++) {
            entry[i].stalled = order.stalled &&
                (entry[i].count - entry[i].running > 0 || entry[i].full);
            entry[i].row = i == head ? -1 : row ++;
        }

        book->stalled = book->stalled || order.stalled;
        ore_craft_put(world, orders.ids[k], ecs_id(OreCraftOrder), &order, ECS_SIZEOF(order));
        for (i = 0; i < n; i ++) {
            ore_craft_put(world, ore_order_entries(world, orders.ids[k]).ids[i],
                ecs_id(OreCraftEntry), &entry[i], ECS_SIZEOF(OreCraftEntry));
        }
    }

    book->row_count = row;
}

int32_t ore_craft_order(
    ecs_world_t *world,
    ecs_entity_t item,
    int32_t count)
{
    const OreCraftBook *ptr = ecs_singleton_get(world, OreCraftBook);
    OreCraftBook book = ptr ? *ptr : (OreCraftBook){ 0 };
    ore_craft_limits_t limits = ore_craft_limits(world);
    bool ready = book.root && ecs_is_alive(world, book.root) &&
        ecs_has_id(world, book.root, EcsOrderedChildren);
    int32_t result = 0;
    while (ready && item && result < count &&
        ore_craft_enqueue(world, &book, &limits, item, result > 0))
    {
        result ++;
    }

    if (result) {
        ecs_singleton_modified(world, OreCraftBook);
    }

    return result;
}

/** Stop the workers on an order; their progress is lost.
 *
 * @param world The world
 * @param order The order
 */
static void ore_craft_stop_order(
    ecs_world_t *world,
    ecs_entity_t order)
{
    ecs_iter_t it = ecs_each_id(world, ecs_id(OreCrafter));
    ecs_vec_t stopped;
    ecs_entity_t *e;
    OreCrafter *crafter;
    int32_t i;
    ecs_vec_init_t(NULL, &stopped, ecs_entity_t, 0);
    while (ecs_each_next(&it)) {
        crafter = ecs_field(&it, OreCrafter, 0);
        for (i = 0; i < it.count; i ++) {
            if (crafter[i].order == order) {
                ore_crafter_stop(&crafter[i]);
                *ecs_vec_append_t(NULL, &stopped, ecs_entity_t) = it.entities[i];
            }
        }
    }

    e = ecs_vec_first_t(&stopped, ecs_entity_t);
    for (i = 0; i < ecs_vec_count(&stopped); i ++) {
        ecs_modified(world, e[i], OreCrafter);
    }

    ecs_vec_fini_t(NULL, &stopped, ecs_entity_t);
}

/** Compute the refund of a cancel: everything in the pool of a plan that the remaining demand
 * does not need, not counting the outputs of crafts still running.
 *
 * @param plan The plan of the remaining demand
 * @param refund Receives the refund
 */
static void ore_craft_refund(
    const ore_plan_t *plan,
    OreCraftBag *refund)
{
    int32_t i, left;
    ecs_os_memset_t(refund, 0, OreCraftBag);
    for (i = 0; i < plan->avail.count; i ++) {
        left = plan->avail.stacks[i].amount -
            ore_bag_get(&plan->incoming, plan->avail.stacks[i].item);
        if (left > 0) {
            ore_bag_add(refund, plan->avail.stacks[i].item, left);
        }
    }
}

/** Take one unit off an order and refund what the rest does not need. Refused with a warning
 * when the refund does not fit the inventory.
 *
 * @param world The world, not deferred
 * @param order The order
 * @return Whether a unit was taken off
 */
static bool ore_craft_cancel(
    ecs_world_t *world,
    ecs_entity_t order)
{
    const OreCraftOrder *o = order && ecs_is_alive(world, order) ?
        ecs_get(world, order, OreCraftOrder) : NULL;
    const OreRecipe *recipe;
    OreCraftOrder *mut;
    OreCraftBag pool, running, refund;
    ore_plan_t plan;
    int32_t i, demand = o ? o->demand - 1 : -1;
    bool result = demand >= 0;
    if (!result) {
        goto done;
    }

    pool = o->pool;
    ore_order_running(world, order, &running);
    for (i = 0; !demand && i < running.count; i ++) {
        recipe = ecs_get(world, running.stacks[i].item, OreRecipe);
        if (recipe && running.stacks[i].amount > 0) {
            ore_bag_recipe(&pool, recipe, running.stacks[i].amount);
        }
    }

    if (!demand) {
        ecs_os_memset_t(&running, 0, OreCraftBag);
    }

    result = ore_plan_order(world, o->item, &pool, &running, demand, false, false,
        ecs_singleton_get(world, OreCraftConfig)->craft_depth, &plan);
    if (!result) {
        goto done;
    }

    ore_craft_refund(&plan, &refund);
    if (!ore_inventory_fits(world, refund.stacks, refund.count)) {
        ore_toast(world, true, "No room for the refund");
        result = false;
        goto done;
    }

    if (!demand) {
        ore_craft_stop_order(world, order);
    }

    for (i = 0; i < refund.count; i ++) {
        ore_inventory_add(world, refund.stacks[i].item, refund.stacks[i].amount);
        ore_bag_add(&pool, refund.stacks[i].item, -refund.stacks[i].amount);
    }

    ore_order_apply(world, order, &plan, &running);
    mut = ecs_get_mut(world, order, OreCraftOrder);
    mut->pool = pool;
    mut->demand = demand;
    ecs_modified(world, order, OreCraftOrder);
    if (!ore_order_entries(world, order).count && !pool.count) {
        ecs_delete(world, order);
    }

    ecs_singleton_modified(world, OreCraftBook);

done:
    return result;
}

/** Get the raw ore of one unit of an item: per ore the larger of its full raw cost with
 * nothing in stock and what is missing given the inventory, and what of it is there.
 *
 * @param world The world or a stage
 * @param book The order book
 * @param limits The limits
 * @param item The item
 * @param ores Receives the ores with a need above 0 in the order of OreMined.rank
 * @return The ores listed, at most ORE_RAW_ORES
 */
static int32_t ore_craft_needs(
    const ecs_world_t *world,
    const OreCraftBook *book,
    const ore_craft_limits_t *limits,
    ecs_entity_t item,
    OreNeed *ores)
{
    OreCraftBag empty, need;
    ore_plan_t total, marginal;
    const OreMined *mined;
    OreNeed next, list[ORE_CRAFT_BAG];
    int32_t i, j, n = 0, demand, missing, result = 0;
    int32_t rank[ORE_CRAFT_BAG];
    ecs_os_memset_t(&empty, 0, OreCraftBag);
    ecs_os_memset_t(&need, 0, OreCraftBag);
    if (!item || !ore_recipe_crafts(ecs_get(world, item, OreRecipe)) ||
        !ore_plan_order(world, item, &empty, &empty, 1, false, true, limits->depth, &total) ||
        !ore_craft_context(world, book, limits, item, false, true, &marginal, &demand))
    {
        goto done;
    }

    need = total.lack;
    for (i = 0; i < marginal.lack.count; i ++) {
        next.item = marginal.lack.stacks[i].item;
        missing = marginal.lack.stacks[i].amount - ore_bag_get(&need, next.item);
        if (missing > 0) {
            ore_bag_add(&need, next.item, missing);
        }
    }

    for (i = 0; i < need.count; i ++) {
        missing = ore_bag_get(&marginal.lack, need.stacks[i].item);
        missing = missing < need.stacks[i].amount ? missing : need.stacks[i].amount;
        mined = ecs_get(world, need.stacks[i].item, OreMined);
        next = (OreNeed){
            .item = need.stacks[i].item,
            .need = need.stacks[i].amount,
            .have = need.stacks[i].amount - missing
        };
        for (j = n; j > 0 && rank[j - 1] > (mined ? mined->rank : INT32_MAX); j --) {
            list[j] = list[j - 1];
            rank[j] = rank[j - 1];
        }

        list[j] = next;
        rank[j] = mined ? mined->rank : INT32_MAX;
        n ++;
    }

    for (i = 0; i < n && result < ORE_RAW_ORES; i ++) {
        if (list[i].need > 0) {
            ores[result ++] = list[i];
        }
    }

done:
    return result;
}

/** Return the inputs of the craft of a worker that is removed (a factory demolished or
 * destroyed) to the pool of its order; another worker can pick the entry up.
 *
 * The OreCraftBook term makes the world delete the observer before the singleton when it is
 * deleted itself, so the observer never sees a book that is gone.
 *
 * @param it Iterator over the workers that lose OreCrafter, with OreCraftBook
 */
static void OreCrafterRemove(
    ecs_iter_t *it)
{
    const OreCrafter *crafter = ecs_field(it, OreCrafter, 0);
    const OreRecipe *recipe;
    OreCraftOrder *order;
    OreCraftEntry *entry;
    ecs_entity_t oe, ee;
    int32_t i;
    bool changed = false;
    for (i = 0; i < it->count; i ++) {
        oe = ore_crafter_busy(&crafter[i]) ? crafter[i].order : 0;
        order = oe && ecs_is_alive(it->world, oe) ? ecs_get_mut(it->world, oe, OreCraftOrder) :
            NULL;
        if (!order) {
            continue;
        }

        recipe = ecs_get(it->world, crafter[i].item, OreRecipe);
        if (recipe) {
            ore_bag_recipe(&order->pool, recipe, 1);
        }

        ee = ore_order_entry(it->world, oe, crafter[i].item);
        entry = ee ? ecs_get_mut(it->world, ee, OreCraftEntry) : NULL;
        if (entry && entry->running > 0) {
            entry->running --;
            ecs_modified(it->world, ee, OreCraftEntry);
        }

        ecs_modified(it->world, oe, OreCraftOrder);
        changed = true;
    }

    if (changed) {
        ecs_singleton_modified(it->world, OreCraftBook);
    }
}

/** Work the crafts of the workers that are not paused, and start one on every idle worker. Only
 * the workers, orders and entries it changed are marked modified, and the order book when one
 * of them did.
 *
 * @param it Iterator over the workers, with OreCraftBook, while playing
 */
static void OreCraftWork(
    ecs_iter_t *it)
{
    OreCrafter *crafter = ecs_field(it, OreCrafter, 0);
    ecs_entities_t orders = ore_craft_orders(it->world,
        ecs_singleton_get(it->world, OreCraftBook));
    OreCrafter before;
    float speed;
    int32_t i;
    bool changed = false;
    for (i = 0; i < it->count; i ++) {
        before = crafter[i];
        speed = crafter[i].speed > 0 ? crafter[i].speed : 1.0f;
        if (crafter[i].paused) {
            continue;
        }

        if (ore_crafter_busy(&crafter[i])) {
            changed = ore_craft_work(it->stage, &crafter[i], it->delta_time * speed) || changed;
        } else {
            ore_crafter_stop(&crafter[i]);
            changed = (orders.count && ore_craft_begin(it->stage, orders, &crafter[i])) ||
                changed;
        }

        if (ecs_os_memcmp_t(&before, &crafter[i], OreCrafter)) {
            ecs_modified(it->stage, it->entities[i], OreCrafter);
        }
    }

    if (changed) {
        ecs_singleton_modified(it->stage, OreCraftBook);
    }

    ecs_iter_skip(it);
}

/** Settle the order book and update what it shows: the marks of its orders and entries and the
 * rows. Runs only when the order book, the inventory or a worker changed; immediate, so what it
 * removes is gone before it marks the rest.
 *
 * @param it Iterator with OreCraftBook and OreInventory, while playing; its context is an
 * ore_craft_update_t
 */
static void OreCraftUpdate(
    ecs_iter_t *it)
{
    ore_craft_update_t *ctx = it->ctx;
    const OreCraftBook *book = ecs_singleton_get(it->world, OreCraftBook);
    OreCraftBook next;
    bool changed;
    if (!book || (!ecs_iter_changed(it) && !ecs_query_changed(ctx->crafters))) {
        goto done;
    }

    next = *book;
    changed = ore_craft_settle(it->world, &next);
    ore_craft_refresh(it->world, &next, ctx);
    book = ecs_singleton_get(it->world, OreCraftBook);
    if (changed || ecs_os_memcmp_t(book, &next, OreCraftBook)) {
        *ecs_singleton_get_mut(it->world, OreCraftBook) = next;
        ecs_singleton_modified(it->world, OreCraftBook);
    }

done:
    return;
}

/** Check for every item prefab with a recipe whether ordering one unit would succeed now, and
 * count the flips in OreCanOrderFlips. Runs only for the items whose OreCanOrder changed, or all
 * of them when the order book or the inventory did.
 *
 * @param it Iterator over the items with a recipe, with OreCraftBook and OreInventory, while
 * playing
 */
static void OreCanOrderUpdate(
    ecs_iter_t *it)
{
    OreCanOrder *can = ecs_field(it, OreCanOrder, 0);
    const OreCraftBook *book = ecs_field(it, OreCraftBook, 2);
    OreCanOrderFlips *flips = ecs_singleton_get_mut(it->world, OreCanOrderFlips);
    ore_craft_limits_t limits;
    ore_plan_t plan;
    int32_t i, demand, count;
    bool value;
    if (!flips || !ecs_iter_changed(it)) {
        ecs_iter_skip(it);
        goto done;
    }

    limits = ore_craft_limits(it->world);
    count = flips->count;
    for (i = 0; i < it->count; i ++) {
        value = ore_craft_context(it->world, book, &limits, it->entities[i], false, false,
            &plan, &demand);
        if (can[i].value != value) {
            can[i].value = value;
            ecs_modified(it->stage, it->entities[i], OreCanOrder);
            flips->count ++;
        }
    }

    if (flips->count != count) {
        ecs_singleton_modified(it->stage, OreCanOrderFlips);
    }

done:
    return;
}

/** Compute the raw ore of the item OreNeeds names. Runs only when OreNeeds, the order book or
 * the inventory changed.
 *
 * @param it Iterator with OreNeeds, OreCraftBook and OreInventory, while playing
 */
static void OreNeedsUpdate(
    ecs_iter_t *it)
{
    const OreNeeds *needs = ecs_field(it, OreNeeds, 0);
    const OreCraftBook *book = ecs_field(it, OreCraftBook, 1);
    ore_craft_limits_t limits;
    OreNeed ores[ORE_RAW_ORES];
    OreNeeds *out;
    int32_t count;
    if (!ecs_iter_changed(it)) {
        goto done;
    }

    limits = ore_craft_limits(it->world);
    ecs_os_memset(ores, 0, ECS_SIZEOF(ores));
    count = ore_craft_needs(it->world, book, &limits, needs->item, ores);
    if (count != needs->count || ecs_os_memcmp(ores, needs->ores, ECS_SIZEOF(ores))) {
        out = ecs_singleton_get_mut(it->world, OreNeeds);
        ecs_os_memcpy(out->ores, ores, ECS_SIZEOF(ores));
        out->count = count;
        ecs_singleton_modified(it->stage, OreNeeds);
    }

done:
    return;
}

/** Order units of an item from a script, see ore_craft_order; only while playing.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The item, an entity, and the units, an i32
 * @param result Receives the units ordered, an i32
 */
static void ore_craft_order_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(int32_t*)result->ptr = ore_state_is(ctx->world, OreGameStatePlaying) ?
        ore_craft_order(ctx->world, *(ecs_entity_t*)argv[0].ptr, *(int32_t*)argv[1].ptr) : 0;
}

/** Take one unit off an order from a script, see ore_craft_cancel; only while playing.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The order, an entity
 * @param result Receives whether a unit was taken off, a bool
 */
static void ore_craft_cancel_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(bool*)result->ptr = ore_state_is(ctx->world, OreGameStatePlaying) &&
        ore_craft_cancel(ctx->world, *(ecs_entity_t*)argv[0].ptr);
}

/** Free the context of OreCraftUpdate.
 *
 * @param ptr The ore_craft_update_t
 */
static void ore_craft_update_free(
    void *ptr)
{
    ore_craft_update_t *ctx = ptr;
    ecs_vec_fini_t(NULL, &ctx->marks, ore_order_marks_t);
    ecs_os_free(ctx);
}

void ore_craft_import(
    ecs_world_t *world)
{
    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t state = ecs_id(OreGameState);
    ecs_id_t playing = ore_state_pair(world, OreGameStatePlaying);
    ore_craft_update_t *update = ecs_os_calloc_t(ore_craft_update_t);

    box_types_default(world, OreCraftOrder, { .row = -1 });
    box_types_default(world, OreCraftEntry, { .row = -1 });
    ecs_add_pair(world, ecs_id(OreCanOrder), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(OreRecipe), EcsWith, ecs_id(OreCanOrder));
    ecs_singleton_ensure(world, OreCraftBook);
    ecs_singleton_ensure(world, OreCanOrderFlips);
    ecs_singleton_ensure(world, OreNeeds);

    update->crafters = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "OreCraftCrafters" }),
        .terms = {{ .id = ecs_id(OreCrafter), .src.id = EcsSelf, .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto,
        .flags = EcsQueryDetectChanges
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OreCrafterRemove" }),
        .query.terms = {
            { .id = ecs_id(OreCrafter) },
            { .id = ecs_id(OreCraftBook), .src.id = ecs_id(OreCraftBook), .inout = EcsInOut }
        },
        .events = { EcsOnRemove },
        .callback = OreCrafterRemove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreCraftWork" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreCrafter), .src.id = EcsSelf },
            { .id = ecs_id(OreCraftBook), .src.id = ecs_id(OreCraftBook),
              .inout = EcsInOutNone },
            { .id = playing, .src.id = state }
        },
        .callback = OreCraftWork
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreCraftUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreCraftBook), .src.id = ecs_id(OreCraftBook), .inout = EcsIn },
            { .id = ecs_id(OreInventory), .src.id = ecs_id(OreInventory), .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .query.cache_kind = EcsQueryCacheAuto,
        .query.flags = EcsQueryDetectChanges,
        .callback = OreCraftUpdate,
        .immediate = true,
        .ctx = update,
        .ctx_free = ore_craft_update_free
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreCanOrderUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreCanOrder), .src.id = EcsSelf },
            { .id = ecs_id(OreRecipe), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(OreCraftBook), .src.id = ecs_id(OreCraftBook), .inout = EcsIn },
            { .id = EcsPrefab, .oper = EcsOptional },
            { .id = playing, .src.id = state },
            { .id = ecs_id(OreInventory), .src.id = ecs_id(OreInventory), .inout = EcsIn }
        },
        .query.cache_kind = EcsQueryCacheAuto,
        .query.flags = EcsQueryDetectChanges,
        .callback = OreCanOrderUpdate
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreNeedsUpdate" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreNeeds), .src.id = ecs_id(OreNeeds), .inout = EcsIn },
            { .id = ecs_id(OreCraftBook), .src.id = ecs_id(OreCraftBook), .inout = EcsIn },
            { .id = ecs_id(OreInventory), .src.id = ecs_id(OreInventory), .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .query.cache_kind = EcsQueryCacheAuto,
        .query.flags = EcsQueryDetectChanges,
        .callback = OreNeedsUpdate
    });

    ecs_function(world, {
        .name = "craft_order",
        .parent = module,
        .return_type = ecs_id(ecs_i32_t),
        .params = {
            { .name = "item", .type = ecs_id(ecs_entity_t) },
            { .name = "count", .type = ecs_id(ecs_i32_t) }
        },
        .callback = ore_craft_order_function
    });

    ecs_function(world, {
        .name = "craft_cancel",
        .parent = module,
        .return_type = ecs_id(ecs_bool_t),
        .params = {{ .name = "order", .type = ecs_id(ecs_entity_t) }},
        .callback = ore_craft_cancel_function
    });
}
