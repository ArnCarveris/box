/**
 * @file health_bars.c
 * @brief The health bars over the damaged buildings and the damaged astronaut: a HealthBar
 * instance per damaged building or astronaut, its fraction in step with the health, and the view
 * of the bars shown while playing.
 *
 * box.projection anchors a bar to the model box (OreModelBox) of its owner and sizes it every
 * frame, so the astronaut's bar follows it as it moves; the game only creates, updates and deletes
 * bars when the health changes, writes only the fraction of a bar that exists, and
 * (OreBarOf, owner) deletes a bar with its owner.
 */

#include "game.h"

/** 64 bit words of the largest HealthBar value a bar writes its fraction to */
#define ORE_HEALTH_BAR_WORDS (16)

/** Offset of the frac prop in the HealthBar template, resolved once per template. */
typedef struct ore_health_bar_frac_t {
    ecs_entity_t bar;     /**< The template the offset is of */
    int32_t offset;       /**< Offset of frac, -1 when the template has none */
} ore_health_bar_frac_t;

/** Free the offset of the frac prop.
 *
 * @param ctx The ore_health_bar_frac_t
 */
static void ore_health_bar_frac_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Set all props of the HealthBar template on a new bar.
 *
 * @param world The world
 * @param bars The health bars singleton
 * @param bar The bar
 * @param building The building or astronaut of the bar
 * @param box Its model box, NULL for none
 * @param frac Fraction of the health left
 */
static void ore_health_bar_create(
    ecs_world_t *world,
    const OreHealthBars *bars,
    ecs_entity_t bar,
    ecs_entity_t building,
    const OreModelBox *box,
    float frac)
{
    const ecs_world_t *real = ecs_get_world(world);
    const ecs_type_info_t *ti = ecs_get_type_info(real, bars->bar);
    ecs_value_t value;
    ecs_meta_cursor_t cur;
    if (!ti) {
        goto done;
    }

    value = ecs_value_new(real, bars->bar);
    cur = ecs_meta_cursor(real, bars->bar, value.ptr);
    ecs_meta_push(&cur);
    ecs_meta_member(&cur, "building");
    ecs_meta_set_entity(&cur, building);
    ecs_meta_member(&cur, "view");
    ecs_meta_set_entity(&cur, bars->world);
    ecs_meta_member(&cur, "w");
    ecs_meta_set_float(&cur, box ? box->w : 0);
    ecs_meta_member(&cur, "d");
    ecs_meta_set_float(&cur, box ? box->d : 0);
    ecs_meta_member(&cur, "h");
    ecs_meta_set_float(&cur, box ? box->h : 0);
    ecs_meta_member(&cur, "frac");
    ecs_meta_set_float(&cur, frac);
    ecs_meta_pop(&cur);
    ecs_set_id(world, bar, bars->bar, (size_t)ti->size, value.ptr);
    ecs_value_fini(real, &value);
done:
    return;
}

/** Get the offset of the frac prop of the HealthBar template.
 *
 * @param world The world
 * @param cache The offset resolved last
 * @param bar The HealthBar template
 * @return The offset, -1 when the template has no float frac
 */
static int32_t ore_health_bar_frac(
    const ecs_world_t *world,
    ore_health_bar_frac_t *cache,
    ecs_entity_t bar)
{
    if (cache->bar != bar) {
        const EcsStruct *st = ecs_get(world, bar, EcsStruct);
        int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
        const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
        cache->bar = bar;
        cache->offset = -1;
        for (i = 0; i < count; i ++) {
            if (!ecs_os_strcmp(members[i].name, "frac") && members[i].type == ecs_id(ecs_f32_t)) {
                cache->offset = members[i].offset;
            }
        }
    }

    return cache->offset;
}

/** Set the frac prop of a bar to a copy of its HealthBar value, whose props are plain values,
 * without a heap allocation.
 *
 * @param world The world or stage
 * @param bar The bar
 * @param template The HealthBar template
 * @param offset Offset of frac
 * @param frac Fraction of the health left
 */
static void ore_health_bar_set_frac(
    ecs_world_t *world,
    ecs_entity_t bar,
    ecs_entity_t template,
    int32_t offset,
    float frac)
{
    const ecs_world_t *real = ecs_get_world(world);
    const ecs_type_info_t *ti = ecs_get_type_info(real, template);
    const void *cur = ecs_get_id(real, bar, template);
    uint64_t value[ORE_HEALTH_BAR_WORDS];
    if (!ti || !cur || ti->size > ECS_SIZEOF(value) || offset + ECS_SIZEOF(float) > ti->size) {
        goto done;
    }

    ecs_os_memcpy(value, cur, ti->size);
    *(float*)ECS_OFFSET(value, offset) = frac;
    ecs_set_id(world, bar, template, (size_t)ti->size, value);
done:
    return;
}

