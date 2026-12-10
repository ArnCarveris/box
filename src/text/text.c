/**
 * @file text/text.c
 * @brief Text components, the font registry and the systems that keep texts laid out.
 *
 * Setting a Text lays it out at once; a font that loads or an atlas page that grows lays out
 * the texts of its font again, and of the fonts that name it in FontVariants.
 *
 * The file watch loads a font again when its file changes. Headless frames wait for the font
 * and glyph jobs in flight, variant faces included.
 */

#define BOX_TEXT_IMPL
#include "text.h"
#include "../jobs/jobs.h"
#include "../layout/layout_text.h"

ECS_COMPONENT_DECLARE(FontStatus);
ECS_COMPONENT_DECLARE(TextGlyphs);
ECS_COMPONENT_DECLARE(TextRegistry);

box_text_state_t* box_text_state_get(
    const ecs_world_t *world)
{
    const TextRegistry *r = ecs_singleton_get(world, TextRegistry);

    return r ? r->state : NULL;
}

const rgba* box_text_span_color(
    const TextSpans *spans,
    int32_t length,
    int32_t offset)
{
    const TextSpan *first = spans ? ecs_vec_first(&spans->spans) : NULL;
    int32_t i = first ? ecs_vec_count(&spans->spans) : 0;
    const rgba *result = NULL;
    if (offset < 0 || offset >= length) {
        goto done;
    }

    while (i -- > 0) {
        if (first[i].keep_color) {
            continue;
        }

        int32_t start = first[i].start > 0 ? first[i].start : 0;
        int32_t end = first[i].end < length ? first[i].end : length;
        if (offset >= start && offset < end) {
            result = &first[i].color;
            break;
        }
    }

done:
    return result;
}

void box_text_span_lookup_init(
    box_text_span_lookup_t *lookup,
    const TextSpans *spans,
    int32_t length)
{
    const TextSpan *first = spans ? ecs_vec_first(&spans->spans) : NULL;
    int32_t i, count = first ? ecs_vec_count(&spans->spans) : 0;
    bool ordered = true;
    for (i = 0; i < count && ordered; i ++) {
        ordered = first[i].start <= first[i].end && (!i || first[i].start >= first[i - 1].end);
    }

    lookup->spans = spans;
    lookup->length = length;
    lookup->ordered = ordered;
}

const rgba* box_text_span_lookup(
    const box_text_span_lookup_t *lookup,
    int32_t offset)
{
    const TextSpans *spans = lookup->spans;
    const TextSpan *first = spans ? ecs_vec_first(&spans->spans) : NULL;
    int32_t lo = 0, hi = first ? ecs_vec_count(&spans->spans) : 0;
    const rgba *result = NULL;
    if (!lookup->ordered) {
        result = box_text_span_color(spans, lookup->length, offset);
    } else if (offset >= 0 && offset < lookup->length) {
        while (lo < hi) {
            int32_t mid = lo + (hi - lo) / 2;
            if (first[mid].start <= offset) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }

        const TextSpan *span = lo ? &first[lo - 1] : NULL;
        if (span && !span->keep_color && offset < span->end) {
            result = &span->color;
        }
    }

    return result;
}

/** Free the registry of a world.
 *
 * @param ptr The registry
 */
static void box_text_state_free(
    void *ptr)
{
    box_text_state_t *s = ptr;
    ecs_map_iter_t it = ecs_map_iter(&s->fonts);
    while (ecs_map_next(&it)) {
        box_text_font_free(s, ecs_map_ptr(&it));
    }

    ecs_map_fini(&s->fonts);
    ecs_vec_fini_t(NULL, &s->released, uint32_t);
    ecs_vec_fini_t(NULL, &s->placed, box_text_placed_t);
    ecs_vec_fini_t(NULL, &s->lines, float);
    ecs_vec_fini_t(NULL, &s->carets, box_text_caret_t);
    ecs_vec_fini_t(NULL, &s->rows, box_text_row_t);
    ecs_vec_fini_t(NULL, &s->texts, ecs_entity_t);
    ecs_vec_fini_t(NULL, &s->styles, box_text_style_t);
    ecs_vec_fini_t(NULL, &s->edges, box_text_style_t);
    ecs_os_free(s);
}

/** Free the glyphs, carets and lines of TextGlyphs values, dropping their glyph quads from the
 * page counts.
 *
 * @param quads The quad counts
 * @param values The values
 * @param count Number of values
 */
