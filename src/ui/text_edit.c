/**
 * @file ui/text_edit.c
 * @brief TextEdit: a text field of one line or of many edited per key and pointer event, its
 * private parts (content, text, selection, caret), its undo history and the sync that draws them
 * and keeps the caret in view.
 */

#include "text_edit.h"
#include <math.h>
#include <string.h>

ECS_COMPONENT_DECLARE(TextEditState);
ECS_TAG_DECLARE(TextEditPart);

/** Construct TextEdit values with the default size and font.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose hooks ctx is the default font
 */
static void box_ui_text_edit_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const ecs_entity_t *font = ti->hooks.ctx;
    TextEdit *values = ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        values[i] = (TextEdit){ .size = BOX_UI_EDIT_SIZE_DEFAULT, .font = *font };
    }
}

/** Free the context of the TextEdit constructor.
 *
 * @param ctx The default font
 */
static void box_ui_text_edit_ctor_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Destruct TextEditState values, freeing their undo histories.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_ui_text_edit_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextEditState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_ui_edit_history_free(values[i].history);
    }
}

/** Move TextEditState values, their undo histories with them.
 *
 * @param dst_ptr The components moved to
 * @param src_ptr The components moved from, left without a history
 * @param count Number of components
 * @param ti Type info
 */
static void box_ui_text_edit_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextEditState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_ui_edit_history_free(dst[i].history);
        dst[i] = src[i];
        src[i].history = NULL;
    }
}

/** Copy TextEditState values without their undo histories, which belong to one entity.
 *
 * @param dst_ptr The components copied to
 * @param src_ptr The components copied from
 * @param count Number of components
 * @param ti Type info
 */
static void box_ui_text_edit_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TextEditState *dst = dst_ptr;
    const TextEditState *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_ui_edit_history_free(dst[i].history);
        dst[i] = src[i];
        dst[i].history = NULL;
    }
}

double box_ui_edit_now(
    const ecs_world_t *world)
{
    return (double)ecs_get_world_info(world)->world_time_total;
}

int32_t box_ui_edit_kind(
    int32_t code)
{
    int32_t result = BOX_UI_EDIT_OTHER;
    if (code <= ' ') {
        result = BOX_UI_EDIT_SPACE;
    } else if (code > 0x7F || (code >= '0' && code <= '9') || (code >= 'a' && code <= 'z') ||
        (code >= 'A' && code <= 'Z'))
    {
        result = BOX_UI_EDIT_WORD;
    }

    return result;
}

/** Find where a word move goes in a string: past the spaces next to the offset, then past one
 * run of word characters or of other characters. Decodes forward from the start, without
 * allocating, since only a forward read finds the maximal subparts of ill formed sequences.
 *
 * @param str The string
 * @param at The byte offset, taken as the start of the character it is in
 * @param forward Whether the move goes right, to the end of the run
 * @return The byte offset the move ends at
 */
static int32_t box_ui_edit_word(
    const char *str,
    int32_t at,
    bool forward)
{
    const char *p = str, *next = str;
    int32_t kind = -1, prev = -1, start = 0, result = 0;
    while (p[0]) {
        next = p;
        kind = box_ui_edit_kind(box_utf8_next(&next));
        if ((int32_t)(next - str) > at) {
            break;
        }

        start = kind != prev ? (int32_t)(p - str) : start;
        result = kind != BOX_UI_EDIT_SPACE ? start : result;
        prev = kind;
        p = next;
    }

    if (forward) {
        for (prev = BOX_UI_EDIT_SPACE; p[0] && (kind == prev || prev == BOX_UI_EDIT_SPACE);) {
            prev = prev == BOX_UI_EDIT_SPACE ? kind : prev;
            p = next;
            kind = p[0] ? box_ui_edit_kind(box_utf8_next(&next)) : -1;
        }

        result = (int32_t)(p - str);
    }

    return result;
}

int32_t box_ui_word_move(
    const char *text,
    int32_t offset,
    bool forward)
{
    return box_ui_edit_word(text ? text : "", offset, forward);
}

int32_t box_ui_edit_word_move(
    const box_ui_edit_t *ed,
    int32_t at,
    bool forward)
{
    int32_t result = forward ? ed->length : 0;
    if (!ed->te->password) {
        result = box_ui_edit_word(ed->value, at, forward);
    }

    return result;
}

void box_ui_edit_word_at(
    const box_ui_edit_t *ed,
    int32_t at,
    int32_t *range)
{
    const char *str = ed->value, *p = str, *next;
    int32_t kind = -1, code_kind, start = 0;
    bool found = false;
    if (ed->te->password) {
        p = &str[ed->length];
    } else {
        while (p[0]) {
            next = p;
            code_kind = box_ui_edit_kind(box_utf8_next(&next));
            if (code_kind != kind && found) {
                break;
            }

            start = code_kind != kind ? (int32_t)(p - str) : start;
            kind = code_kind;
            found = (int32_t)(next - str) > at;
            p = next;
        }
    }

    range[0] = start;
    range[1] = (int32_t)(p - str);
}

int32_t box_ui_edit_line_start(
    const char *value,
    int32_t at)
{
    while (at > 0 && value[at - 1] != '\n') {
        at --;
    }

    return at;
}

int32_t box_ui_edit_line_end(
    const char *value,
    int32_t length,
    int32_t at)
{
    while (at < length && value[at] != '\n') {
        at ++;
    }

    return at;
}

