/**
 * @file render/particle_pools.c
 * @brief The pools of the particle extract and the accounting of their particles.
 *
 * A pool is a first fit range of the arena, freed back merged with its free neighbors. Lifetimes
 * are whole microseconds drawn from the seed, so the extract knows when each particle dies: it
 * frees and picks slots and counts the live particles without reading the GPU back.
 */

#include "particle_pools.h"
#include "../geometry/mesh_cache.h"

/** Slots of the smallest pool */
#define BOX_PARTICLE_CLASS_MIN (64u)

/** Slots of the arena when it is created */
#define BOX_PARTICLE_ARENA_MIN (16384u)

/** Check whether a death comes before another, by clock and then by slot.
 *
 * @param a The first death
 * @param b The second death
 * @return Whether a comes first
 */
static bool box_particles_before(
    const box_particle_death_t *a,
    const box_particle_death_t *b)
{
    return a->clock < b->clock || (a->clock == b->clock && a->slot < b->slot);
}

/** Add a death to the heap of a pool.
 *
 * @param pool The pool
 * @param clock Clock at which the particle dies
 * @param slot Slot of the particle
 */
static void box_particles_heap_push(
    box_particle_pool_t *pool,
    uint64_t clock,
    uint32_t slot)
{
    int32_t i = ecs_vec_count(&pool->deaths);
    box_particle_death_t *heap;
    ecs_vec_append_t(NULL, &pool->deaths, box_particle_death_t);
    heap = ecs_vec_first_t(&pool->deaths, box_particle_death_t);
    box_particle_death_t d = { .clock = clock, .slot = slot };
    while (i > 0) {
        int32_t parent = (i - 1) / 2;
        if (!box_particles_before(&d, &heap[parent])) {
            break;
        }

        heap[i] = heap[parent];
        i = parent;
    }

    heap[i] = d;
}

/** Remove the first death from the heap of a pool.
 *
 * @param pool The pool, with at least one death
 * @return The death
 */
static box_particle_death_t box_particles_heap_pop(
    box_particle_pool_t *pool)
{
    box_particle_death_t *heap = ecs_vec_first_t(&pool->deaths, box_particle_death_t);
    int32_t count = ecs_vec_count(&pool->deaths) - 1, i = 0;
    box_particle_death_t result = heap[0], last = heap[count];
    ecs_vec_remove_last(&pool->deaths);
    while (count) {
        int32_t child = 2 * i + 1;
        if (child >= count) {
            break;
        }

        if (child + 1 < count && box_particles_before(&heap[child + 1], &heap[child])) {
            child ++;
        }

        if (!box_particles_before(&heap[child], &last)) {
            break;
        }

        heap[i] = heap[child];
        i = child;
    }

    if (count) {
        heap[i] = last;
    }

    return result;
}

uint32_t box_particles_class(
    int32_t max)
{
    uint32_t result = BOX_PARTICLE_CLASS_MIN;
    while (result < (uint32_t)max) {
        result *= 2;
    }

    return result;
}

/** Give a range back to the free ranges of the arena, merged with the free ranges it touches.
 *
 * @param s The state
 * @param base First slot of the range
 * @param slots Slots of the range
 */
static void box_particles_range_put(
    box_render_particles_t *s,
    uint32_t base,
    uint32_t slots)
{
    box_particle_range_t *ranges = ecs_vec_first_t(&s->free_ranges, box_particle_range_t);
    int32_t count = ecs_vec_count(&s->free_ranges), lo = 0, hi = count;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (ranges[mid].base < base) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    bool before = lo > 0 && ranges[lo - 1].base + ranges[lo - 1].slots == base;
    bool after = lo < count && base + slots == ranges[lo].base;
    if (before && after) {
        ranges[lo - 1].slots += slots + ranges[lo].slots;
        ecs_vec_remove_ordered_t(&s->free_ranges, box_particle_range_t, lo);
    } else if (before) {
        ranges[lo - 1].slots += slots;
    } else if (after) {
        ranges[lo].base = base;
        ranges[lo].slots += slots;
    } else {
        ecs_vec_append_t(NULL, &s->free_ranges, box_particle_range_t);
        ranges = ecs_vec_first_t(&s->free_ranges, box_particle_range_t);
        ecs_os_memmove_n(&ranges[lo + 1], &ranges[lo], box_particle_range_t, count - lo);
        ranges[lo] = (box_particle_range_t){ .base = base, .slots = slots };
    }
}

