/**
 * @file render/text_draw.c
 * @brief Glyphs of the texts as instances of the 2D batches and the atlas pages they sample.
 *
 * Every glyph of a Text is a slot of a glyph batch keyed like a 2D shape plus its atlas page,
 * drawn with etc/shaders/shape2d.wgsl, which reads the page as a distance field. TextSpans
 * color and style glyphs in the same batches: italic shears the quad, bold lowers the threshold.
 *
 * Pages reach the backend as texture updates: whole when new or grown, then per frame the area
 * of the glyphs completed since the last one.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_clip.h"
#include "draw_material.h"
#include "draw_order.h"
#include "draw_text.h"
#include "../portal/portal.h"
#include "transitions.h"
#include "packet_material.h"

ECS_COMPONENT_DECLARE(TextSlots);

/** State of the atlas page extract */
typedef struct box_draws_atlas_t {
    int32_t generation;         /**< Generation of the packets the state was sent with */
} box_draws_atlas_t;

/** Construct TextSlots values without slots.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_text_slots_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextSlots *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_init_t(NULL, &values[i].slots, box_draw_glyph_slot_t, 0);
        values[i].rank = 0;
        values[i].plane = 0;
    }
}

/** Free TextSlots values.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_text_slots_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextSlots *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &values[i].slots, box_draw_glyph_slot_t);
    }
}

/** Move TextSlots values with the entity they belong to.
 *
 * @param dst The destination values
 * @param src The source values
 * @param count Number of values
 * @param ti The type info
 */
static void box_text_slots_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_text_slots_dtor(dst, count, ti);
    ecs_os_memcpy(dst, src, ti->size * count);
    box_text_slots_ctor(src, count, ti);
}

/** Copy TextSlots values: a copy is a new entity that has no slots yet.
 *
 * @param dst The destination values
 * @param src The source values
 * @param count Number of values
 * @param ti The type info
 */
static void box_text_slots_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextSlots *values = dst;
    int32_t i;
    (void)src;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_clear(&values[i].slots);
        values[i].rank = 0;
        values[i].plane = 0;
    }
}

/** Generate a unit quad in the XY plane facing +Z, v 0 at the top.
 *
 * @param in Unused
 * @param key Unused
 * @param mesh The mesh
 */
static void box_text_quad_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    vec3 normal = { 0.0f, 0.0f, 1.0f };
    (void)in;
    (void)key;
    int32_t a = box_mesh_vertex(mesh, (vec3){ -0.5f, -0.5f, 0.0f }, normal, 0.0f, 1.0f);
    int32_t b = box_mesh_vertex(mesh, (vec3){ 0.5f, -0.5f, 0.0f }, normal, 1.0f, 1.0f);
    int32_t c = box_mesh_vertex(mesh, (vec3){ 0.5f, 0.5f, 0.0f }, normal, 1.0f, 0.0f);
    int32_t d = box_mesh_vertex(mesh, (vec3){ -0.5f, 0.5f, 0.0f }, normal, 0.0f, 0.0f);
    box_mesh_triangle(mesh, a, b, c);
    box_mesh_triangle(mesh, a, c, d);
}

void box_draws_text_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e)
{
    TextSlots *ts = ecs_get_mut(world, e, TextSlots);
    int32_t i;
    if (!ts) {
        goto done;
    }

    for (i = ecs_vec_count(&ts->slots) - 1; i >= 0; i --) {
        box_draw_glyph_slot_t at = *ecs_vec_get_t(&ts->slots, box_draw_glyph_slot_t, i);
        box_draws_slot_remove(world, d, at.batch, at.slot);
        ts = ecs_get_mut(world, e, TextSlots);
        ecs_vec_remove_last(&ts->slots);
    }

done:
    return;
}

/** Compute the batch key of the glyphs of a Text, without the atlas page.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param alpha Resolved alpha of the text
 * @param key Receives the key
 */