int32_t box_ui_edit_indent_end(
    const char *value,
    int32_t length,
    int32_t start)
{
    while (start < length && (value[start] == ' ' || value[start] == '\t')) {
        start ++;
    }

    return start;
}

int32_t box_ui_edit_lines(
    const char *value,
    int32_t length,
    int32_t at,
    int32_t *line,
    int32_t *column)
{
    int32_t i, result = 1, start = 0;
    *line = 0;
    for (i = 0; i < length; i ++) {
        if (value[i] == '\n') {
            result ++;
            if (i < at) {
                *line += 1;
                start = i + 1;
            }
        }
    }

    *column = box_utf8_count(value, length, start, at);

    return result;
}

int32_t box_ui_edit_shown(
    const box_ui_edit_t *ed,
    int32_t at)
{
    int32_t result = at;
    if (!ed->length) {
        result = 0;
    } else if (ed->te->password) {
        result = box_utf8_count(ed->value, ed->length, 0, at) * BOX_UI_EDIT_BULLET_SIZE;
    }

    return result;
}

int32_t box_ui_edit_unshown(
    const box_ui_edit_t *ed,
    int32_t at)
{
    int32_t result = 0, chars;
    if (!ed->length) {
        result = 0;
    } else if (ed->te->password) {
        for (chars = at / BOX_UI_EDIT_BULLET_SIZE; chars > 0 && result < ed->length; chars --) {
            result = box_utf8_next_at(ed->value, ed->length, result);
        }
    } else {
        result = box_utf8_floor(ed->value, ed->length, at);
    }

    return result;
}

/** Create a part of a TextEdit inside its content element.
 *
 * @param world The world
 * @param content The content element
 * @param z Position z, which orders the parts
 * @return The part
 */
static ecs_entity_t box_ui_edit_part(
    ecs_world_t *world,
    ecs_entity_t content,
    float z)
{
    ecs_entity_t result = ecs_new_w_pair(world, EcsChildOf, content);
    ecs_add_id(world, result, PickThrough);
    ecs_set(world, result, Position, {0, 0, z});

    return result;
}

/** Get the parts of a TextEdit, building them and the Layout and Cursor of the entity first
 * when it has none yet.
 *
 * @param world The world, not deferred
 * @param e The entity with a TextEdit
 * @return Its parts
 */
static TextEditState* box_ui_edit_setup(
    ecs_world_t *world,
    ecs_entity_t e)
{
    TextEditState *result = ecs_get_mut(world, e, TextEditState);
    const TextEdit *te = ecs_get(world, e, TextEdit);
    TextEditState s = { .dirty = true, .reveal = true };
    float size;
    ecs_entity_t font;
    if (result || !te) {
        goto done;
    }

    size = te->size;
    font = te->font;
    if (!ecs_has(world, e, Layout)) {
        ecs_set(world, e, Layout, {0});
        s.added_layout = true;
    }

    if (!ecs_has(world, e, Cursor)) {
        ecs_set(world, e, Cursor, { .shape = CursorText });
        s.added_cursor = true;
    }

    s.content = ecs_new_w_pair(world, EcsChildOf, e);
    ecs_add_id(world, s.content, TextEditPart);
    ecs_add_id(world, s.content, PickThrough);
    ecs_add_id(world, s.content, ClipChildren);
    ecs_set(world, s.content, Position, {0, 0, 0});
    ecs_set(world, s.content, LayoutItem, {
        .width = { .mode = SizeModeGrow, .value = 1 },
        .height = te->multiline ? (Sizing){ .mode = SizeModeGrow, .value = 1 } :
            (Sizing){ .mode = SizeModeFixed, .value = size * BOX_UI_EDIT_LINE_GUESS },
        .v = VAlignMiddle
    });
    s.selection = box_ui_edit_part(world, s.content, BOX_UI_EDIT_Z_SELECTION);
    ecs_set(world, s.selection, Rect, {0, 0});
    s.text = box_ui_edit_part(world, s.content, BOX_UI_EDIT_Z_TEXT);
    ecs_add_id(world, s.text, TextEditPart);
    ecs_set(world, s.text, Text, { .value = "", .size = size, .font = font });
    s.caret = box_ui_edit_part(world, s.content, BOX_UI_EDIT_Z_CARET);
    ecs_set(world, s.caret, Rect, {0, 0});
    ecs_set_ptr(world, e, TextEditState, &s);
    result = ecs_get_mut(world, e, TextEditState);
done:
    return result;
}

bool box_ui_edit_begin(
    ecs_world_t *world,
    ecs_entity_t e,
    box_ui_edit_t *ed)
{
    const TextEditStatus *status;
    bool result = false;
    ecs_os_zeromem(ed);
    if (!e || !ecs_is_alive(world, e) || !ecs_has(world, e, TextEdit)) {
        goto done;
    }

    ed->s = box_ui_edit_setup(world, e);
    ed->te = ecs_get(world, e, TextEdit);
    status = ecs_get(world, e, TextEditStatus);
    if (!ed->s || !ed->te) {
        goto done;
    }

    ed->e = e;
    ed->status = status ? *status : (TextEditStatus){0};
    ed->value = ed->te->value ? ed->te->value : "";
    ed->length = (int32_t)strlen(ed->value);
    result = true;
done:
    return result;
}

/** Set the color of a part when it differs.
 *
 * @param world The world
 * @param e The part
 * @param color The color
 */
