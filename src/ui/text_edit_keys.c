/**
 * @file ui/text_edit_keys.c
 * @brief The keys and the typed text of a TextEdit: caret moves, erasing, clipboard, undo, and
 * the line, indentation and bracket handling of a multiline TextEdit.
 */

#include "text_edit.h"
#include <math.h>
#include <string.h>

/** Find the caret a line move goes to: the caret in a line above or below at the x where the
 * vertical moves started, or the start or the end of the value past the first or the last line.
 *
 * @param world The world
 * @param ed The edit
 * @param lines Lines to move, negative to go up
 * @return Byte offset of the caret in the value
 */
static int32_t box_ui_edit_vertical(
    ecs_world_t *world,
    box_ui_edit_t *ed,
    int32_t lines)
{
    int32_t line, column, total = box_ui_edit_lines(
        ed->value, ed->length, ed->status.caret, &line, &column);
    int32_t result = lines < 0 ? 0 : ed->length;
    TextCaret c;
    if (line + lines >= 0 && line + lines < total &&
        box_text_caret(world, ed->s->text, box_ui_edit_shown(ed, ed->status.caret), &c))
    {
        float goal = ed->s->goal ? ed->s->goal_x : c.x;
        float y = c.y + c.height * 0.5f - (float)lines * c.height;
        result = box_ui_edit_unshown(ed, box_text_hit(world, ed->s->text, goal, y));
        ed->s->goal_x = goal;
    }

    return result;
}

/** Get the lines a page move goes: those in view, less one.
 *
 * @param world The world
 * @param ed The edit
 * @return Number of lines, at least one
 */
static int32_t box_ui_edit_page(
    const ecs_world_t *world,
    const box_ui_edit_t *ed)
{
    const LayoutBounds *lb = ecs_get(world, ed->s->content, LayoutBounds);
    float h = ed->status.line_height;
    int32_t result = 1;
    if (lb && h > 0) {
        result = (int32_t)floorf(lb->height / h) - 1;
        result = result > 1 ? result : 1;
    }

    return result;
}

void box_ui_edit_erase(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t to,
    int32_t kind)
{
    int32_t a = ed->status.caret, b = ed->status.anchor;
    if (a == b) {
        b = to;
    } else {
        kind = BOX_UI_EDIT_STEP_OTHER;
    }

    if (a != b && !ed->te->read_only) {
        int32_t from = a < b ? a : b;
        box_ui_edit_change(world, st, ed, from, a < b ? b : a, "", 0, from, kind);
    }
}

/** Find where Backspace erases to in the indentation of a multiline edit with tab stops: back
 * to the previous tab stop while only spaces are before the caret on its line, else one
 * character back.
 *
 * @param ed The edit
 * @return Byte offset the erase goes back to
 */
static int32_t box_ui_edit_back(
    const box_ui_edit_t *ed)
{
    int32_t caret = ed->status.caret, tab = ed->te->multiline ? ed->te->tab_size : 0;
    int32_t start = box_ui_edit_line_start(ed->value, caret), i;
    int32_t result = box_utf8_prev_at(ed->value, ed->length, caret);
    for (i = start; i < caret && ed->value[i] == ' '; i ++) { }
    if (tab > 0 && caret > start && i == caret) {
        int32_t col = caret - start;
        result = caret - (col % tab ? col % tab : tab);
    }

    return result;
}

/** Start a new line at the caret of a multiline edit with the indentation of the line of the
 * caret, one tab stop more after an opening bracket, and with the closing bracket that follows
 * it moved to a line of its own.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 */