static void box_draws_text_key(
    ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e,
    float alpha,
    box_draw_key_t *key)
{
    const BackFaceMode *back_face = ecs_get(world, e, BackFaceMode);
    bool fading = ecs_has_id(world, e, TransitionOpacity);
    ecs_os_memset_t(key, 0, box_draw_key_t);
    key->scene = box_view_scene_of(world, e);
    key->mesh = d->text_mesh;
    key->pipeline = BOX_RENDER_SHADER_SHAPE2D;
    key->blend = box_draws_blend(ecs_get(world, e, BlendMode), fading ? 0.0f : alpha, false);
    key->back_face = back_face ? (uint8_t)*back_face : (uint8_t)BackFaceCull;
    key->wrap = WrapClamp;
    key->owner = box_sector_owner(world, e);
    key->dynamic_transform = box_transform_dynamic(world, ecs_get_table(world, e)) ||
        ecs_has_id(world, e, TransitionTransform);
    key->dynamic_material = ecs_has_id(world, e, DynamicMaterial) ||
        ecs_has_id(world, e, TransitionMaterial) || fading ||
        ecs_get_target_for_id(world, e, EcsChildOf, DynamicMaterial) != 0;
}

/** Write the instance of a glyph: its quad in world space into the transform, the material and
 * the atlas area into the shading.
 *
 * The local quad of an italic glyph is sheared in its own plane before the transform of the
 * text: its y axis leans by the shear, about the center the layout already moved to its sheared
 * place. A bold glyph lowers the threshold of the field by its weight.
 *
 * @param transform_out The transform of the glyph, NULL to leave it
 * @param shading_out The shading of the glyph, NULL to leave it
 * @param transform World transform of the text
 * @param g The glyph
 * @param material Material components of the text
 */
static void box_draws_glyph(
    box_render_transform_t *transform_out,
    box_render_shading_t *shading_out,
    const WorldTransform *transform,
    const box_text_glyph_t *g,
    const box_draw_material_t *material)
{
    const vec3 *m = transform->basis;
    dvec3 position;
    int32_t r;
    for (r = 0; transform_out && r < 3; r ++) {
        transform_out->rows[r][0] = m[0][r] * g->width;
        transform_out->rows[r][1] = g->shear != 0.0f
            ? (m[0][r] * g->shear + m[1][r]) * g->height
            : m[1][r] * g->height;
        transform_out->rows[r][2] = m[2][r];
        position[r] = transform->position[r] + (double)(m[0][r] * g->x + m[1][r] * g->y);
    }

    if (transform_out) {
        box_render_transform_place(transform_out, position);
    }

    if (shading_out) {
        box_draws_material(shading_out, material);
        shading_out->emissive[3] = 0.0f;
        shading_out->material[0] = g->range;
        shading_out->material[1] = g->range;
        shading_out->material[2] = g->weight;
        shading_out->material[3] = 0.0f;
        ecs_os_memcpy(shading_out->uv, g->uv, ECS_SIZEOF(g->uv));
    }
}

/** Check whether the glyphs of a Text keep the batches their slots are in.
 *
 * @param d The state
 * @param ts The slots of the Text
 * @param glyphs The glyphs
 * @param count Number of glyphs
 * @param key The key of the text without the atlas page
 * @return Whether every glyph has a slot in the batch of its key
 */
static bool box_draws_text_fits(
    box_render_draws_t *d,
    const TextSlots *ts,
    const box_text_glyph_t *glyphs,
    int32_t count,
    box_draw_key_t *key)
{
    int32_t i;
    bool result = ecs_vec_count(&ts->slots) == count;
    for (i = 0; i < count && result; i ++) {
        const box_draw_glyph_slot_t *at = ecs_vec_get_t(&ts->slots, box_draw_glyph_slot_t, i);
        key->atlas = glyphs[i].page;
        result = !ecs_os_memcmp_t(&box_draws_batch(d, at->batch)->key, key, box_draw_key_t);
    }

    return result;
}