static void box_ui_edit_color(
    ecs_world_t *world,
    ecs_entity_t e,
    Rgb color)
{
    const Rgb *cur = ecs_get(world, e, Rgb);
    if (!cur || cur->r != color.r || cur->g != color.g || cur->b != color.b) {
        ecs_set_ptr(world, e, Rgb, &color);
    }
}

/** Set the place and size of a part when they differ.
 *
 * @param world The world
 * @param e The part
 * @param x Position x
 * @param y Position y
 * @param z Position z
 * @param size Rect of the part, NULL to leave it
 */
static void box_ui_edit_place(
    ecs_world_t *world,
    ecs_entity_t e,
    float x,
    float y,
    float z,
    const Rect *size)
{
    const Position *p = ecs_get(world, e, Position);
    const Rect *r = size ? ecs_get(world, e, Rect) : NULL;
    if (!p || p->x != x || p->y != y || p->z != z) {
        ecs_set(world, e, Position, {x, y, z});
    }

    if (size && (!r || r->width != size->width || r->height != size->height)) {
        ecs_set_ptr(world, e, Rect, size);
    }
}

/** Write what the Text part shows: the placeholder for an empty value, a bullet per character
 * of a password, else the value. Control bytes show as spaces, except the newlines of a
 * multiline edit, so a single line edit stays on one line.
 *
 * @param world The world
 * @param ed The edit
 */
static void box_ui_edit_show(
    ecs_world_t *world,
    const box_ui_edit_t *ed)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    const char *src = ed->length ? ed->value :
        (ed->te->placeholder ? ed->te->placeholder : "");
    const Text *cur = ecs_get(world, ed->s->text, Text);
    char *shown;
    int32_t i, chars;
    if (ed->length && ed->te->password) {
        for (chars = box_utf8_count(ed->value, ed->length, 0, ed->length); chars; chars --) {
            ecs_strbuf_appendstrn(&buf, BOX_UI_EDIT_BULLET, BOX_UI_EDIT_BULLET_SIZE);
        }
    } else {
        ecs_strbuf_appendstr(&buf, src);
    }

    shown = ecs_strbuf_get(&buf);
    shown = shown ? shown : ecs_os_strdup("");
    for (i = 0; shown[i]; i ++) {
        bool newline = shown[i] == '\n' && ed->te->multiline;
        if (!newline && ((unsigned char)shown[i] < 0x20 || shown[i] == 0x7F)) {
            shown[i] = ' ';
        }
    }

    if (!cur || !cur->value || strcmp(cur->value, shown) || cur->size != ed->te->size ||
        cur->font != ed->te->font)
    {
        ecs_set(world, ed->s->text, Text, {
            .value = shown, .size = ed->te->size, .font = ed->te->font });
    }

    ecs_os_free(shown);
}

/** Give the Text part the TextSyntax of the entity, or else its TextSpans, which color and style
 * byte ranges of the value, while it shows the value; remove them while it shows a placeholder or
 * a password.
 *
 * @param world The world
 * @param ed The edit
 */
static void box_ui_edit_spans(
    ecs_world_t *world,
    const box_ui_edit_t *ed)
{
    bool value = ed->length && !ed->te->password;
    const TextSyntax *syntax = value ? ecs_get(world, ed->e, TextSyntax) : NULL;
    const TextSyntax *cur_syntax = ecs_get(world, ed->s->text, TextSyntax);
    const TextSpans *src = value && !syntax ? ecs_get(world, ed->e, TextSpans) : NULL;
    const TextSpans *cur = NULL;
    int32_t count = src ? ecs_vec_count(&src->spans) : 0;
    if (syntax) {
        if (!cur_syntax || memcmp(cur_syntax, syntax, sizeof(TextSyntax))) {
            ecs_set_ptr(world, ed->s->text, TextSyntax, syntax);
        }
    } else {
        if (cur_syntax) {
            ecs_remove(world, ed->s->text, TextSyntax);
        }

        cur = ecs_get(world, ed->s->text, TextSpans);
        if (!count) {
            if (cur) {
                ecs_remove(world, ed->s->text, TextSpans);
            }
        } else if (!cur || ecs_vec_count(&cur->spans) != count ||
            memcmp(ecs_vec_first(&cur->spans), ecs_vec_first(&src->spans),
                (size_t)count * sizeof(TextSpan)))
        {
            ecs_set_ptr(world, ed->s->text, TextSpans, src);
        }
    }
}

/** Get the place of the pointer of an event in the content element of a TextEdit.
 *
 * @param world The world
 * @param s The parts
 * @param point The point of the event in the scene
 * @param local Receives x and y in the content element
 * @return False while the content element has no transform
 */
static bool box_ui_edit_local(
    const ecs_world_t *world,
    const TextEditState *s,
    const float *point,
    float *local)
{
    WorldTransform t_buf;
    const WorldTransform *t = box_transform_world(world, s->content, &t_buf);
    if (t) {
        mat4 m, inv;
        vec3 p;
        box_transform_mat4(t, NULL, m);
        glm_mat4_inv(m, inv);
        glm_mat4_mulv3(inv, ECS_CONST_CAST(float*, point), 1.0f, p);
        local[0] = p[0];
        local[1] = p[1];
    }

    return t != NULL;
}

/** Get the caret of the value nearest to a place in the content element.
 *
 * @param world The world
 * @param ed The edit
 * @param x X in the content element
 * @param y Y in the content element
 * @param under Receives the character under the place, the one the caret follows when the place
 * is left of it; may be NULL
 * @return Byte offset of the caret in the value
 */