static void box_ui_edit_newline(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed)
{
    int32_t a = ed->status.caret, b = ed->status.anchor, tab = ed->te->tab_size;
    int32_t from = a < b ? a : b, to = a < b ? b : a, i, caret;
    int32_t start = box_ui_edit_line_start(ed->value, from);
    int32_t indent = box_ui_edit_indent_end(ed->value, ed->length, start);
    int32_t end = box_ui_edit_line_end(ed->value, ed->length, to);
    char prev = 0, next = 0;
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    char *text;
    indent = indent < from ? indent : from;
    for (i = from; i > start && (ed->value[i - 1] == ' ' || ed->value[i - 1] == '\t'); i --) { }
    prev = i > start ? ed->value[i - 1] : 0;
    for (i = to; i < end && (ed->value[i] == ' ' || ed->value[i] == '\t'); i ++) { }
    next = i < end ? ed->value[i] : 0;
    bool open = tab > 0 && (prev == '{' || prev == '(' || prev == '[');
    bool close = open && ((prev == '{' && next == '}') || (prev == '(' && next == ')') ||
        (prev == '[' && next == ']'));
    ecs_strbuf_appendch(&buf, '\n');
    ecs_strbuf_appendstrn(&buf, &ed->value[start], indent - start);
    for (i = 0; open && i < tab; i ++) {
        ecs_strbuf_appendch(&buf, ' ');
    }

    caret = from + ecs_strbuf_written(&buf);
    if (close) {
        ecs_strbuf_appendch(&buf, '\n');
        ecs_strbuf_appendstrn(&buf, &ed->value[start], indent - start);
    }

    int32_t size = ecs_strbuf_written(&buf);
    text = ecs_strbuf_get(&buf);
    box_ui_edit_change(world, st, ed, from, to, text, size, caret, BOX_UI_EDIT_STEP_OTHER);
    ecs_os_free(text);
}

/** Insert spaces up to the next tab stop at the caret of a multiline edit, replacing the
 * selection.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 */
static void box_ui_edit_indent(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed)
{
    int32_t a = ed->status.caret, b = ed->status.anchor, tab = ed->te->tab_size;
    int32_t from = a < b ? a : b, to = a < b ? b : a, i;
    int32_t start = box_ui_edit_line_start(ed->value, from);
    int32_t col = box_utf8_count(ed->value, ed->length, start, from), n = tab - col % tab;
    char spaces[64];
    n = n < (int32_t)sizeof(spaces) ? n : (int32_t)sizeof(spaces) - 1;
    for (i = 0; i < n; i ++) {
        spaces[i] = ' ';
    }

    box_ui_edit_change(world, st, ed, from, to, spaces, n, from + n, BOX_UI_EDIT_STEP_OTHER);
}

/** Find where a byte offset of a line goes when the line is indented or outdented: it keeps
 * its character, a place in the removed indentation goes to its end, and the start of the line
 * stays at the start.
 *
 * @param at The byte offset in the line
 * @param line Byte offset of the start of the line
 * @param kept Byte offset of the first character of the line that is kept
 * @param out Byte offset the line starts at after the change
 * @param added Bytes added in front of the line
 * @return The byte offset after the change
 */
static int32_t box_ui_edit_shifted(
    int32_t at,
    int32_t line,
    int32_t kept,
    int32_t out,
    int32_t added)
{
    int32_t result = out;
    if (at > line) {
        result = out + added + (at > kept ? at - kept : 0);
    }

    return result;
}

/** Indent or outdent the lines of the selection of a multiline edit by a tab stop, keeping the
 * selection on the same characters. Empty lines stay empty.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param outdent Whether to outdent
 */
static void box_ui_edit_shift(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    bool outdent)
{
    int32_t ends[2] = { ed->status.caret, ed->status.anchor }, tab = ed->te->tab_size;
    int32_t from = ends[0] < ends[1] ? ends[0] : ends[1], to = ends[0] ^ ends[1] ^ from;
    int32_t last = to > from && ed->value[to - 1] == '\n' ? to - 1 : to;
    int32_t start = box_ui_edit_line_start(ed->value, from), line = start, i, j, k;
    int32_t end = box_ui_edit_line_end(ed->value, ed->length, last), after[2];
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    after[0] = ends[0];
    after[1] = ends[1];
    while (line <= end) {
        int32_t stop = box_ui_edit_line_end(ed->value, ed->length, line);
        int32_t out = start + ecs_strbuf_written(&buf), added = 0, kept = line;
        if (outdent) {
            for (kept = line; kept < stop && kept < line + tab && ed->value[kept] == ' ';
                kept ++) { }
        } else if (stop > line) {
            added = tab;
        }

        for (j = 0; j < added; j ++) {
            ecs_strbuf_appendch(&buf, ' ');
        }

        ecs_strbuf_appendstrn(&buf, &ed->value[kept], stop - kept);
        for (k = 0; k < 2; k ++) {
            if (ends[k] >= line && ends[k] <= stop) {
                after[k] = box_ui_edit_shifted(ends[k], line, kept, out, added);
            }
        }

        if (stop < end) {
            ecs_strbuf_appendch(&buf, '\n');
        }

        line = stop + 1;
    }

    int32_t size = ecs_strbuf_written(&buf);
    char *text = ecs_strbuf_get(&buf);
    for (i = 0; i < 2; i ++) {
        after[i] = ends[i] > end ? ends[i] + size - (end - start) : after[i];
    }

    if (size != end - start || memcmp(text ? text : "", &ed->value[start], (size_t)size)) {
        box_ui_edit_record(world, ed, start, end, text, size, after, BOX_UI_EDIT_STEP_OTHER);
        box_ui_edit_write(world, st, ed, start, end, text, size, after);
    }

    ecs_os_free(text);
}

