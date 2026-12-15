/**
 * @file ui/text_edit_history.c
 * @brief The undo history of a TextEdit: the changes of its value as steps that undo reverts
 * and redo applies again, typed and erased runs merged into one step.
 */

#include "text_edit.h"
#include <string.h>

void box_ui_edit_steps_clear(
    ecs_vec_t *steps)
{
    box_ui_edit_step_t *s = ecs_vec_first_t(steps, box_ui_edit_step_t);
    int32_t i, count = ecs_vec_count(steps);
    for (i = 0; i < count; i ++) {
        ecs_os_free(s[i].removed);
        ecs_os_free(s[i].inserted);
    }

    ecs_vec_clear(steps);
}

void box_ui_edit_history_free(
    box_ui_edit_history_t *h)
{
    if (h) {
        box_ui_edit_steps_clear(&h->undo);
        box_ui_edit_steps_clear(&h->redo);
        ecs_vec_fini_t(NULL, &h->undo, box_ui_edit_step_t);
        ecs_vec_fini_t(NULL, &h->redo, box_ui_edit_step_t);
        ecs_os_free(h);
    }
}

uint64_t box_ui_edit_hash(
    const char *value,
    int32_t length)
{
    uint64_t result = 14695981039346656037ull;
    int32_t i;
    for (i = 0; i < length; i ++) {
        result = (result ^ (uint8_t)value[i]) * 1099511628211ull;
    }

    return result;
}

/** Copy bytes into a new string.
 *
 * @param text The bytes
 * @param size Number of bytes
 * @return The string, NULL when size is 0
 */
static char* box_ui_edit_dup(
    const char *text,
    int32_t size)
{
    char *result = NULL;
    if (size > 0) {
        result = ecs_os_malloc(size + 1);
        memcpy(result, text, (size_t)size);
        result[size] = '\0';
    }

    return result;
}

/** Check whether a change merges into the last undo step: typed text right after the text the
 * step typed that starts no new word, or an erase right before (Backspace) or at (Delete) the
 * text the step erased, of the same kind and soon after it.
 *
 * @param last The last undo step, NULL for none
 * @param kind Kind of the change
 * @param from First byte the change replaces
 * @param to Byte after the bytes it replaces
 * @param text The text it inserts
 * @param size Bytes of text
 * @param now Frame clock seconds
 * @return Whether it merges
 */
static bool box_ui_edit_merges(
    const box_ui_edit_step_t *last,
    int32_t kind,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    double now)
{
    bool result = last && !last->sealed && kind != BOX_UI_EDIT_STEP_OTHER &&
        last->kind == kind && now - last->time <= BOX_UI_EDIT_MERGE_TIME;
    if (result && kind == BOX_UI_EDIT_STEP_TYPE) {
        const char *p = text, *q = last->inserted ? &last->inserted[box_utf8_prev_at(
            last->inserted, last->inserted_size, last->inserted_size)] : "";
        int32_t code = box_utf8_next(&p), prev = q[0] ? box_utf8_next(&q) : 0;
        result = from == to && from == last->at + last->inserted_size && size > 0 &&
            !memchr(text, '\n', (size_t)size) &&
            !(box_ui_edit_kind(code) == BOX_UI_EDIT_SPACE &&
                box_ui_edit_kind(prev) != BOX_UI_EDIT_SPACE);
    } else if (result && kind == BOX_UI_EDIT_STEP_ERASE) {
        result = !size && to == last->at && !last->inserted_size;
    } else if (result && kind == BOX_UI_EDIT_STEP_DELETE) {
        result = !size && from == last->at && !last->inserted_size;
    }

    return result;
}

/** Merge a change into the last undo step.
 *
 * @param ed The edit, before the change
 * @param last The last undo step
 * @param from First byte the change replaces
 * @param to Byte after the bytes it replaces
 * @param text The text it inserts
 * @param size Bytes of text
 */
static void box_ui_edit_merge(
    const box_ui_edit_t *ed,
    box_ui_edit_step_t *last,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size)
{
    int32_t n = to - from;
    char *buf;
    if (last->kind == BOX_UI_EDIT_STEP_TYPE) {
        buf = ecs_os_malloc(last->inserted_size + size + 1);
        memcpy(buf, last->inserted, (size_t)last->inserted_size);
        memcpy(&buf[last->inserted_size], text, (size_t)size);
        last->inserted_size += size;
        buf[last->inserted_size] = '\0';
        ecs_os_free(last->inserted);
        last->inserted = buf;
    } else {
        bool erase = last->kind == BOX_UI_EDIT_STEP_ERASE;
        buf = ecs_os_malloc(last->removed_size + n + 1);
        memcpy(erase ? buf : &buf[last->removed_size], &ed->value[from], (size_t)n);
        if (last->removed_size) {
            memcpy(erase ? &buf[n] : buf, last->removed, (size_t)last->removed_size);
        }

        last->removed_size += n;
        buf[last->removed_size] = '\0';
        ecs_os_free(last->removed);
        last->removed = buf;
        last->at = erase ? from : last->at;
    }
}