static int32_t box_ui_edit_hit(
    ecs_world_t *world,
    const box_ui_edit_t *ed,
    float x,
    float y,
    int32_t *under)
{
    const Position *p = ecs_get(world, ed->s->text, Position);
    float tx = x - (p ? p->x : 0), ty = y - (p ? p->y : 0);
    int32_t shown = box_text_hit(world, ed->s->text, tx, ty);
    int32_t result = box_ui_edit_unshown(ed, shown);
    TextCaret c;
    if (under) {
        bool left = box_text_caret(world, ed->s->text, shown, &c) && tx < c.x;
        *under = left && result > 0 && ed->value[result - 1] != '\n' ?
            box_utf8_prev_at(ed->value, ed->length, result) : result;
    }

    return result;
}

void box_ui_edit_seal(
    box_ui_edit_t *ed)
{
    box_ui_edit_history_t *h = ed->s->history;
    if (h && ecs_vec_count(&h->undo)) {
        ecs_vec_last_t(&h->undo, box_ui_edit_step_t)->sealed = true;
    }
}

void box_ui_edit_move(
    const ecs_world_t *world,
    box_ui_edit_t *ed,
    int32_t caret,
    bool extend)
{
    if (caret != ed->status.caret) {
        box_ui_edit_seal(ed);
    }

    ed->status.caret = caret;
    if (!extend) {
        ed->status.anchor = caret;
    }

    ed->s->blink = box_ui_edit_now(world);
    ed->s->reveal = true;
    ed->s->goal = false;
}

/** Follow the pointer of a held left press: move the caret to it, by word after a double
 * click, nothing after a triple click.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param x X of the pointer in the content element
 * @param y Y of the pointer in the content element
 */
static void box_ui_edit_drag(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    float x,
    float y)
{
    int32_t under, run[2], hit = box_ui_edit_hit(world, ed, x, y, &under);
    int32_t caret = ed->status.caret, anchor = ed->status.anchor;
    if (st->edit_clicks == 1) {
        caret = hit;
    } else if (st->edit_clicks == 2 && hit < st->edit_word[0]) {
        box_ui_edit_word_at(ed, under, run);
        anchor = st->edit_word[1];
        caret = run[0];
    } else if (st->edit_clicks == 2 && hit > st->edit_word[1]) {
        box_ui_edit_word_at(ed, under, run);
        anchor = st->edit_word[0];
        caret = run[1];
    } else if (st->edit_clicks == 2) {
        anchor = st->edit_word[0];
        caret = st->edit_word[1];
    }

    if (caret != ed->status.caret || anchor != ed->status.anchor) {
        box_ui_edit_move(world, ed, caret, true);
        ed->status.anchor = anchor;
    }
}

/** Scroll an edit so its caret is in view with a margin left and right, and clamp the scroll
 * to the text. Only the parts of the scroll that follow the caret change while it is not to be
 * revealed, so the wheel can scroll a multiline edit away from its caret.
 *
 * @param ed The edit, whose status receives the scroll
 * @param carets Carets of the start of the value, the caret, the anchor and the end
 * @param w Width of the content element
 * @param h Height of the content element
 * @param right Width of the text, its widest line
 * @param reveal Whether to scroll the caret into view
 */
static void box_ui_edit_scroll(
    box_ui_edit_t *ed,
    const TextCaret *carets,
    float w,
    float h,
    float right,
    bool reveal)
{
    float scroll = ed->status.scroll, scroll_y = ed->status.scroll_y;
    float margin = fminf(ed->te->size * 0.5f, w * 0.25f);
    float xc = carets[1].x - carets[0].x, top = carets[0].y + carets[0].height;
    float ct = top - (carets[1].y + carets[1].height), cb = ct + carets[1].height;
    float total = top - carets[3].y;
    if (w > 0 && reveal) {
        scroll = xc - scroll > w - margin ? xc - w + margin : scroll;
        scroll = xc - scroll < margin ? xc - margin : scroll;
    }

    if (ed->te->multiline && h > 0 && reveal) {
        scroll_y = cb - scroll_y > h ? cb - h : scroll_y;
        scroll_y = ct < scroll_y ? ct : scroll_y;
    }

    scroll = w > 0 ? fmaxf(fminf(scroll, fmaxf(0, right - w + margin)), 0) : 0;
    scroll_y = ed->te->multiline ? fmaxf(fminf(scroll_y, fmaxf(0, total - h)), 0) : 0;
    ed->s->scroll_max[0] = fmaxf(0, right - w + margin);
    ed->s->scroll_max[1] = ed->te->multiline ? fmaxf(0, total - h) : 0;
    ed->status.scroll = scroll;
    ed->status.scroll_y = scroll_y;
}

/** Place the selection of an edit: one rect on one line, else one from the first end to the
 * right of the text, one over the lines between and one from the left to the second end.
 *
 * @param world The world
 * @param ed The edit
 * @param carets Carets of the start of the value, the caret, the anchor and the end
 * @param left X of the start of the lines in the content element
 * @param ty Y of the Text part in the content element
 * @param right Right of the selection of a line it goes past, from the start of the lines
 */