/** Keep the bar of a building or the astronaut in step with its health: create it when it is
 * damaged, write its fraction when the shown one differs, delete it at full health or at 0 (the
 * death of the astronaut), and while the astronaut is aboard the rocket, hidden. Change
 * detection skips the tables whose health did not change.
 *
 * @param it Iterator over the buildings and astronauts
 */
static void OreHealthBarSync(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->stage;
    const ecs_world_t *real = ecs_get_world(world);
    const OreHealth *health = ecs_field(it, OreHealth, 0);
    const OreHealthBars *bars = ecs_singleton_get(real, OreHealthBars);
    ecs_entity_t root = bars && bars->root && ecs_is_alive(real, bars->root) ? bars->root : 0;
    bool ready = root && bars->bar && ecs_is_alive(real, bars->bar);
    int32_t i, offset = ready ? ore_health_bar_frac(real, it->ctx, bars->bar) : -1;
    if (!ecs_iter_changed(it)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        OreHealthBar *link = ecs_get_mut(world, e, OreHealthBar);
        ecs_entity_t bar = link->bar && ecs_is_alive(real, link->bar) ? link->bar : 0;
        float max = health[i].max, value = health[i].value, frac;
        bool damaged = max > 0 && value > 0 && value < max &&
            !(ecs_has(real, e, OrePlayer) && ore_rocket_aboard(real));
        if (!damaged || !ready) {
            if (bar) {
                ecs_delete(world, bar);
            }

            link->bar = 0;
            continue;
        }

        frac = value / max;
        if (!bar) {
            bar = ecs_new_w_pair(world, EcsChildOf, root);
            ecs_add_pair(world, bar, OreBarOf, e);
            link->bar = bar;
            link->frac = frac;
            ore_health_bar_create(world, bars, bar, e, ecs_get(real, e, OreModelBox), frac);
        } else if (link->frac != frac && offset >= 0) {
            ore_health_bar_set_frac(world, bar, bars->bar, offset, frac);
            link->frac = frac;
        }
    }

done:
    return;
}

/** Show the view of the health bars while playing and hide it in every other state, by giving
 * it its camera or none. Runs every frame in every state and writes only a change.
 *
 * @param it Iterator with the OreHealthBars singleton
 */
static void OreHealthBarsShow(
    ecs_iter_t *it)
{
    const OreHealthBars *bars = ecs_field(it, OreHealthBars, 0);
    ecs_entity_t camera = ore_state_is(it->world, OreGameStatePlaying) ? bars->camera : 0;
    View *view = NULL;
    if (bars->view && ecs_is_alive(it->world, bars->view)) {
        view = ecs_get_mut(it->world, bars->view, View);
    }

    if (view && view->camera != camera) {
        view->camera = camera;
        ecs_modified(it->stage, bars->view, View);
    }
}

void ore_health_bars_import(
    ecs_world_t *world)
{
    ecs_add_pair(world, ecs_id(OreModelBox), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(OreBuilding), EcsWith, ecs_id(OreHealthBar));
    ecs_add_pair(world, ecs_id(OrePlayer), EcsWith, ecs_id(OreHealthBar));
    ecs_add_pair(world, OreBarOf, EcsOnDeleteTarget, EcsDelete);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreHealthBarSync" }),
        .phase = EcsPostUpdate,
        .query.terms = {
            { .id = ecs_id(OreHealth), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(OreHealthBar), .src.id = EcsSelf, .inout = EcsInOutNone },
            { .id = ecs_id(OreBuilding), .src.id = EcsSelf, .inout = EcsInOutNone,
              .oper = EcsOr },
            { .id = ecs_id(OrePlayer), .src.id = EcsSelf, .inout = EcsInOutNone }
        },
        .query.cache_kind = EcsQueryCacheAuto,
        .query.flags = EcsQueryDetectChanges,
        .ctx = ecs_os_calloc_t(ore_health_bar_frac_t),
        .ctx_free = ore_health_bar_frac_free,
        .callback = OreHealthBarSync
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreHealthBarsShow" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(OreHealthBars), .src.id = ecs_id(OreHealthBars), .inout = EcsIn }
        },
        .callback = OreHealthBarsShow
    });
}