/** Find the first free range of the arena that holds a number of slots, the arena buffer
 * created again twice as large with its particles kept as long as none does.
 *
 * @param s The state
 * @param p The packet, receives the arena when it grows
 * @param slots The slots
 * @return Index of the free range, -1 when no range of the largest arena holds them
 */
static int32_t box_particles_range_fit(
    box_render_particles_t *s,
    box_render_packet_t *p,
    uint32_t slots)
{
    uint32_t capacity = s->arena_capacity;
    int32_t i, result = -1;
    for (;;) {
        for (i = 0; i < ecs_vec_count(&s->free_ranges); i ++) {
            if (ecs_vec_get_t(&s->free_ranges, box_particle_range_t, i)->slots >= slots) {
                result = i;
                goto done;
            }
        }

        if (capacity >= BOX_RENDER_PARTICLE_ARENA_MAX) {
            goto done;
        }

        uint32_t grown = capacity ? capacity * 2 : BOX_PARTICLE_ARENA_MIN;
        grown = grown < BOX_RENDER_PARTICLE_ARENA_MAX ? grown : BOX_RENDER_PARTICLE_ARENA_MAX;
        box_particles_range_put(s, capacity, grown - capacity);
        capacity = grown;
    }

done:
    if (capacity != s->arena_capacity) {
        box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
            BOX_RENDER_CREATE, BOX_RENDER_BUFFER_PARTICLE_FIRST,
            sizeof(box_render_buffer_desc_t));
        desc->size = (uint64_t)capacity * BOX_RENDER_PARTICLE_SIZE;
        desc->usage = BOX_RENDER_BUFFER_STORAGE | BOX_RENDER_BUFFER_KEEP;
        s->arena_capacity = capacity;
    }

    return result;
}

void box_particles_arena_release(
    box_render_particles_t *s,
    box_render_packet_t *p)
{
    int32_t i;
    if (s->arena_capacity && !s->arena_used) {
        box_render_packet_resource(p, BOX_RENDER_BUFFER, BOX_RENDER_DESTROY,
            BOX_RENDER_BUFFER_PARTICLE_FIRST, 0);
        ecs_vec_clear(&s->free_ranges);
        s->arena_capacity = 0;
    }

    for (i = 0; i < ecs_vec_count(&s->tables); i ++) {
        if (ecs_vec_get_t(&s->tables, box_particle_table_t, i)->refs) {
            break;
        }
    }

    if (s->table_capacity && i == ecs_vec_count(&s->tables)) {
        box_render_packet_resource(p, BOX_RENDER_BUFFER, BOX_RENDER_DESTROY,
            BOX_RENDER_BUFFER_PARTICLE_TABLE_FIRST, 0);
        ecs_vec_clear(&s->tables);
        s->table_capacity = 0;
    }
}

uint32_t box_particles_range_slots(
    const box_particle_pool_t *pool)
{
    return pool->capacity + (pool->card ? box_particle_card_slots(pool->capacity) : 0u);
}

bool box_particles_range_alloc(
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool)
{
    uint32_t slots = box_particles_range_slots(pool);
    int32_t index = box_particles_range_fit(s, p, slots);
    bool result = index >= 0;
    if (!result) {
        if (!s->arena_full) {
            ecs_err("particle pools need %u slots more, the arena of %u has %u free",
                slots, BOX_RENDER_PARTICLE_ARENA_MAX,
                BOX_RENDER_PARTICLE_ARENA_MAX - s->arena_used);
        }

        s->arena_full = true;
        goto done;
    }

    box_particle_range_t *r = ecs_vec_get_t(&s->free_ranges, box_particle_range_t, index);
    pool->base = r->base;
    pool->range = slots;
    pool->fresh = true;
    r->base += slots;
    r->slots -= slots;
    if (!r->slots) {
        ecs_vec_remove_ordered_t(&s->free_ranges, box_particle_range_t, index);
    }

    s->arena_used += slots;
    s->arena_full = false;
done:
    return result;
}