static void box_ui_edit_select(
    ecs_world_t *world,
    const box_ui_edit_t *ed,
    const TextCaret *carets,
    float left,
    float ty,
    float right)
{
    const TextEditState *s = ed->s;
    bool shown = s->focused && ed->status.caret != ed->status.anchor;
    bool forward = ed->status.caret > ed->status.anchor;
    const TextCaret *a = forward ? &carets[2] : &carets[1], *b = forward ? &carets[1] : &carets[2];
    float x0 = a->x - carets[0].x, x1 = b->x - carets[0].x, ya = ty + a->y + a->height * 0.5f;
    float yb = ty + b->y + b->height * 0.5f, gap = a->y - (b->y + b->height);
    Rect none = {0, 0};
    if (!shown || a->line == b->line) {
        box_ui_edit_place(world, s->selection, left + (x0 + x1) * 0.5f, ya,
            BOX_UI_EDIT_Z_SELECTION, shown && x1 > x0 ? &(Rect){ x1 - x0, a->height } : &none);
        if (s->selection_mid) {
            box_ui_edit_place(world, s->selection_mid, 0, 0, BOX_UI_EDIT_Z_SELECTION, &none);
            box_ui_edit_place(world, s->selection_end, 0, 0, BOX_UI_EDIT_Z_SELECTION, &none);
        }
    } else {
        float r0 = fmaxf(right, x0);
        box_ui_edit_place(world, s->selection, left + (x0 + r0) * 0.5f, ya,
            BOX_UI_EDIT_Z_SELECTION, &(Rect){ r0 - x0, a->height });
        box_ui_edit_place(world, s->selection_mid, left + right * 0.5f,
            ty + b->y + b->height + gap * 0.5f, BOX_UI_EDIT_Z_SELECTION,
            gap > 0 ? &(Rect){ right, gap } : &none);
        box_ui_edit_place(world, s->selection_end, left + x1 * 0.5f, yb,
            BOX_UI_EDIT_Z_SELECTION, &(Rect){ x1, b->height });
    }
}

/** Fit the content element of an edit: one line high for a single line, else as high as the
 * entity lets it grow.
 *
 * @param world The world
 * @param ed The edit
 * @param line_height Height of a line of the text
 */
static void box_ui_edit_fit(
    ecs_world_t *world,
    const box_ui_edit_t *ed,
    float line_height)
{
    const LayoutItem *li = ecs_get(world, ed->s->content, LayoutItem);
    Sizing height = ed->te->multiline ? (Sizing){ .mode = SizeModeGrow, .value = 1 } :
        (Sizing){ .mode = SizeModeFixed, .value = line_height };
    if (li && (li->height.mode != height.mode || li->height.value != height.value)) {
        LayoutItem item = *li;
        item.height = height;
        ecs_set_ptr(world, ed->s->content, LayoutItem, &item);
    }
}

/** Draw an edit: the shown text, the scroll that keeps the caret in view, the caret while
 * focused and in the on phase of its blink, the selection while focused, the height of the
 * content element and TextEditStatus.
 *
 * Takes in a value set from outside first, keeping the caret and the anchor where they fit.
 *
 * @param world The world, not deferred
 * @param st The module state
 * @param ed The edit
 */
static void box_ui_edit_sync(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed)
{
    const UiTheme *t = st->theme ? ecs_get(world, st->theme, UiTheme) : NULL;
    UiTheme theme = t ? *t : (UiTheme){0};
    TextEditState *s = ed->s;
    ecs_entity_t e = ed->e;
    bool focused = st->focused == e, multi = ed->te->multiline, on;
    double now = box_ui_edit_now(world);
    TextCaret carets[4];
    int32_t offsets[4];
    const LayoutBounds *lb;
    const TextBounds *tb;
    const TextEditStatus *cur;
    float w, h, left, ty, right, xc;
    ed->status.caret = box_utf8_floor(ed->value, ed->length, ed->status.caret);
    ed->status.anchor = box_utf8_floor(ed->value, ed->length, ed->status.anchor);
    s->dirty = false;
    if (focused != s->focused) {
        s->focused = focused;
        s->blink = now;
        s->reveal = true;
    }

    box_ui_edit_show(world, ed);
    box_ui_edit_spans(world, ed);
    box_ui_edit_color(world, s->text, !ed->length ? theme.text_muted : theme.text);
    box_ui_edit_color(world, s->selection, theme.selection);
    if (multi && !s->selection_mid) {
        s->selection_mid = box_ui_edit_part(world, s->content, BOX_UI_EDIT_Z_SELECTION);
        ecs_set(world, s->selection_mid, Rect, {0, 0});
        s->selection_end = box_ui_edit_part(world, s->content, BOX_UI_EDIT_Z_SELECTION);
        ecs_set(world, s->selection_end, Rect, {0, 0});
    }

    if (s->selection_mid) {
        box_ui_edit_color(world, s->selection_mid, theme.selection);
        box_ui_edit_color(world, s->selection_end, theme.selection);
    }

    box_ui_edit_color(world, s->caret, theme.caret);
    lb = ecs_get(world, s->content, LayoutBounds);
    w = lb ? lb->width : 0;
    h = lb ? lb->height : 0;
    if (st->edit_press == e && focused && w > 0 &&
        (st->edit_pointer[0] < -w * 0.5f || st->edit_pointer[0] > w * 0.5f || (multi &&
        (st->edit_pointer[1] < -h * 0.5f || st->edit_pointer[1] > h * 0.5f))))
    {
        box_ui_edit_drag(world, st, ed, st->edit_pointer[0], st->edit_pointer[1]);
    }

    ed->status.lines = box_ui_edit_lines(
        ed->value, ed->length, ed->status.caret, &ed->status.line, &ed->status.column);
    offsets[0] = 0;
    offsets[1] = box_ui_edit_shown(ed, ed->status.caret);
    offsets[2] = box_ui_edit_shown(ed, ed->status.anchor);
    offsets[3] = box_ui_edit_shown(ed, ed->length);
    if (!box_text_carets(world, s->text, offsets, 4, carets)) {
        if (!multi) {
            box_ui_edit_place(world, s->caret, 0, 0, BOX_UI_EDIT_Z_CARET, &(Rect){0, 0});
            box_ui_edit_place(world, s->selection, 0, 0, BOX_UI_EDIT_Z_SELECTION,
                &(Rect){0, 0});
            ed->status.scroll = 0;
        }

        goto publish;
    }

    box_ui_edit_fit(world, ed, carets[0].height);
    tb = ecs_get(world, s->text, TextBounds);
    right = multi && tb ? tb->width : carets[3].x - carets[0].x;
    box_ui_edit_scroll(ed, carets, w, h, right, s->reveal || !multi);
    s->reveal = false;
    left = -w * 0.5f - ed->status.scroll;
    ty = multi ? h * 0.5f - (carets[0].y + carets[0].height) + ed->status.scroll_y : 0;
    on = focused && (theme.caret_blink <= 0 ||
        fmod(now - s->blink, 2.0 * (double)theme.caret_blink) < (double)theme.caret_blink);
    box_ui_edit_place(world, s->text, left - carets[0].x, ty, BOX_UI_EDIT_Z_TEXT, NULL);
    xc = carets[1].x - carets[0].x;
    box_ui_edit_place(world, s->caret, left + xc, ty + carets[1].y + carets[1].height * 0.5f,
        BOX_UI_EDIT_Z_CARET,
        &(Rect){ on ? BOX_UI_EDIT_CARET_WIDTH : 0, on ? carets[1].height : 0 });
    box_ui_edit_select(world, ed, carets, left, ty, fmaxf(right, ed->status.scroll + w));
    ed->status.line_height = carets[0].height;
publish:
    ed->status.focused = focused;
    cur = ecs_get(world, e, TextEditStatus);
    if (!cur || ecs_os_memcmp_t(cur, &ed->status, TextEditStatus)) {
        ecs_set_ptr(world, e, TextEditStatus, &ed->status);
    }
}

