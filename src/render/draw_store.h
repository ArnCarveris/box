/**
 * @file render/draw_store.h
 * @brief Instance pages of the batches and the slots no shape entity owns: the store and slot
 * allocator (store.c) and the card slots of the impostors and instance lookups (slots.c).
 */

#ifndef BOX_RENDER_DRAW_STORE_H
#define BOX_RENDER_DRAW_STORE_H

#include "draw.h"

/** Create the state of the impostor cards.
 *
 * @param d The state
 */
void box_draws_cards_init(
    box_render_draws_t *d);

/** Free the state of the impostor cards.
 *
 * @param d The state
 */
void box_draws_cards_fini(
    box_render_draws_t *d);

/** Mark the card of an entity as changed when the entity is an instance with a card, or every
 * card of an impostor when the entity is the prefab of its cards.
 *
 * @param d The state
 * @param e The entity
 * @param kinds box_draw_kind_t, the streams the change writes
 */
void box_draws_card_mark(
    box_render_draws_t *d,
    ecs_entity_t e,
    uint8_t kinds);

/** Get the slot record of an entity in a batch: the card of an instance in a card batch, else
 * the DrawSlot of the shape.
 *
 * @param world The world
 * @param d The state
 * @param b The batch
 * @param e The entity of a slot of the batch
 * @return The slot record, NULL for none
 */
DrawSlot* box_draws_slot_of(
    ecs_world_t *world,
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    ecs_entity_t e);

/** Get the range of the shapes of an entity that is an instance with a card: its own range,
 * with the far end no farther than the distance of the impostor and its fade.
 *
 * @param d The state, NULL without the draw extract
 * @param e The entity
 * @param own The DrawRange of the entity, owned or inherited, NULL for none
 * @param out Receives the range of an instance with a card
 * @param key Receives the range settings used by the batch
 * @return out for an instance with a card, else own
 */
const DrawRange* box_draws_card_range(
    const box_render_draws_t *d,
    ecs_entity_t e,
    const DrawRange *own,
    DrawRange *out,
    box_draw_key_t *key);

/** Get the range of the shapes of an instance of the prefab of an impostor with cards: its own
 * range, with the far end no farther than the distance of the impostor and its fade.
 *
 * @param d The state
 * @param impostor The entity with the Impostor, 0 for none
 * @param own The DrawRange of the shape, owned or inherited, NULL for none
 * @param out Receives the range when the impostor has cards
 * @param key Receives the range settings used by the batch
 * @return out when the impostor has cards, else own
 */
const DrawRange* box_draws_impostor_range(
    const box_render_draws_t *d,
    ecs_entity_t impostor,
    const DrawRange *own,
    DrawRange *out,
    box_draw_key_t *key);

/** Find the key, mesh and material of the cards of an impostor that draw the records of GPU
 * placement of an area beyond the distance of the impostor, in placed batches.
 *
 * @param world The world
 * @param d The state
 * @param area The pcg.Area entity
 * @param impostor The prefab with the Impostor
 * @param s Fade and tints of the record and its ancestors
 * @param key Receives the key
 * @param shape Receives the mesh of the cards
 * @param material Receives the material of the cards, which points at the tints of s
 * @param material_id Receives the slot of the material table
 * @return Whether the impostor has cards that draw
 */
bool box_draws_placed_card(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t area,
    ecs_entity_t impostor,
    const DrawSlot *s,
    box_draw_key_t *key,
    ShapeMesh *shape,
    box_draw_material_t *material,
    uint32_t *material_id);

/** Track a source of the cached appearance of a placed part.
 *
 * @param world The world
 * @param d Draw extraction state
 * @param e Entity to inspect
 */