void box_particles_range_free(
    box_render_particles_t *s,
    box_particle_pool_t *pool)
{
    if (pool->range) {
        box_particles_range_put(s, pool->base, pool->range);
        s->arena_used -= pool->range;
    }

    pool->range = 0;
}

void box_particles_empty(
    box_particle_pool_t *pool)
{
    pool->clock = 0;
    pool->carry = 0;
    pool->next = 0;
    pool->live = 0;
    pool->used = 0;
    pool->frame[0] = pool->frame[1] = pool->frame[2] = 0;
    ecs_vec_clear(&pool->deaths);
    ecs_vec_clear(&pool->free_slots);
}

void box_particles_table_free(
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool)
{
    (void)p;
    if (pool->table && pool->table <= (uint32_t)ecs_vec_count(&s->tables)) {
        ecs_vec_get_t(&s->tables, box_particle_table_t, (int32_t)pool->table - 1)->refs --;
    }

    pool->table = 0;
    pool->points = 0;
    pool->table_built = false;
}

box_particle_pool_t* box_particles_pool_new(
    box_render_particles_t *s,
    ecs_entity_t e,
    int32_t max,
    bool card)
{
    box_particle_pool_t *result = ecs_os_calloc_t(box_particle_pool_t);
    result->entity = e;
    result->max = max;
    result->capacity = box_particles_class(max);
    result->card = card;
    result->clocks_stale = true;
    ecs_vec_init_t(NULL, &result->deaths, box_particle_death_t, 0);
    ecs_vec_init_t(NULL, &result->free_slots, uint32_t, 0);
    *ecs_vec_append_t(NULL, &s->pools, box_particle_pool_t*) = result;
    ecs_map_insert_ptr(&s->by_entity, e, result);

    return result;
}

void box_particles_pool_free(
    box_render_particles_t *s,
    box_render_packet_t *p,
    int32_t index)
{
    box_particle_pool_t *pool = *ecs_vec_get_t(&s->pools, box_particle_pool_t*, index);
    if (p) {
        box_particles_range_free(s, pool);
        box_particles_table_free(s, p, pool);
    }

    box_particle_rows_release(&s->curves, &pool->curves.head);
    box_particle_rows_release(&s->curves, &pool->motion.head);
    pool->motion.active = false;

    if (!pool->lingering) {
        ecs_map_remove(&s->by_entity, pool->entity);
    }

    ecs_vec_remove_t(&s->pools, box_particle_pool_t*, index);
    ecs_vec_fini_t(NULL, &pool->deaths, box_particle_death_t);
    ecs_vec_fini_t(NULL, &pool->free_slots, uint32_t);
    ecs_os_free(pool);
}

void box_particles_reset_backend(
    box_render_particles_t *s)
{
    while (ecs_vec_count(&s->pools)) {
        box_particles_pool_free(s, NULL, ecs_vec_count(&s->pools) - 1);
    }

    ecs_vec_clear(&s->free_ranges);
    ecs_vec_clear(&s->tables);
    box_particle_rows_reset(&s->curves);
    s->arena_used = 0;
    s->arena_capacity = 0;
    s->arena_full = false;
    s->table_capacity = 0;
}