void box_ui_edit_end(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed)
{
    box_ui_edit_t cur;
    if (box_ui_edit_begin(world, ed->e, &cur)) {
        cur.status.caret = ed->status.caret;
        cur.status.anchor = ed->status.anchor;
        box_ui_edit_sync(world, st, &cur);
    }
}

/** Start the selection of a left press on a focused TextEdit: the caret at the hit, a word for
 * the second click, everything for the third, the selection extended with shift.
 *
 * @param world The world
 * @param st The module state
 * @param src The press
 * @param pick The pick of the press
 */
static void box_ui_edit_press(
    ecs_world_t *world,
    box_ui_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick)
{
    box_ui_edit_t ed;
    double now = box_ui_edit_now(world);
    float dx = src->screen_x - st->edit_click_at[0], dy = src->screen_y - st->edit_click_at[1];
    int32_t hit, under;
    float local[2];
    st->edit_press = 0;
    if (!pick->handler || pick->handler != st->focused ||
        !box_ui_edit_begin(world, pick->handler, &ed) ||
        !box_ui_edit_local(world, ed.s, pick->point, local))
    {
        goto done;
    }

    if (!src->shift && st->edit_click == ed.e &&
        now - st->edit_click_time <= BOX_UI_EDIT_CLICK_TIME &&
        dx * dx + dy * dy <= BOX_UI_EDIT_CLICK_DIST * BOX_UI_EDIT_CLICK_DIST)
    {
        st->edit_clicks = st->edit_clicks % 3 + 1;
    } else {
        st->edit_clicks = 1;
    }

    st->edit_click = ed.e;
    st->edit_click_time = now;
    st->edit_click_at[0] = src->screen_x;
    st->edit_click_at[1] = src->screen_y;
    st->edit_press = ed.e;
    st->edit_pointer[0] = local[0];
    st->edit_pointer[1] = local[1];
    hit = box_ui_edit_hit(world, &ed, local[0], local[1], &under);
    if (st->edit_clicks == 1) {
        box_ui_edit_move(world, &ed, hit, src->shift);
    } else if (st->edit_clicks == 2) {
        box_ui_edit_word_at(&ed, under, st->edit_word);
        box_ui_edit_move(world, &ed, st->edit_word[1], false);
        ed.status.anchor = st->edit_word[0];
    } else {
        box_ui_edit_move(world, &ed, ed.length, false);
        ed.status.anchor = 0;
    }

    box_ui_edit_end(world, st, &ed);
done:
    return;
}

void box_ui_text_edit_pointer(
    ecs_world_t *world,
    box_ui_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick,
    uint32_t pressed,
    uint32_t released)
{
    box_ui_edit_t ed;
    float local[2];
    if (pressed & 1u) {
        box_ui_edit_press(world, st, src, pick);
    } else if (st->edit_press && (src->buttons & 1u) && st->edit_press == st->focused &&
        box_ui_edit_begin(world, st->edit_press, &ed) &&
        box_ui_edit_local(world, ed.s, pick->point, local))
    {
        st->edit_pointer[0] = local[0];
        st->edit_pointer[1] = local[1];
        box_ui_edit_drag(world, st, &ed, local[0], local[1]);
        box_ui_edit_end(world, st, &ed);
    }

    if (released & 1u) {
        st->edit_press = 0;
    }
}