/** Type a closing brace at the caret of a multiline edit with tab stops, outdenting it by one
 * tab stop when only spaces are before the caret on its line.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param text The typed text
 * @param size Bytes of text
 * @return Whether the brace was typed
 */
static bool box_ui_edit_close(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    const char *text,
    int32_t size)
{
    int32_t caret = ed->status.caret, tab = ed->te->tab_size, i, col, n;
    int32_t start = box_ui_edit_line_start(ed->value, caret);
    bool result = false;
    if (!ed->te->multiline || tab <= 0 || size != 1 || (text[0] != '}' && text[0] != ']' &&
        text[0] != ')') || caret != ed->status.anchor)
    {
        goto done;
    }

    for (i = start; i < caret && ed->value[i] == ' '; i ++) { }
    col = caret - start;
    if (i != caret || !col) {
        goto done;
    }

    n = col % tab ? col % tab : tab;
    box_ui_edit_change(world, st, ed, caret - n, caret, text, 1, caret - n + 1,
        BOX_UI_EDIT_STEP_OTHER);
    result = true;
done:
    return result;
}

/** Insert typed or pasted text at the caret, replacing the selection. Control characters are
 * dropped; newlines (CR LF as one) stay in a multiline edit, tabs become the spaces of a tab
 * stop there; else both become spaces.
 *
 * max_length cuts the text at a character boundary. Nothing happens when no character is left.
 *
 * @param world The world
 * @param st The module state
 * @param e The entity
 * @param text UTF-8 text
 * @param typed Whether the text was typed, which merges into the last undo step
 */
static void box_ui_edit_insert(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const char *text,
    bool typed)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    box_ui_edit_t ed;
    int32_t from, to, room = -1, size = 0, i, tab;
    char utf8[4], *insert = NULL;
    bool multi;
    if (!text[0] || !box_ui_edit_begin(world, e, &ed) || ed.te->read_only) {
        goto done;
    }

    multi = ed.te->multiline;
    tab = multi && ed.te->tab_size > 0 ? ed.te->tab_size : 1;
    from = ed.status.caret < ed.status.anchor ? ed.status.caret : ed.status.anchor;
    to = ed.status.caret < ed.status.anchor ? ed.status.anchor : ed.status.caret;
    if (ed.te->max_length > 0) {
        room = ed.te->max_length - box_utf8_count(ed.value, ed.length, 0, ed.length) +
            box_utf8_count(ed.value, ed.length, from, to);
        room = room > 0 ? room : 0;
    }

    while (text[0] && room != 0) {
        int32_t code = box_utf8_next(&text);
        if (code == '\r' && text[0] == '\n') {
            text ++;
        }

        if (code == '\t') {
            for (i = 0; i < tab && room != 0; i ++) {
                ecs_strbuf_appendch(&buf, ' ');
                room = room > 0 ? room - 1 : room;
            }

            continue;
        }

        if (code == '\n' || code == '\r') {
            code = multi ? '\n' : ' ';
        } else if (code < 0x20 || (code >= 0x7F && code <= 0x9F)) {
            continue;
        }

        ecs_strbuf_appendstrn(&buf, utf8, box_utf8_encode(code, utf8));
        room = room > 0 ? room - 1 : room;
    }

    size = ecs_strbuf_written(&buf);
    insert = ecs_strbuf_get(&buf);
    if (size && !(typed && box_ui_edit_close(world, st, &ed, insert, size))) {
        box_ui_edit_change(world, st, &ed, from, to, insert, size, from + size,
            typed ? BOX_UI_EDIT_STEP_TYPE : BOX_UI_EDIT_STEP_OTHER);
    }

    box_ui_edit_end(world, st, &ed);
