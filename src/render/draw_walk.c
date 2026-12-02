/**
 * @file render/draw_walk.c
 * @brief Walks the changed subtrees of the draws and composes the fade of their shapes.
 *
 * A walk marks every entity below the root of a changed subtree and carries the Opacity and
 * Tint of the ancestors down, so a shape gets its fade without walking up the hierarchy again.
 */

#include "draw.h"
#include "draw_material.h"
#include "draw_order.h"

void box_draws_fade_step(
    const Opacity *opacity,
    const Tint *t,
    float *fade,
    box_draw_tint_t *tint)
{
    if (opacity) {
        *fade *= glm_clamp(opacity->value, 0.0f, 1.0f);
    }

    if (t) {
        float a = (float)t->a / 255.0f;
        float weight = a * tint->keep / 255.0f;
        tint->add[0] += (float)t->r * weight;
        tint->add[1] += (float)t->g * weight;
        tint->add[2] += (float)t->b * weight;
        tint->keep *= 1.0f - a;
    }
}

/** Compose the fade of an entity from the chain of its ancestors with an Opacity or a Tint, in
 * the order of box_draws_fade, so the result is the same.
 *
 * @param d The state
 * @param link Index of the first box_draw_fade_link_t, -1 for none
 * @param tint Receives the tints of the ancestors
 * @return The product of the Opacity of the ancestors
 */
static float box_draws_fade_chain(
    const box_render_draws_t *d,
    int32_t link,
    box_draw_tint_t *tint)
{
    float result = 1.0f;
    *tint = (box_draw_tint_t){ .keep = 1.0f };
    while (link >= 0) {
        const box_draw_fade_link_t *l = ecs_vec_get_t(&d->fade_links, box_draw_fade_link_t, link);
        box_draws_fade_step(l->has_opacity ? &l->opacity : NULL, l->has_tint ? &l->tint : NULL,
            &result, tint);
        link = l->next;
    }

    return result;
}

/** Add an entity in front of a chain of ancestors when it has an Opacity or a Tint.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param next Index of the chain of its ancestors, -1 for none
 * @return Index of the chain of the children of the entity
 */
static int32_t box_draws_fade_link(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    int32_t next)
{
    const Opacity *opacity = ecs_get(world, e, Opacity);
    const Tint *t = ecs_get(world, e, Tint);
    int32_t result = next;
    if (opacity || t) {
        box_draw_fade_link_t *l = ecs_vec_append_t(NULL, &d->fade_links, box_draw_fade_link_t);
        *l = (box_draw_fade_link_t){
            .opacity = opacity ? *opacity : (Opacity){0},
            .tint = t ? *t : (Tint){0},
            .has_opacity = opacity != NULL,
            .has_tint = t != NULL,
            .next = next
        };
        result = ecs_vec_count(&d->fade_links) - 1;
    }

    return result;
}

/** Make the chain of the ancestors of a subtree root with an Opacity or a Tint, from the
 * nearest one up.
 *
 * @param world The world
 * @param d The state
 * @param e The root
 * @return Index of the first link, -1 for none
 */
static int32_t box_draws_fade_root(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e)
{
    int32_t result = -1, last = -1;
    ecs_entity_t cur = ecs_get_parent(world, e);
    while (cur) {
        int32_t link = box_draws_fade_link(world, d, cur, -1);
        if (link >= 0) {
            if (last >= 0) {
                ecs_vec_get_t(&d->fade_links, box_draw_fade_link_t, last)->next = link;
            } else {
                result = link;
            }

            last = link;
        }

        cur = ecs_get_parent(world, cur);
    }

    return result;
}

/** Merge the changed subtrees of the same root into its first one, and remember the index of
 * each root, so a walk that reaches a later root covers it.
 *
 * @param d The state
 */