static void box_text_glyphs_fini(
    box_text_quads_t *quads,
    TextGlyphs *values,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_text_quads_count(quads, &values[i].glyphs, -1);
        ecs_vec_fini_t(NULL, &values[i].glyphs, box_text_glyph_t);
        ecs_vec_fini_t(NULL, &values[i].carets, box_text_caret_t);
        ecs_vec_fini_t(NULL, &values[i].rows, box_text_row_t);
    }
}

/** Make TextGlyphs values empty, without freeing what they held.
 *
 * @param values The values
 * @param count Number of values
 */
static void box_text_glyphs_clear(
    TextGlyphs *values,
    int32_t count)
{
    int32_t i;
    ecs_os_memset_n(values, 0, TextGlyphs, count);
    for (i = 0; i < count; i ++) {
        ecs_vec_init_t(NULL, &values[i].glyphs, box_text_glyph_t, 0);
        ecs_vec_init_t(NULL, &values[i].carets, box_text_caret_t, 0);
        ecs_vec_init_t(NULL, &values[i].rows, box_text_row_t, 0);
    }
}

/** Construct empty TextGlyphs values.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_text_glyphs_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    box_text_glyphs_clear(ptr, count);
}

/** Destruct TextGlyphs values.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info, its lifecycle ctx the box_text_quads_t
 */
static void box_text_glyphs_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_text_glyphs_fini(ti->hooks.lifecycle_ctx, ptr, count);
}

/** Replace a vector that a copied value shares with its source by a copy of its elements.
 *
 * @param v The vector
 * @param size Size of an element
 */
static void box_text_vec_dup(
    ecs_vec_t *v,
    ecs_size_t size)
{
    if (v->array) {
        *v = ecs_vec_copy(NULL, v, size);
    } else {
        ecs_vec_init(NULL, v, size, 0);
    }
}

/** Copy TextGlyphs values, counting the copied glyph quads on their pages.
 *
 * @param dst_ptr The values to write
 * @param src_ptr The values to copy
 * @param count Number of values
 * @param ti Type info, its lifecycle ctx the box_text_quads_t
 */
static void box_text_glyphs_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_text_quads_t *quads = ti->hooks.lifecycle_ctx;
    TextGlyphs *dst = dst_ptr;
    const TextGlyphs *src = src_ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            box_text_glyphs_fini(quads, &dst[i], 1);
            dst[i] = src[i];
            box_text_vec_dup(&dst[i].glyphs, ECS_SIZEOF(box_text_glyph_t));
            box_text_vec_dup(&dst[i].carets, ECS_SIZEOF(box_text_caret_t));
            box_text_vec_dup(&dst[i].rows, ECS_SIZEOF(box_text_row_t));
            box_text_quads_count(quads, &dst[i].glyphs, 1);
        }
    }
}

/** Move TextGlyphs values, leaving the sources empty.
 *
 * @param dst_ptr The values to write
 * @param src_ptr The values to move
 * @param count Number of values
 * @param ti Type info, its lifecycle ctx the box_text_quads_t
 */
static void box_text_glyphs_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextGlyphs *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            box_text_glyphs_fini(ti->hooks.lifecycle_ctx, &dst[i], 1);
            dst[i] = src[i];
            box_text_glyphs_clear(&src[i], 1);
        }
    }
}

/** Free the glyph quad counts when the hooks of TextGlyphs go away.
 *
 * @param ctx The box_text_quads_t
 */
static void box_text_quads_free(
    void *ctx)
{
    box_text_quads_t *quads = ctx;
    ecs_map_fini(&quads->pages);
    ecs_os_free(quads);
}

/** Lay out every set Text.
 *
 * @param it The iterator of the observer
 */
static void BoxTextOnSet(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    const Text *texts = ecs_field(it, Text, 0);
    int32_t i;
    if (!s) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_text_layout(it->world, s, it->entities[i], &texts[i]);
    }

done:
    return;
}

/** Drop the glyphs of a removed Text and zero its bounds, unless the entity is deleted.
 *
 * @param it The iterator of the observer
 */
static void BoxTextOnRemove(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    int32_t i;
    if (s) {
        s->trim = true;
    }

    if (!it->other_table || !ecs_table_get_type(it->other_table)->count) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        TextGlyphs *glyphs = ecs_get_mut(it->world, it->entities[i], TextGlyphs);
        if (glyphs) {
            if (s) {
                box_text_quads_count(s->quads, &glyphs->glyphs, -1);
            }

            ecs_vec_clear(&glyphs->glyphs);
            ecs_vec_clear(&glyphs->carets);
            ecs_vec_clear(&glyphs->rows);
            glyphs->ready = false;
        }

        ecs_set(it->stage, it->entities[i], TextBounds, {0});
    }

done:
    return;
}