done:
    ecs_os_free(insert);
}

void box_ui_text_edit_input(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    ecs_entity_t e = st->focused;
    if (e && ecs_vec_count(&st->text) && ecs_has(world, e, TextEdit)) {
        box_ui_edit_insert(world, st, e, ecs_vec_first_t(&st->text, char), true);
    }

    if (e && ecs_vec_count(&st->paste) && st->focused == e && ecs_is_alive(world, e) &&
        ecs_has(world, e, TextEdit))
    {
        box_ui_edit_insert(world, st, e, ecs_vec_first_t(&st->paste, char), false);
    }
}

bool box_ui_text_edit_tabs(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TextEdit *te = e && ecs_is_alive(world, e) ? ecs_get(world, e, TextEdit) : NULL;

    return te && te->multiline && te->tab_size > 0 && !te->read_only;
}

/** Put the selection of an edit on the clipboard, unless it is a password.
 *
 * @param world The world
 * @param ed The edit
 * @return Whether text was copied
 */
static bool box_ui_edit_copy(
    ecs_world_t *world,
    const box_ui_edit_t *ed)
{
    int32_t a = ed->status.caret, b = ed->status.anchor;
    int32_t from = a < b ? a : b, to = a < b ? b : a;
    bool result = from != to && !ed->te->password;
    if (result) {
        char *text = flecs_asprintf("%.*s", to - from, &ed->value[from]);
        box_input_clipboard_set(world, text);
        ecs_os_free(text);
    }

    return result;
}

/** Find the caret Home moves to in a multiline edit: the first character of the line that is
 * no space, or the start of the line when the caret is there already.
 *
 * @param ed The edit
 * @return Byte offset of the caret
 */
static int32_t box_ui_edit_home(
    const box_ui_edit_t *ed)
{
    int32_t caret = ed->status.caret, start = box_ui_edit_line_start(ed->value, caret);
    int32_t indent = box_ui_edit_indent_end(ed->value, ed->length, start);

    return caret == indent ? start : indent;
}

/** Take a key that moves the caret or selects: Left and Right by character or word, Home and
 * End, Up and Down, PageUp and PageDown, and select all.
 *
 * @param world The world
 * @param ed The edit
 * @param evt The key event
 * @param mac Whether shortcuts follow macOS, see Input.mac
 * @return Whether the key moved the caret
 */
static bool box_ui_edit_key_move(
    ecs_world_t *world,
    box_ui_edit_t *ed,
    const box_ui_key_t *evt,
    bool mac)
{
    bool word = mac ? evt->alt : evt->ctrl;
    bool cmd = mac ? evt->meta : evt->ctrl;
    bool line = mac && evt->meta, multi = ed->te->multiline, result = true;
    bool selected = ed->status.caret != ed->status.anchor, vertical = false;
    int32_t caret = ed->status.caret, a = ed->status.anchor;
    int32_t from = caret < a ? caret : a, to = caret < a ? a : caret;
    int32_t start = multi ? box_ui_edit_line_start(ed->value, caret) : 0;
    int32_t end = multi ? box_ui_edit_line_end(ed->value, ed->length, caret) : ed->length;
    switch (evt->key) {
    case KeyLeft:
        caret = line ? start : word ? box_ui_edit_word_move(ed, caret, false) :
            selected && !evt->shift ? from : box_utf8_prev_at(ed->value, ed->length, caret);
        break;
    case KeyRight:
        caret = line ? end : word ? box_ui_edit_word_move(ed, caret, true) :
            selected && !evt->shift ? to : box_utf8_next_at(ed->value, ed->length, caret);
        break;
    case KeyHome:
        caret = !multi || (cmd && !mac) ? 0 : box_ui_edit_home(ed);
        break;
    case KeyEnd:
        caret = !multi || (cmd && !mac) ? ed->length : end;
        break;
    case KeyUp:
        vertical = multi && !line;
        caret = vertical ? box_ui_edit_vertical(world, ed, -1) : 0;
        break;
    case KeyDown:
        vertical = multi && !line;
        caret = vertical ? box_ui_edit_vertical(world, ed, 1) : ed->length;
        break;
    case KeyPageUp:
    case KeyPageDown:
        result = vertical = multi;
        caret = multi ? box_ui_edit_vertical(world, ed, (evt->key == KeyPageUp ? -1 : 1) *
            box_ui_edit_page(world, ed)) : caret;
        break;
    case KeyA:
        result = cmd;
        if (cmd) {
            box_ui_edit_move(world, ed, ed->length, false);
            ed->status.anchor = 0;
        }

        break;
    default:
        result = false;
        break;
    }

    if (result && evt->key != KeyA) {
        float goal = ed->s->goal_x;
        box_ui_edit_move(world, ed, caret, evt->shift);
        ed->s->goal = vertical;
        ed->s->goal_x = goal;
    }

    return result;
}