static void box_draws_walk_pending(
    box_render_draws_t *d)
{
    box_draw_moved_t *moved = ecs_vec_first_t(&d->moved, box_draw_moved_t);
    int32_t i, count = ecs_vec_count(&d->moved);
    for (i = 0; count > 1 && i < count; i ++) {
        ecs_map_val_t *v = ecs_map_ensure(&d->pending, moved[i].root);
        if (*v) {
            moved[*v - 1].kinds |= moved[i].kinds;
            moved[i].root = 0;
        } else {
            *v = (ecs_map_val_t)i + 1;
        }
    }
}

/** Drop a changed subtree that a walk covers: one whose root the walk reached, which comes
 * after the subtree of the walk and changes no stream the walk does not.
 *
 * @param d The state
 * @param e The entity the walk reached
 * @param index Index of the subtree of the walk in moved
 * @param kinds box_draw_kind_t of the walk
 */
static void box_draws_walk_cover(
    box_render_draws_t *d,
    ecs_entity_t e,
    int32_t index,
    uint8_t kinds)
{
    const ecs_map_val_t *v = ecs_map_get(&d->pending, e);
    if (v && (int32_t)*v - 1 > index) {
        box_draw_moved_t *other = ecs_vec_get_t(&d->moved, box_draw_moved_t, (int32_t)*v - 1);
        if (!(other->kinds & ~kinds)) {
            other->root = 0;
        }
    }
}

void box_draws_walk(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    int32_t i;
    box_draws_walk_pending(d);
    for (i = 0; i < ecs_vec_count(&d->moved); i ++) {
        box_draw_moved_t moved = *ecs_vec_get_t(&d->moved, box_draw_moved_t, i);
        bool pending = ecs_map_count(&d->pending) != 0;
        if (!moved.root || !ecs_is_alive(world, moved.root)) {
            continue;
        }

        ecs_vec_clear(&d->fade_links);
        *ecs_vec_append_t(NULL, &d->walk, box_draw_walk_t) = (box_draw_walk_t){
            .e = moved.root, .fade = box_draws_fade_root(world, d, moved.root)
        };
        while (ecs_vec_count(&d->walk)) {
            box_draw_walk_t cur = *ecs_vec_last_t(&d->walk, box_draw_walk_t);
            int32_t children = -2;
            ecs_vec_remove_last(&d->walk);
            if (pending && cur.e != moved.root) {
                box_draws_walk_cover(d, cur.e, i, moved.kinds);
            }

            DrawSlot *s = box_draws_mark_slot(world, d, cur.e, moved.kinds);
            if ((moved.kinds & BOX_DRAW_BOTH) == BOX_DRAW_BOTH) {
                box_draws_material_moved(d, cur.e);
            }

            if (s) {
                s->fade = box_draws_fade_chain(d, cur.fade, &s->tint);
                s->changed |= BOX_DRAW_FADE;
            }

            ecs_iter_t it = ecs_children(world, cur.e);
            while (ecs_children_next(&it)) {
                int32_t c;
                if (it.count && children == -2) {
                    children = box_draws_fade_link(world, d, cur.e, cur.fade);
                }

                for (c = 0; c < it.count; c ++) {
                    *ecs_vec_append_t(NULL, &d->walk, box_draw_walk_t) = (box_draw_walk_t){
                        .e = it.entities[c], .fade = children
                    };
                }
            }
        }
    }

    if (ecs_map_count(&d->pending)) {
        ecs_map_clear(&d->pending);
    }

    ecs_vec_clear(&d->moved);
}

float box_draws_fade(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_tint_t *tint)
{
    float result = 1.0f;
    ecs_entity_t cur = ecs_get_parent(world, e);
    *tint = (box_draw_tint_t){ .keep = 1.0f };
    while (cur) {
        box_draws_fade_step(ecs_get(world, cur, Opacity), ecs_get(world, cur, Tint), &result,
            tint);
        cur = ecs_get_parent(world, cur);
    }

    return result;
}