/** Get the lowest span alpha the glyphs of a Text take, which decides how its batch blends.
 *
 * @param spans The spans of the Text
 * @param length Byte length of Text.value
 * @param glyphs The glyphs
 * @param count Number of glyphs
 * @return The alpha from 0 to 1, 1 when no glyph is in a span
 */
static float box_draws_text_spans_alpha(
    const TextSpans *spans,
    int32_t length,
    const box_text_glyph_t *glyphs,
    int32_t count)
{
    box_text_span_lookup_t lookup;
    uint8_t lowest = 255;
    int32_t i;
    box_text_span_lookup_init(&lookup, spans, length);
    for (i = 0; i < count && lowest; i ++) {
        const rgba *color = box_text_span_lookup(&lookup, glyphs[i].offset);
        if (color && color->a < lowest) {
            lowest = color->a;
        }
    }

    return (float)lowest / 255.0f;
}

/** Write the instance of a glyph in the color of the span it falls in.
 *
 * @param transform_out The transform of the glyph, NULL to leave it
 * @param shading_out The shading of the glyph, NULL to leave it
 * @param transform World transform of the text
 * @param g The glyph
 * @param material Material components of the text
 * @param color Display encoded color of the span, NULL for the color of the entity
 */
static void box_draws_glyph_span(
    box_render_transform_t *transform_out,
    box_render_shading_t *shading_out,
    const WorldTransform *transform,
    const box_text_glyph_t *g,
    const box_draw_material_t *material,
    const rgba *color)
{
    box_draw_material_t m;
    Rgb rgb;
    Opacity opacity;
    if (!color) {
        box_draws_glyph(transform_out, shading_out, transform, g, material);
        goto done;
    }

    box_draws_glyph_span_material(material, color, &m, &rgb, &opacity);
    box_draws_glyph(transform_out, shading_out, transform, g, &m);
done:
    return;
}

void box_draws_glyph_span_material(
    const box_draw_material_t *material,
    const rgba *color,
    box_draw_material_t *out,
    Rgb *rgb,
    Opacity *opacity)
{
    *out = *material;
    *rgb = (Rgb){ color->r, color->g, color->b };
    opacity->value = material->opacity
        ? glm_clamp(material->opacity->value, 0.0f, 1.0f) : 1.0f;
    opacity->value *= (float)color->a / 255.0f;
    out->color = rgb;
    out->opacity = opacity;
}

void box_draws_text_material(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_tint_t *tint,
    box_draw_material_t *out)
{
    float fade = box_draws_fade(world, e, tint);
    *out = (box_draw_material_t){
        .color = ecs_get(world, e, Rgb),
        .opacity = ecs_get(world, e, Opacity),
        .emissive = ecs_get(world, e, Emissive),
        .tint = ecs_get(world, e, Tint),
        .inherited = tint->keep < 1.0f ? tint : NULL,
        .fade = fade
    };
}

/** Get the material the glyphs of a Text are written in and the spans that color them.
 *
 * @param world The world
 * @param e The entity
 * @param glyphs The glyphs
 * @param count Number of glyphs
 * @param tint Receives the tints of the ancestors that material points at
 * @param material Receives the material
 * @param length Receives the byte length of Text.value, 0 when no span colors a glyph
 * @return The spans of the Text, NULL when no span colors a glyph
 */
static const TextSpans* box_draws_text_glyph_material(
    const ecs_world_t *world,
    ecs_entity_t e,
    const box_text_glyph_t *glyphs,
    int32_t count,
    box_draw_tint_t *tint,
    box_draw_material_t *material,
    int32_t *length)
{
    const TextSpans *result = NULL;
    *material = (box_draw_material_t){ .fade = 1.0f };
    *length = 0;
    if (!count) {
        goto done;
    }

    box_draws_text_material(world, e, tint, material);
    const TextSpans *spans = ecs_get(world, e, TextSpans);
    const Text *text = spans && ecs_vec_count(&spans->spans) ? ecs_get(world, e, Text) : NULL;
    *length = text && text->value ? (int32_t)strlen(text->value) : 0;
    result = *length ? spans : NULL;
done:
    return result;
}