void box_ui_edit_record(
    const ecs_world_t *world,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    const int32_t *after,
    int32_t kind)
{
    double now = box_ui_edit_now(world);
    box_ui_edit_history_t *h = ed->s->history;
    box_ui_edit_step_t *last;
    if (!h) {
        h = ed->s->history = ecs_os_calloc_t(box_ui_edit_history_t);
        ecs_vec_init_t(NULL, &h->undo, box_ui_edit_step_t, 0);
        ecs_vec_init_t(NULL, &h->redo, box_ui_edit_step_t, 0);
    }

    box_ui_edit_steps_clear(&h->redo);
    last = ecs_vec_count(&h->undo) ? ecs_vec_last_t(&h->undo, box_ui_edit_step_t) : NULL;
    if (box_ui_edit_merges(last, kind, from, to, text, size, now)) {
        box_ui_edit_merge(ed, last, from, to, text, size);
    } else {
        if (ecs_vec_count(&h->undo) >= BOX_UI_EDIT_UNDO_MAX) {
            box_ui_edit_step_t *first = ecs_vec_first_t(&h->undo, box_ui_edit_step_t);
            ecs_os_free(first->removed);
            ecs_os_free(first->inserted);
            ecs_vec_remove_ordered_t(&h->undo, box_ui_edit_step_t, 0);
        }

        last = ecs_vec_append_t(NULL, &h->undo, box_ui_edit_step_t);
        *last = (box_ui_edit_step_t){
            .at = from,
            .removed = box_ui_edit_dup(&ed->value[from], to - from),
            .removed_size = to - from,
            .inserted = box_ui_edit_dup(text, size),
            .inserted_size = size,
            .before = { ed->status.caret, ed->status.anchor },
            .kind = kind
        };
    }

    last->after[0] = after[0];
    last->after[1] = after[1];
    last->time = now;
}

void box_ui_edit_write(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    const int32_t *after)
{
    int32_t length = ed->length - (to - from) + size;
    int32_t caret = after[0], anchor = after[1];
    char *value = ecs_os_malloc(length + 1);
    UiChangeEvent evt = { .widget = ed->e };
    TextEdit *te;
    memcpy(value, ed->value, (size_t)from);
    if (size) {
        memcpy(&value[from], text, (size_t)size);
    }

    memcpy(&value[from + size], &ed->value[to], (size_t)(ed->length - to));
    value[length] = '\0';
    if (ed->s->history) {
        ed->s->history->hash = box_ui_edit_hash(value, length);
    }

    te = ecs_ensure(world, ed->e, TextEdit);
    ecs_os_free(te->value);
    te->value = value;
    ecs_modified(world, ed->e, TextEdit);
    if (box_ui_edit_begin(world, ed->e, ed)) {
        ed->status.caret = caret;
        ed->status.anchor = anchor;
        ed->s->blink = box_ui_edit_now(world);
        ed->s->reveal = true;
        ed->s->goal = false;
    }

    box_ui_deliver(world, st, BoxUiWaitChange, evt.widget, ecs_id(UiChangeEvent), &evt);
}

void box_ui_edit_change(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    int32_t caret,
    int32_t kind)
{
    int32_t after[2] = { caret, caret };
    box_ui_edit_record(world, ed, from, to, text, size, after, kind);
    box_ui_edit_write(world, st, ed, from, to, text, size, after);
}

void box_ui_edit_undo(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    bool redo)
{
    box_ui_edit_history_t *h = ed->s->history;
    ecs_vec_t *src = h ? (redo ? &h->redo : &h->undo) : NULL;
    ecs_vec_t *dst = h ? (redo ? &h->undo : &h->redo) : NULL;
    box_ui_edit_step_t step;
    if (!src || ed->te->read_only || !ecs_vec_count(src)) {
        goto done;
    }

    step = *ecs_vec_last_t(src, box_ui_edit_step_t);
    ecs_vec_remove_last(src);
    step.sealed = true;
    *ecs_vec_append_t(NULL, dst, box_ui_edit_step_t) = step;
    if (step.at + (redo ? step.removed_size : step.inserted_size) > ed->length) {
        box_ui_edit_steps_clear(&h->undo);
        box_ui_edit_steps_clear(&h->redo);
    } else if (redo) {
        box_ui_edit_write(world, st, ed, step.at, step.at + step.removed_size, step.inserted,
            step.inserted_size, step.after);
    } else {
        box_ui_edit_write(world, st, ed, step.at, step.at + step.inserted_size, step.removed,
            step.removed_size, step.before);
    }

done:
    return;
}