/** Lay out a Text again whose TextSpans changed their styles; a change of colors only, or of
 * spans without a style, keeps the layout. Removed spans lay out without styles.
 *
 * @param it The iterator of the observer
 */
static void BoxTextSpansOnChange(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    const TextSpans *spans = ecs_field(it, TextSpans, 0);
    bool removed = it->event == EcsOnRemove;
    int32_t i;
    if (!s || ecs_is_fini(it->world)) {
        goto done;
    }

    if (removed && (!it->other_table || !ecs_table_get_type(it->other_table)->count)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const Text *text = ecs_get(it->world, e, Text);
        const TextGlyphs *glyphs = text ? ecs_get(it->world, e, TextGlyphs) : NULL;
        if (!glyphs) {
            continue;
        }

        const TextSpans *now = removed ? NULL : &spans[i];
        int32_t length = text->value ? (int32_t)strlen(text->value) : 0;
        if (glyphs->style != box_text_style_key(now, length)) {
            box_text_layout_spans(it->world, s, e, text, now);
        }
    }

done:
    return;
}

/** Load a font again when the path of its Font changes and a Text uses it; a new atlas budget
 * only releases idle pages.
 *
 * @param it The iterator of the observer
 */
static void BoxFontOnSet(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    int32_t i;
    if (!s) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_text_font_t *font = ecs_map_get_deref(&s->fonts, box_text_font_t, it->entities[i]);
        const Font *f = ecs_get(it->world, it->entities[i], Font);
        const char *path = f && f->path ? f->path : "";
        if (font && font->requested && strcmp(font->path ? font->path : "", path)) {
            box_file_watch_clear(it->world, s->watch, it->entities[i]);
            box_text_font_load(it->world, s, font);
            s->relayout = true;
        }
    }

    s->trim = true;
done:
    return;
}

/** Load a font in use again whose file changed, called by the file watch. A load that
 * succeeds drops the atlas of the old face and lays out the texts of the font again.
 *
 * @param world The world
 * @param ctx Unused
 * @param owner The font entity
 */
static void box_text_font_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_text_state_t *s = box_text_state_get(world);
    box_text_font_t *font = s ? ecs_map_get_deref(&s->fonts, box_text_font_t, owner) : NULL;
    (void)ctx;
    if (font && font->requested && ecs_is_alive(world, owner) && ecs_has(world, owner, Font)) {
        box_text_font_load(world, s, font);
    }
}

/** Forget a font whose Font is removed; its texts lay out with the default font.
 *
 * @param it The iterator of the observer
 */
static void BoxFontOnRemove(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    int32_t i;
    if (!s || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_text_font_t *font = ecs_map_get_deref(&s->fonts, box_text_font_t, it->entities[i]);
        box_file_watch_clear(it->world, s->watch, it->entities[i]);
        if (font) {
            ecs_map_remove(&s->fonts, it->entities[i]);
            box_text_font_free(s, font);
            s->relayout = true;
        }
    }

done:
    return;
}

/** Lay out the texts of a font again whose FontVariants changed or was removed.
 *
 * @param it The iterator of the observer
 */
static void BoxFontVariantsOnChange(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    int32_t i;
    if (!s || ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_text_font_t *font = ecs_map_get_deref(&s->fonts, box_text_font_t, it->entities[i]);
        if (font) {
            font->relayout = true;
        }
    }

done:
    return;
}

/** Loading fonts a timed out headless wait names in its warning */
#define BOX_TEXT_WARN_NAMES (4)

/** Warn that a headless frame stopped waiting for the font and glyph jobs, naming the font
 * loads not applied yet while font or glyph jobs are in flight.
 *
 * @param world The world
 * @param working Font or glyph jobs whose work did not finish
 * @param waited Seconds the frame waited
 */
static void box_text_warn_timeout(
    ecs_world_t *world,
    int32_t working,
    double waited)
{
    ecs_strbuf_t names = ECS_STRBUF_INIT;
    int32_t loading = 0, i;
    ecs_iter_t fit = ecs_each_id(world, ecs_id(FontStatus));
    while (ecs_each_next(&fit)) {
        const FontStatus *status = ecs_field(&fit, FontStatus, 0);
        for (i = 0; i < fit.count; i ++) {
            const Font *font = ecs_get(world, fit.entities[i], Font);
            if (status[i].state != LoadPending) {
                continue;
            }

            if (working && loading < BOX_TEXT_WARN_NAMES) {
                char *name = ecs_get_path(world, fit.entities[i]);
                ecs_strbuf_appendstr(&names, loading ? ", " : " (");
                ecs_strbuf_appendstr(&names, name);
                if (font && font->path) {
                    ecs_strbuf_append(&names, " %s", font->path);
                }

                ecs_os_free(name);
            }

            loading ++;
        }
    }

    if (working && loading > BOX_TEXT_WARN_NAMES) {
        ecs_strbuf_append(&names, ", %d more", loading - BOX_TEXT_WARN_NAMES);
    }

    if (working && loading) {
        ecs_strbuf_appendstr(&names, ")");
    }

    char *list = ecs_strbuf_get(&names);
    ecs_warn("headless text wait timed out after %.1f s: %d font or glyph job(s) in flight, "
        "%d job(s) running, %d font load(s) not applied yet%s", waited, working,
        box_jobs_running(world), loading, list ? list : "");
    ecs_os_free(list);
}