/** Queue a TextEdit for the next update, once.
 *
 * @param world The world
 * @param st The module state
 * @param e The entity
 */
static void box_ui_edit_mark(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e)
{
    TextEditState *s = ecs_get_mut(world, e, TextEditState);
    if (!s || !s->dirty) {
        if (s) {
            s->dirty = true;
        }

        ecs_vec_append_t(NULL, &st->edit_dirty, ecs_entity_t)[0] = e;
    }
}

bool box_ui_text_edit_scroll(
    ecs_world_t *world,
    box_ui_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick)
{
    ecs_entity_t e = pick->handler;
    const TextEdit *te = e && ecs_is_alive(world, e) ? ecs_get(world, e, TextEdit) : NULL;
    const TextEditState *s = te ? ecs_get(world, e, TextEditState) : NULL;
    const TextEditStatus *cur = s ? ecs_get(world, e, TextEditStatus) : NULL;
    float dx = src->shift ? src->delta_x + src->delta_y : src->delta_x;
    float dy = src->shift ? 0 : src->delta_y;
    TextEditStatus status;
    bool result = false;
    if (!te || !te->multiline || !cur || cur->line_height <= 0) {
        goto done;
    }

    status = *cur;
    status.scroll = fmaxf(0, fminf(s->scroll_max[0],
        status.scroll - dx * BOX_UI_EDIT_WHEEL_LINES * status.line_height));
    status.scroll_y = fmaxf(0, fminf(s->scroll_max[1],
        status.scroll_y - dy * BOX_UI_EDIT_WHEEL_LINES * status.line_height));
    result = status.scroll != cur->scroll || status.scroll_y != cur->scroll_y;
    if (result) {
        ecs_set_ptr(world, e, TextEditStatus, &status);
        box_ui_edit_mark(world, st, e);
    }

done:
    return result;
}

/** Remove what TextEdit added to an entity and its parts when the TextEdit is removed, unless
 * the entity is deleted. The changes go through the stage, the entity is mid table move.
 *
 * @param it Iterator of the observer
 */
static void box_ui_text_edit_on_remove(
    ecs_iter_t *it)
{
    bool deleted = !it->other_table || !ecs_table_get_type(it->other_table)->count;
    int32_t i;
    if (deleted) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const TextEditState *s = ecs_get(it->world, e, TextEditState);
        ecs_remove_id(it->stage, e, Focusable);
        ecs_remove_id(it->stage, e, KeyCapture);
        ecs_remove(it->stage, e, TextEditStatus);
        if (s && s->added_layout) {
            ecs_remove(it->stage, e, Layout);
        }

        if (s && s->added_cursor) {
            ecs_remove(it->stage, e, Cursor);
        }

        if (s && s->content) {
            ecs_delete(it->stage, s->content);
        }

        ecs_remove(it->stage, e, TextEditState);
    }

done:
    return;
}

/** Queue the TextEdits whose value or parameters were set. A value the edit did not write
 * itself drops its undo history, whose steps no longer apply to it, and reveals the caret.
 *
 * @param it Iterator of the observer
 */
static void box_ui_text_edit_on_set(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const TextEdit *te = ecs_get(world, e, TextEdit);
        TextEditState *s = ecs_get_mut(world, e, TextEditState);
        const char *value = te && te->value ? te->value : "";
        if (s && s->history &&
            s->history->hash != box_ui_edit_hash(value, (int32_t)strlen(value)))
        {
            box_ui_edit_steps_clear(&s->history->undo);
            box_ui_edit_steps_clear(&s->history->redo);
            s->reveal = true;
        }

        box_ui_edit_mark(world, it->ctx, e);
    }
}

/** Queue the TextEdits whose TextSpans or TextSyntax were set or removed.
 *
 * @param it Iterator of the observer
 */
static void box_ui_text_edit_on_spans(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_ui_edit_mark(world, it->ctx, it->entities[i]);
    }
}

/** Queue the TextEdit of a content part whose layout or a text part whose glyphs changed.
 *
 * @param it Iterator of the observer
 */
static void box_ui_text_edit_on_part(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = ecs_get_parent(world, it->entities[i]);
        e = e && ecs_has_id(world, e, TextEditPart) ? ecs_get_parent(world, e) : e;
        if (e && ecs_has(world, e, TextEditState)) {
            box_ui_edit_mark(world, it->ctx, e);
        }
    }
}

/** Queue every TextEdit when the theme of the UI was set.
 *
 * @param it Iterator of the observer
 */
static void box_ui_text_edit_on_theme(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    box_ui_state_t *st = it->ctx;
    int32_t i;
    for (i = 0; i < it->count && it->entities[i] != st->theme; i ++) { }
    if (i == it->count) {
        goto done;
    }

    ecs_iter_t qit = ecs_query_iter(world, st->edits);
    while (ecs_query_next(&qit)) {
        for (i = 0; i < qit.count; i ++) {
            box_ui_edit_mark(world, st, qit.entities[i]);
        }
    }

done:
    return;
}