/** Write the instances of the glyphs of a Text into their slots.
 *
 * @param d The state
 * @param ts The slots of the Text, one per glyph
 * @param glyphs The glyphs
 * @param count Number of glyphs
 * @param transform World transform of the Text
 * @param material Material of the glyphs
 * @param spans The spans that color the glyphs, NULL for none
 * @param length Byte length of Text.value
 * @param kinds box_draw_kind_t, the streams the change writes besides those the batches upload
 *        every frame
 */
static void box_draws_text_write(
    box_render_draws_t *d,
    const TextSlots *ts,
    const box_text_glyph_t *glyphs,
    int32_t count,
    const WorldTransform *transform,
    const box_draw_material_t *material,
    const TextSpans *spans,
    int32_t length,
    uint8_t kinds)
{
    box_text_span_lookup_t lookup;
    int32_t i;
    box_text_span_lookup_init(&lookup, spans, length);
    for (i = 0; i < count; i ++) {
        const box_draw_glyph_slot_t *at = ecs_vec_get_t(&ts->slots, box_draw_glyph_slot_t, i);
        box_draw_batch_t *b = box_draws_batch(d, at->batch);
        uint8_t written = kinds | box_draws_dynamic_kinds(b);
        box_render_transform_t *t = written & BOX_DRAW_TRANSFORM
            ? box_draws_slot_transform(b, at->slot) : NULL;
        box_render_shading_t *sh = written & BOX_DRAW_SHADING
            ? box_draws_slot_shading(b, at->slot) : NULL;
        if (spans) {
            box_draws_glyph_span(t, sh, transform, &glyphs[i], material,
                box_text_span_lookup(&lookup, glyphs[i].offset));
        } else {
            box_draws_glyph(t, sh, transform, &glyphs[i], material);
        }

        box_draws_slot_changed(b, at->slot, kinds & BOX_DRAW_BOTH);
    }
}

void box_draws_text_update(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    uint8_t kinds)
{
    const TextGlyphs *tg = ecs_get(world, e, TextGlyphs);
    WorldTransform transform_buf;
    const WorldTransform *transform = box_transform_world(world, e, &transform_buf);
    bool drawn = tg && transform && ecs_has(world, e, Text) &&
        !ecs_has_id(world, e, EcsPrefab) && !ecs_has_id(world, e, EcsDisabled);
    int32_t i, length, count = drawn ? ecs_vec_count(&tg->glyphs) : 0;
    const box_text_glyph_t *glyphs = drawn ? ecs_vec_first(&tg->glyphs) : NULL;
    box_draw_tint_t tint = { .keep = 1.0f };
    box_draw_key_t key;
    box_draw_material_t material;
    const TextSpans *spans = box_draws_text_glyph_material(
        world, e, glyphs, count, &tint, &material, &length);
    float alpha = box_draws_alpha(&material);
    if (spans) {
        alpha *= box_draws_text_spans_alpha(spans, length, glyphs, count);
    }

    box_draws_text_key(world, d, e, alpha, &key);
    TextSlots *ts = ecs_get_mut(world, e, TextSlots);
    if (!box_draws_text_fits(d, ts, glyphs, count, &key)) {
        kinds = BOX_DRAW_BOTH;
        box_draws_text_remove(world, d, e);
        for (i = 0; i < count; i ++) {
            key.atlas = glyphs[i].page;
            int32_t batch = box_draws_batch_ensure(d, &key);
            int32_t slot = box_draws_glyph_add(d, batch, e, i);
            ts = ecs_get_mut(world, e, TextSlots);
            *ecs_vec_append_t(NULL, &ts->slots, box_draw_glyph_slot_t) =
                (box_draw_glyph_slot_t){ batch, slot };
        }
    }

    material.clip = count ? box_draws_clip_of(world, d, e) : 0;
    material.rank = ts ? ts->rank : 0;
    material.plane = ts ? ts->plane : 0;
    box_draws_text_write(d, ts, glyphs, count, transform, &material, spans, length, kinds);
}