/** Take a key that changes the value, copies, submits or blurs: Backspace and Delete, copy,
 * cut, undo and redo, Escape, Enter and, in a multiline edit with tab stops, Tab.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param evt The key event
 * @param mac Whether shortcuts follow macOS, see Input.mac
 */
static void box_ui_edit_key_change(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    const box_ui_key_t *evt,
    bool mac)
{
    UiChangeEvent submit = { .widget = ed->e };
    bool word = mac ? evt->alt : evt->ctrl;
    bool cmd = mac ? evt->meta : evt->ctrl, ro = ed->te->read_only;
    bool multi = ed->te->multiline;
    int32_t caret = ed->status.caret, a = ed->status.anchor;
    bool lines = multi && memchr(&ed->value[caret < a ? caret : a], '\n',
        (size_t)(caret < a ? a - caret : caret - a)) != NULL;
    switch (evt->key) {
    case KeyBackspace:
        box_ui_edit_erase(world, st, ed, word ? box_ui_edit_word_move(ed, caret, false) :
            box_ui_edit_back(ed), BOX_UI_EDIT_STEP_ERASE);
        break;
    case KeyDelete:
        box_ui_edit_erase(world, st, ed, word ? box_ui_edit_word_move(ed, caret, true) :
            box_utf8_next_at(ed->value, ed->length, caret), BOX_UI_EDIT_STEP_DELETE);
        break;
    case KeyC:
        if (cmd) {
            box_ui_edit_copy(world, ed);
        }

        break;
    case KeyX:
        if (cmd && !ro && box_ui_edit_copy(world, ed)) {
            box_ui_edit_erase(world, st, ed, caret, BOX_UI_EDIT_STEP_OTHER);
        }

        break;
    case KeyZ:
        if (cmd) {
            box_ui_edit_undo(world, st, ed, evt->shift);
        }

        break;
    case KeyY:
        if (cmd && !mac) {
            box_ui_edit_undo(world, st, ed, true);
        }

        break;
    case KeyEscape:
        st->edit_press = 0;
        box_ui_focus_set(world, st, 0, false);
        break;
    case KeyEnter:
    case KeyKpEnter:
        if (multi && !cmd) {
            if (!ro) {
                box_ui_edit_newline(world, st, ed);
            }
        } else if (!evt->repeat) {
            box_ui_deliver(world, st, BoxUiWaitSubmit, ed->e, ecs_id(UiChangeEvent), &submit);
        }

        break;
    case KeyTab:
        if (box_ui_text_edit_tabs(world, ed->e) && (evt->shift || lines)) {
            box_ui_edit_shift(world, st, ed, evt->shift);
        } else if (box_ui_text_edit_tabs(world, ed->e)) {
            box_ui_edit_indent(world, st, ed);
        }

        break;
    default:
        break;
    }
}

void box_ui_text_edit_key(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const box_ui_key_t *evt)
{
    const Input *in = ecs_singleton_get(world, Input);
    bool mac = in && in->mac;
    box_ui_edit_t ed;
    if (!evt->down || !box_ui_edit_begin(world, e, &ed)) {
        goto done;
    }

    if (!box_ui_edit_key_move(world, &ed, evt, mac)) {
        box_ui_edit_key_change(world, st, &ed, evt, mac);
    }

    box_ui_edit_end(world, st, &ed);
done:
    return;
}