/** Build the parts of new TextEdits and draw the TextEdits that changed after the layout ran:
 * values set from outside, the theme, the width of the layout, the glyphs of the text and the
 * focus. The focused TextEdit draws every frame, for the caret blink and the drag past an edge.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxUiTextEditUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    box_ui_state_t *st = it->ctx;
    ecs_vec_t list = st->edit_list;
    box_ui_edit_t ed;
    int32_t i;
    if (st->edit_focus != st->focused) {
        if (st->edit_focus && ecs_is_alive(world, st->edit_focus)) {
            box_ui_edit_mark(world, st, st->edit_focus);
        }

        st->edit_focus = st->focused;
    }

    if (st->focused && ecs_is_alive(world, st->focused)) {
        box_ui_edit_mark(world, st, st->focused);
    }

    st->edit_list = st->edit_dirty;
    st->edit_dirty = list;
    ecs_vec_clear(&st->edit_dirty);
    for (i = 0; i < ecs_vec_count(&st->edit_list); i ++) {
        if (box_ui_edit_begin(world, ecs_vec_get_t(&st->edit_list, ecs_entity_t, i)[0], &ed) &&
            ed.s->dirty)
        {
            box_ui_edit_sync(world, st, &ed);
        }
    }
}

bool box_ui_select(
    ecs_world_t *world,
    ecs_entity_t entity,
    int32_t anchor,
    int32_t caret)
{
    box_ui_state_t *st = box_ui_state(world);
    box_ui_edit_t ed;
    bool result = false;
    if (!st || !box_ui_edit_begin(world, entity, &ed)) {
        goto done;
    }

    ed.status.anchor = box_utf8_floor(ed.value, ed.length, anchor < 0 ? 0 : anchor);
    ed.status.caret = box_utf8_floor(ed.value, ed.length, caret < 0 ? 0 : caret);
    ed.s->reveal = true;
    ecs_set_ptr(world, entity, TextEditStatus, &ed.status);
    box_ui_edit_mark(world, st, entity);
    result = true;
done:
    return result;
}

/** Select a range of the value of a TextEdit: ui.select(entity, anchor, caret).
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The entity, the byte offset of the anchor and of the caret
 * @param result Receives whether the entity has a TextEdit
 */
static void box_ui_select_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ctx->world);
    (void)argc;
    *(bool*)result->ptr = box_ui_select(world, *(ecs_entity_t*)argv[0].ptr,
        *(int32_t*)argv[1].ptr, *(int32_t*)argv[2].ptr);
}

void box_ui_text_edit_import(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t ui)
{
    ecs_entity_t *font = ecs_os_malloc_t(ecs_entity_t);
    *font = ecs_lookup(world, "box.text.DefaultFont");
    box_owned_hooks(world, TextEdit,
        BOX_OWNED_STR(TextEdit, value), BOX_OWNED_STR(TextEdit, placeholder));
    ecs_set_hooks(world, TextEdit, {
        .ctor = box_ui_text_edit_ctor,
        .ctx = font,
        .ctx_free = box_ui_text_edit_ctor_free
    });
    ecs_set_hooks(world, TextEditStatus, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, TextEditState);
    ecs_set_hooks(world, TextEditState, {
        .ctor = flecs_default_ctor,
        .dtor = box_ui_text_edit_state_dtor,
        .move = box_ui_text_edit_state_move,
        .copy = box_ui_text_edit_state_copy
    });
    ECS_TAG_DEFINE(world, TextEditPart);
    ecs_add_pair(world, ecs_id(TextEdit), EcsWith, Focusable);
    ecs_add_pair(world, ecs_id(TextEdit), EcsWith, KeyCapture);
    ecs_add_pair(world, ecs_id(TextEdit), EcsWith, ecs_id(TextEditStatus));
    ecs_function(world, {
        .name = "select",
        .parent = ui,
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { "entity", ecs_id(ecs_entity_t) },
            { "anchor", ecs_id(ecs_i32_t) },
            { "caret", ecs_id(ecs_i32_t) }
        },
        .callback = box_ui_select_fn
    });

    st->edits = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "TextEdits" }),
        .terms = {{ .id = ecs_id(TextEdit), .inout = EcsInOutNone }},
        .cache_kind = EcsQueryCacheAuto
    });
    ecs_vec_init_t(NULL, &st->edit_list, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &st->edit_dirty, ecs_entity_t, 0);
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditSet" }),
        .query.terms = {{ .id = ecs_id(TextEdit) }},
        .events = { EcsOnAdd, EcsOnSet },
        .callback = box_ui_text_edit_on_set,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditSpans" }),
        .query.terms = {
            { .id = ecs_id(TextSpans) },
            { .id = ecs_id(TextEditState), .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_ui_text_edit_on_spans,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditSyntax" }),
        .query.terms = {
            { .id = ecs_id(TextSyntax) },
            { .id = ecs_id(TextEditState), .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_ui_text_edit_on_spans,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditBounds" }),
        .query.terms = {
            { .id = ecs_id(LayoutBounds) },
            { .id = TextEditPart, .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = box_ui_text_edit_on_part,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditGlyphs" }),
        .query.terms = {
            { .id = ecs_id(TextGlyphs) },
            { .id = TextEditPart, .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = box_ui_text_edit_on_part,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditTheme" }),
        .query.terms = {{ .id = ecs_id(UiTheme) }},
        .events = { EcsOnSet },
        .callback = box_ui_text_edit_on_theme,
        .ctx = st
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "TextEditRemove" }),
        .query.terms = {{ .id = ecs_id(TextEdit) }},
        .events = { EcsOnRemove },
        .callback = box_ui_text_edit_on_remove
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "TextEditUpdate" }),
        .phase = EcsPostUpdate,
        .run = BoxUiTextEditUpdate,
        .ctx = st,
        .immediate = true
    });
}