/** Write the streams the batches of the glyphs of dynamic texts upload every frame, from the
 * fields of a query of dynamic.Texts or dynamic.TextMaterials: the glyph transforms of a
 * DynamicTransform text and the glyph shading of a DynamicMaterial one.
 *
 * A change of the glyphs, the spans or the key reaches box_draws_text_update through the
 * observers.
 *
 * @param it The iterator, with TextSlots, TextGlyphs and WorldTransform as fields 1 to 3
 * @param d The state
 */
static void box_draws_text_fill(
    ecs_iter_t *it,
    box_render_draws_t *d)
{
    const TextSlots *slots = ecs_field(it, TextSlots, 1);
    const TextGlyphs *glyphs = ecs_field(it, TextGlyphs, 2);
    const WorldTransform *transforms = ecs_field(it, WorldTransform, 3);
    bool spread = box_transform_spread(it->world, it->table);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        const TextSlots *ts = &slots[i];
        const box_text_glyph_t *g = ecs_vec_first(&glyphs[i].glyphs);
        int32_t length = 0, count = ecs_vec_count(&glyphs[i].glyphs);
        if (!count || ecs_vec_count(&ts->slots) != count) {
            continue;
        }

        const box_draw_glyph_slot_t *first = ecs_vec_first(&ts->slots);
        const box_draw_batch_t *b = box_draws_batch(d, first->batch);
        if (b->unseen) {
            continue;
        }

        uint8_t kinds = box_draws_dynamic_kinds(b);
        box_draw_tint_t tint = { .keep = 1.0f };
        box_draw_material_t material = { .fade = 1.0f };
        const TextSpans *spans = NULL;
        WorldTransform buf;
        const WorldTransform *t = spread
            ? box_transform_spread_world(it->world, it->entities[i], &buf)
            : &transforms[i];
        if (kinds & BOX_DRAW_SHADING) {
            spans = box_draws_text_glyph_material(
                it->world, it->entities[i], g, count, &tint, &material, &length);
            material.clip = box_draws_clip_of(it->world, d, it->entities[i]);
            material.rank = ts->rank;
            material.plane = ts->plane;
        }

        box_draws_text_write(d, ts, g, count, t, &material, spans, length, 0);
    }
}

void box_draws_text_dynamic(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    ecs_iter_t it = ecs_query_iter(world, d->dynamic_texts);
    while (ecs_query_next(&it)) {
        box_draws_text_fill(&it, d);
    }

    it = ecs_query_iter(world, d->dynamic_text_materials);
    while (ecs_query_next(&it)) {
        if (!box_transform_dynamic(world, it.table)) {
            box_draws_text_fill(&it, d);
        }
    }
}

/** Send the area of an atlas page the backend does not have: the whole page when the backend
 * has none of its size, else the area the glyphs completed since the last frame cover.
 *
 * @param p The packet
 * @param page The page
 * @param whole Send the whole page
 */