void box_particles_table_update(
    ecs_world_t *world,
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool,
    ecs_entity_t e,
    const ParticleEmitter *emitter)
{
    ecs_entity_t source = emitter->source ? emitter->source : e;
    const ShapeMesh *shape = source && ecs_is_alive(world, source)
        ? ecs_get(world, source, ShapeMesh)
        : NULL;
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    uint32_t mesh = shape ? shape->mesh : 0;
    vec3 scale = {0, 0, 0};
    if (shape) {
        glm_vec3_copy(ECS_CONST_CAST(float*, shape->scale), scale);
    }

    if (pool->table_built && pool->table_source == source && pool->table_mesh == mesh &&
        pool->table_seed == emitter->seed && glm_vec3_eqv(scale, pool->table_scale))
    {
        goto done;
    }

    box_particles_table_free(s, p, pool);
    int32_t i, free_slot = -1;
    for (i = 0; i < ecs_vec_count(&s->tables); i ++) {
        box_particle_table_t *t = ecs_vec_get_t(&s->tables, box_particle_table_t, i);
        if (t->refs && t->mesh == mesh && t->seed == emitter->seed &&
            glm_vec3_eqv(t->scale, scale))
        {
            break;
        }

        if (!t->refs && free_slot < 0) {
            free_slot = i;
        }
    }

    if (i == ecs_vec_count(&s->tables)) {
        const box_mesh_t *m = mesh && cache ? box_mesh_cache_get(cache, mesh) : NULL;
        ecs_vec_set_count_t(NULL, &s->points, box_particle_point_t, BOX_PARTICLE_MESH_POINTS);
        int32_t points = box_particle_mesh_table(m, scale, emitter->seed,
            ecs_vec_first(&s->points), BOX_PARTICLE_MESH_POINTS);
        if (!points) {
            goto built;
        }

        i = free_slot >= 0 ? free_slot : ecs_vec_count(&s->tables);
        if (i == ecs_vec_count(&s->tables)) {
            ecs_vec_append_t(NULL, &s->tables, box_particle_table_t);
        }

        box_particle_table_t *t = ecs_vec_get_t(&s->tables, box_particle_table_t, i);
        t->mesh = mesh;
        t->seed = emitter->seed;
        glm_vec3_copy(scale, t->scale);
        t->points = points;
        t->refs = 0;
        if ((uint32_t)ecs_vec_count(&s->tables) > s->table_capacity) {
            uint32_t capacity = s->table_capacity ? s->table_capacity : 4;
            while (capacity < (uint32_t)ecs_vec_count(&s->tables)) {
                capacity *= 2;
            }

            box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
                BOX_RENDER_CREATE, BOX_RENDER_BUFFER_PARTICLE_TABLE_FIRST,
                sizeof(box_render_buffer_desc_t));
            desc->size = (uint64_t)capacity * BOX_PARTICLE_MESH_POINTS *
                sizeof(box_particle_point_t);
            desc->usage = BOX_RENDER_BUFFER_STORAGE | BOX_RENDER_BUFFER_KEEP;
            s->table_capacity = capacity;
        }

        uint32_t size = (uint32_t)points * (uint32_t)sizeof(box_particle_point_t);
        ecs_os_memcpy(box_render_packet_upload(p, BOX_RENDER_BUFFER_PARTICLE_TABLE_FIRST,
            (uint32_t)i * BOX_PARTICLE_MESH_POINTS * (uint32_t)sizeof(box_particle_point_t),
            size), ecs_vec_first(&s->points), (ecs_size_t)size);
    }

    box_particle_table_t *t = ecs_vec_get_t(&s->tables, box_particle_table_t, i);
    t->refs ++;
    pool->table = (uint32_t)i + 1;
    pool->points = t->points;
built:
    pool->table_built = true;
    pool->table_source = source;
    pool->table_mesh = mesh;
    pool->table_seed = emitter->seed;
    glm_vec3_copy(scale, pool->table_scale);
done:
    return;
}

void box_particles_retire(
    box_particle_pool_t *pool)
{
    while (ecs_vec_count(&pool->deaths) &&
        ecs_vec_first_t(&pool->deaths, box_particle_death_t)->clock <= pool->clock)
    {
        box_particle_death_t d = box_particles_heap_pop(pool);
        *ecs_vec_append_t(NULL, &pool->free_slots, uint32_t) = d.slot;
        pool->live --;
    }

    if (!pool->live) {
        pool->used = 0;
        ecs_vec_clear(&pool->free_slots);
    }
}

void box_particles_spawn(
    box_particle_pool_t *pool,
    const ParticleEmitter *emitter,
    uint32_t count,
    uint32_t life_min,
    uint32_t life_span,
    uint32_t *out)
{
    uint32_t k;
    for (k = 0; k < count; k ++) {
        uint32_t life = box_particle_life(emitter->seed, pool->next + k, life_min, life_span);
        uint32_t slot = BOX_RENDER_PARTICLE_NO_SLOT;
        if (life) {
            if (ecs_vec_count(&pool->free_slots)) {
                slot = *ecs_vec_last_t(&pool->free_slots, uint32_t);
                ecs_vec_remove_last(&pool->free_slots);
            } else {
                slot = pool->used ++;
            }

            box_particles_heap_push(pool, pool->clock + life, slot);
            pool->live ++;
        }

        out[k] = slot;
    }
}