void box_draws_placed_source(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Invalidate cached placements when a tracked source changes.
 *
 * @param it System or observer iterator
 */
void BoxDrawsPlacedOnChange(
    ecs_iter_t *it);

/** Create the state of the slots of the records of GPU placement.
 *
 * @param d The state
 */
void box_draws_placed_init(
    box_render_draws_t *d);

/** Register the observers of the changes of prefabs and disabled entities, whose parts the
 * placed batches draw.
 *
 * @param world The world
 */
void box_draws_placed_observers(
    ecs_world_t *world);

/** Find the keys and shading of the parts of the placed batches again in the next update.
 *
 * @param d The state
 */
void box_draws_placed_changed(
    box_render_draws_t *d);

/** Free the state of the slots of the records of GPU placement.
 *
 * @param d The state
 */
void box_draws_placed_fini(
    box_render_draws_t *d);

/** Bring the slots of the records of GPU placement that draw without entities up to date with
 * the tiles of the areas: a slot per part of the prefab of each record that draws.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_placed_update(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Move the handle of the last slot of a placed batch into a slot it vacates.
 *
 * @param d The state
 * @param b The placed batch
 * @param last The last slot
 * @param slot The slot it moves to
 * @return The DrawSlot of the handle, whose slot the caller sets
 */
DrawSlot* box_draws_placed_moved(
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t last,
    int32_t slot);

/** Bring the changed cards into the batches of their keys and write their instances, then the
 * slots of the records of GPU placement. The cards of the batches that upload every frame are
 * written every frame.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_cards_update(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Set the cards of an impostor (ImpostorDraw): the prefab whose mesh and material they draw
 * and the distance beyond which they draw, or remove every card of the impostor.
 *
 * A change of the prefab or the range writes the cards again; a change of the range also gives
 * the shapes below the instances their new far end.
 *
 * @param world The world
 * @param d The state, NULL without the draw extract
 * @param impostor The entity with the Impostor
 * @param card The prefab of the cards, 0 to remove the cards of the impostor
 * @param distance Distance beyond which the cards draw, which the instances end at
 * @param fade Half width of the crossfade around the distance
 * @param height Orthographic view height for the impostor transition
 */
void box_draws_impostor(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t impostor,
    ecs_entity_t card,
    float distance,
    float fade,
    float height);

/** Give an instance of the prefab of an impostor a card: a slot in the card batch of the
 * impostor at the transform of the instance, which no entity holds. Nothing happens when the
 * instance has a card or the impostor has no cards (box_draws_impostor).
 *
 * @param d The state, NULL without the draw extract
 * @param impostor The entity with the Impostor
 * @param inst The instance
 */
void box_draws_card_add(
    box_render_draws_t *d,
    ecs_entity_t impostor,
    ecs_entity_t inst);

/** Remove the card of an instance, giving back its slot at once.
 *
 * @param world The world
 * @param d The state, NULL without the draw extract
 * @param inst The instance, which may be gone
 */
void box_draws_card_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t inst);

/** Count the cards of an impostor.
 *
 * @param d The state, NULL without the draw extract
 * @param impostor The entity with the Impostor
 * @return The cards of the instances of the impostor
 */
int32_t box_draws_impostor_cards(
    const box_render_draws_t *d,
    ecs_entity_t impostor);

/** Remove the cards of an impostor whose instances are gone or no longer instances of it.
 *
 * @param world The world
 * @param d The state
 * @param impostor The entity with the Impostor
 */
void box_draws_cards_prune(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t impostor);

/** Get the slot of the card of an instance.
 *
 * @param d The state
 * @param inst The instance
 * @return The slot, NULL when the instance has no card
 */
const DrawSlot* box_draws_card(
    const box_render_draws_t *d,
    ecs_entity_t inst);

/** Initialize a store of instance pages, without pages. Its pages hold and its batches keep at
 * most the chunk of its layout (box_draws_layout_chunk).
 *
 * @param s The store
 * @param layout Buffers of a page and their strides
 * @param base Handle of the first buffer of the first page
 */
void box_draws_store_init(
    box_draw_store_t *s,
    const box_draw_layout_t *layout,
    uint32_t base);

/** Release the memory of a store. The buffers of its pages are not released.
 *
 * @param s The store
 */
void box_draws_store_fini(
    box_draw_store_t *s);