/** Lay out the texts whose atlas page grew or whose font changed.
 *
 * @param it The iterator of the system
 */
static void BoxTextRefresh(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    if (s) {
        box_text_relayout(it->world, s, false);
    }
}

/** Create a font entity of box.text with a path, which loads once a Text or a styled glyph
 * needs it.
 *
 * @param world The world
 * @param name Name of the entity
 * @param path The font file
 * @return The entity
 */
static ecs_entity_t box_text_default_font(
    ecs_world_t *world,
    const char *name,
    const char *path)
{
    ecs_entity_t result = ecs_entity(world, { .name = name });
    ecs_set(world, result, Font, {
        .path = ECS_CONST_CAST(char*, path),
        .atlas_pages = BOX_TEXT_ATLAS_PAGES_DEFAULT
    });

    return result;
}

/** Create the registry of a world, box.text.DefaultFont and box.text.MonoFont with their
 * variants.
 *
 * @param world The world
 * @param quads The glyph quad counts the hooks of TextGlyphs own
 */
static void box_text_state_init(
    ecs_world_t *world,
    box_text_quads_t *quads)
{
    box_text_state_t *s = ecs_os_calloc_t(box_text_state_t);
    s->quads = quads;
    ecs_map_init(&s->fonts, NULL);
    ecs_vec_init_t(NULL, &s->released, uint32_t, 0);
    ecs_vec_init_t(NULL, &s->placed, box_text_placed_t, 0);
    ecs_vec_init_t(NULL, &s->lines, float, 0);
    ecs_vec_init_t(NULL, &s->carets, box_text_caret_t, 0);
    ecs_vec_init_t(NULL, &s->rows, box_text_row_t, 0);
    ecs_vec_init_t(NULL, &s->texts, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &s->styles, box_text_style_t, 0);
    ecs_vec_init_t(NULL, &s->edges, box_text_style_t, 0);
    s->next_page = BOX_TEXT_PAGE_FIRST;
    s->watch = box_file_watch_kind(world, "font", box_text_font_changed, NULL);
    s->jobs = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "text",
        .task = BOX_TASK_FONTS,
        .blocking = true,
        .headless_wait = BOX_TEXT_HEADLESS_WAIT,
        .warn = box_text_warn_timeout,
        .watch = s->watch
    });
    s->query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Texts" }),
        .terms = {{ .id = ecs_id(Text), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto,
        .flags = EcsQueryMatchDisabled
    });
    ecs_singleton_ensure(world, TextRegistry)->state = s;
    s->default_font = box_text_default_font(world, "DefaultFont", BOX_TEXT_DEFAULT_FONT);
    ecs_set(world, s->default_font, FontVariants, {
        .bold = box_text_default_font(world, "DefaultFontBold", BOX_TEXT_DEFAULT_FONT_BOLD),
        .italic = box_text_default_font(world, "DefaultFontItalic",
            BOX_TEXT_DEFAULT_FONT_ITALIC),
        .bold_italic = box_text_default_font(world, "DefaultFontBoldItalic",
            BOX_TEXT_DEFAULT_FONT_BOLD_ITALIC)
    });
    ecs_set(world, box_text_default_font(world, "MonoFont", BOX_TEXT_MONO_FONT), FontVariants, {
        .bold = box_text_default_font(world, "MonoFontBold", BOX_TEXT_MONO_FONT_BOLD),
        .italic = box_text_default_font(world, "MonoFontItalic", BOX_TEXT_MONO_FONT_ITALIC),
        .bold_italic = box_text_default_font(world, "MonoFontBoldItalic",
            BOX_TEXT_MONO_FONT_BOLD_ITALIC)
    });
}

/** Construct Text values with the documented size and box.text.DefaultFont.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose context points to the default font entity
 */