static void box_draws_atlas_page(
    box_render_packet_t *p,
    box_text_page_t *page,
    bool whole)
{
    int32_t x = page->dirty[0], y = page->dirty[1], row;
    int32_t w = page->dirty[2] - x, h = page->dirty[3] - y;
    if (whole || page->sent != page->size) {
        x = y = 0;
        w = h = page->size;
    }

    if (w <= 0 || h <= 0) {
        goto done;
    }

    box_render_texture_region_t *region = box_render_packet_resource(p,
        BOX_RENDER_TEXTURE, BOX_RENDER_UPDATE, page->handle,
        (uint32_t)(sizeof(box_render_texture_region_t) + (size_t)w * (size_t)h * 4));
    region->texture.width = (uint32_t)page->size;
    region->texture.height = (uint32_t)page->size;
    region->texture.single_channel = false;
    region->x = (uint32_t)x;
    region->y = (uint32_t)y;
    region->width = (uint32_t)w;
    region->height = (uint32_t)h;
    uint8_t *dst = (uint8_t*)(region + 1);
    for (row = 0; row < h; row ++) {
        ecs_os_memcpy(dst + row * w * 4, page->pixels + ((y + row) * page->size + x) * 4, w * 4);
    }

    page->sent = page->size;
    ecs_os_memset(page->dirty, 0, ECS_SIZEOF(page->dirty));
done:
    return;
}

/** Send the areas of the atlas pages the backend does not have and destroy the released pages.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractTextAtlas(
    ecs_iter_t *it)
{
    box_draws_atlas_t *state = it->ctx;
    box_text_state_t *s = box_text_state_get(it->world);
    box_render_packet_t *p = box_render_packet(it->world);
    bool resend = p->generation != state->generation;
    int32_t i;
    if (!s) {
        goto done;
    }

    state->generation = p->generation;
    for (i = 0; i < ecs_vec_count(&s->released) && !resend; i ++) {
        box_render_packet_resource(p, BOX_RENDER_TEXTURE, BOX_RENDER_DESTROY,
            *ecs_vec_get_t(&s->released, uint32_t, i), 0);
    }

    ecs_vec_clear(&s->released);
    ecs_map_iter_t mit = ecs_map_iter(&s->fonts);
    while (ecs_map_next(&mit)) {
        box_text_font_t *font = ecs_map_ptr(&mit);
        for (i = 0; i < ecs_vec_count(&font->pages); i ++) {
            box_draws_atlas_page(p, *ecs_vec_get_t(&font->pages, box_text_page_t*, i), resend);
        }
    }

done:
    return;
}

void box_draws_text_init(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ECS_COMPONENT_DEFINE(world, TextSlots);
    ecs_set_hooks(world, TextSlots, {
        .ctor = box_text_slots_ctor,
        .dtor = box_text_slots_dtor,
        .move = box_text_slots_move,
        .copy = box_text_slots_copy
    });
    ecs_add_pair(world, ecs_id(Text), EcsWith, ecs_id(DrawSlot));
    ecs_add_pair(world, ecs_id(Text), EcsWith, ecs_id(TextSlots));
    if (cache) {
        box_shape_t *quad = box_mesh_cache_add_shape(cache, &(box_shape_desc_t){
            .component = ecs_id(TextSlots),
            .generate = box_text_quad_generate
        });
        d->text_mesh = quad ? box_mesh_cache_acquire(cache, quad, NULL) : 0;
    }

    d->dynamic_texts = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "dynamic.Texts" }),
        .terms = {
            { .id = ecs_id(Text), .inout = EcsInOutNone },
            { .id = ecs_id(TextSlots), .inout = EcsIn },
            { .id = ecs_id(TextGlyphs), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn },
            { .id = DynamicTransform, .inout = EcsInOutNone }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    d->dynamic_text_materials = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "dynamic.TextMaterials" }),
        .terms = {
            { .id = ecs_id(Text), .inout = EcsInOutNone },
            { .id = ecs_id(TextSlots), .inout = EcsIn },
            { .id = ecs_id(TextGlyphs), .inout = EcsIn },
            { .id = ecs_id(WorldTransform), .inout = EcsIn },
            {
                .id = DynamicMaterial,
                .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf,
                .inout = EcsInOutNone
            },
            { .id = DynamicTransform, .src.id = EcsSelf, .inout = EcsInOutNone, .oper = EcsNot }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.TextAtlas" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractTextAtlas,
        .ctx = ecs_os_calloc_t(box_draws_atlas_t),
        .ctx_free = ecs_os_api.free_
    });
}