/** Forget every page and run, after a new backend that has none of their buffers.
 *
 * @param s The store
 */
void box_draws_store_reset(
    box_draw_store_t *s);

/** Get the handle of a buffer of a page.
 *
 * @param s The store
 * @param page Index of the page
 * @param stream Buffer of the page
 * @return The handle
 */
uint32_t box_draws_store_handle(
    const box_draw_store_t *s,
    int32_t page,
    int32_t stream);

/** Hand out a run of slots, first fit at the lowest offset of the lowest page, starting a
 * page when none has room.
 *
 * @param s The store
 * @param count Slots of the run
 * @param page Receives the index of the page
 * @param first Receives the first slot of the run
 */
void box_draws_store_alloc(
    box_draw_store_t *s,
    uint32_t count,
    int32_t *page,
    uint32_t *first);

/** Extend a run that ends at the top of its page in place, when the page has the slots.
 *
 * @param s The store
 * @param page Index of the page
 * @param first First slot of the run
 * @param count Slots of the run
 * @param extend Slots of the run after it is extended
 * @return Whether the run was extended
 */
bool box_draws_store_extend(
    box_draw_store_t *s,
    int32_t page,
    uint32_t first,
    uint32_t count,
    uint32_t extend);

/** Free a run, merging it with the free slots next to it. A page without runs is released in
 * the packet, except the first page.
 *
 * @param s The store
 * @param p The packet
 * @param page Index of the page
 * @param first First slot of the run
 * @param count Slots of the run
 */
void box_draws_store_free(
    box_draw_store_t *s,
    box_render_packet_t *p,
    int32_t page,
    uint32_t first,
    uint32_t count);

/** Slots of the smallest growth step at or above a count: from a capacity, at least
 * BOX_DRAWS_MIN_CAPACITY, each step adds half and rounds up to BOX_DRAWS_GROW_ALIGN slots. From
 * the minimum the steps are 16, 24, 36, 56, 84, 128, 192, 288, ...
 *
 * A batch that outgrows its run grows to the step at or above its count, so a run of 1,000
 * slots grows to 1,460. From its own count, the result is the count rounded up to
 * BOX_DRAWS_GROW_ALIGN slots, at least BOX_DRAWS_MIN_CAPACITY (box_draws_reserve).
 *
 * @param capacity Slots to grow from, 0 for the minimum
 * @param count Slots the result holds at least
 * @return Slots of the step
 */
uint32_t box_draws_grow(
    uint32_t capacity,
    uint32_t count);

/** Make the buffers of a page hold its runs, creating them again up to the slots of the page.
 *
 * A page's first buffers hold its top, rounded up to BOX_DRAWS_GROW_ALIGN slots and at least
 * BOX_DRAWS_MIN_CAPACITY. A page that outgrows them grows by half, or to its top when that is
 * more, which keeps the copies of a page that grows step by step in proportion to its slots.
 *
 * A buffer created again keeps the bytes of the buffer it replaces (BOX_RENDER_BUFFER_KEEP), so
 * the runs of the page keep their instances; a buffer created for the first time has none.
 *
 * @param s The store
 * @param p The packet
 * @param page Index of the page
 * @return Whether the buffers were created
 */
bool box_draws_store_reserve(
    box_draw_store_t *s,
    box_render_packet_t *p,
    int32_t page);

/** Add the slots and the bytes per stream of the page buffers of a store.
 *
 * Only the pages alive whose buffers are created count, with the slots their buffers hold.
 *
 * @param s The store
 * @param slots Incremented by the slots of the page buffers
 * @param bytes Incremented by the bytes of the page buffers, per stream
 */
void box_draws_store_memory(
    const box_draw_store_t *s,
    int64_t *slots,
    int64_t bytes[BOX_DRAWS_STREAMS]);

/** Get a page of a store.
 *
 * @param s The store
 * @param page Index of the page
 * @return The page
 */
box_draw_page_t* box_draws_store_page(
    box_draw_store_t *s,
    int32_t page);

#endif