static void box_text_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const ecs_entity_t *font = ti->hooks.ctx;
    Text *values = ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        values[i] = (Text){ .size = BOX_TEXT_SIZE_DEFAULT, .font = *font };
    }
}

/** Free the default font entity the Text constructor reads.
 *
 * @param ctx The entity
 */
static void box_text_ctor_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Release idle atlas pages beyond the budget of each font once a layout, a removed Text or a
 * Font change may have left some.
 *
 * @param it The iterator of the system
 */
static void BoxTextTrim(
    ecs_iter_t *it)
{
    box_text_state_t *s = box_text_state_get(it->world);
    if (s && s->trim) {
        s->trim = false;
        box_text_atlas_trim(it->world, s);
    }
}

/** Register the observers and systems of box.text.
 *
 * @param world The world
 */
static void box_text_systems_init(
    ecs_world_t *world)
{
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(Text) }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = BoxTextOnSet
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemove" }),
        .query.terms = {{ .id = ecs_id(Text) }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = BoxTextOnRemove
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SpansOnChange" }),
        .query.terms = {{ .id = ecs_id(TextSpans) }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxTextSpansOnChange
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FontOnSet" }),
        .query.terms = {{ .id = ecs_id(Font) }},
        .events = { EcsOnSet },
        .callback = BoxFontOnSet
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FontOnRemove" }),
        .query.terms = {{ .id = ecs_id(Font) }},
        .events = { EcsOnRemove },
        .callback = BoxFontOnRemove
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FontVariantsOnChange" }),
        .query.terms = {{ .id = ecs_id(FontVariants) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxFontVariantsOnChange
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Refresh" }),
        .phase = EcsOnStore,
        .run = BoxTextRefresh,
        .immediate = true
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Trim" }),
        .phase = EcsOnStore,
        .run = BoxTextTrim
    });
}

void BoxTextImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxText);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxJobs);

    ECS_META_COMPONENT(world, Font);
    ECS_META_COMPONENT(world, FontVariants);
    ECS_COMPONENT_DEFINE(world, FontStatus);
    box_types_load_status(world, ecs_id(FontStatus));
    ecs_set_name_prefix(world, "Text");
    ECS_META_COMPONENT(world, TextWrap);
    ECS_META_COMPONENT(world, Text);
    ECS_META_COMPONENT(world, TextBounds);
    ecs_add_id(world, ecs_id(TextBounds), RuntimeState);
    ECS_META_COMPONENT(world, TextCaret);
    ECS_META_COMPONENT(world, TextSpan);
    ECS_META_COMPONENT(world, TextSpans);
    ECS_META_COMPONENT(world, TextSyntax);
    box_owned_hooks(world, Font, BOX_OWNED_STR(Font, path));
    box_types_default(world, Font, { .atlas_pages = BOX_TEXT_ATLAS_PAGES_DEFAULT });
    box_owned_hooks(world, Text, BOX_OWNED_STR(Text, value));
    box_owned_hooks(world, TextSpans, BOX_OWNED_VEC(TextSpans, spans, TextSpan));
    box_text_syntax_init(world);

    box_text_quads_t *quads = ecs_os_calloc_t(box_text_quads_t);
    ecs_map_init(&quads->pages, NULL);
    ECS_COMPONENT_DEFINE(world, TextGlyphs);
    ecs_set_hooks(world, TextGlyphs, {
        .ctor = box_text_glyphs_ctor,
        .dtor = box_text_glyphs_dtor,
        .copy = box_text_glyphs_copy,
        .move = box_text_glyphs_move,
        .lifecycle_ctx = quads,
        .lifecycle_ctx_free = box_text_quads_free
    });
    ECS_COMPONENT_DEFINE(world, TextRegistry);
    box_state_hooks(world, TextRegistry, box_text_state_free);
    ecs_set_name_prefix(world, NULL);
    ecs_add_pair(world, ecs_id(Text), EcsWith, ecs_id(TextGlyphs));
    ecs_add_pair(world, ecs_id(Text), EcsWith, ecs_id(TextBounds));

    box_text_systems_init(world);
    box_text_state_init(world, quads);
    box_layout_text_register(world, &(box_layout_text_t){
        .component = ecs_id(Text),
        .bounds = ecs_id(TextBounds),
        .measure = box_text_measure,
        .wrap = box_text_wrap_to
    });

    ecs_entity_t *font = ecs_os_malloc_t(ecs_entity_t);
    *font = box_text_state_get(world)->default_font;
    ecs_set_hooks(world, Text, {
        .ctor = box_text_ctor,
        .ctx = font,
        .ctx_free = box_text_ctor_free
    });
}
