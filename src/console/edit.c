/**
 * @file console/edit.c
 * @brief The input line, its history and the scrollback, and running a line in the session.
 */

#include "console.h"
#include <string.h>

/** Stop walking the history, so the next Up filters on the line as it is then.
 *
 * @param con The console state
 */
static void box_console_history_leave(
    box_console_t *con)
{
    con->history_at = ecs_vec_count(&con->history);
    ecs_os_free(con->draft);
    con->draft = NULL;
}

/** Insert bytes at the cursor and move the cursor after them.
 *
 * @param con The console state
 * @param text The bytes
 * @param size Number of bytes
 */
static void box_console_insert(
    box_console_t *con,
    const char *text,
    int32_t size)
{
    if (size <= 0) {
        goto done;
    }

    con->line = ecs_os_realloc(con->line, con->length + size + 1);
    memmove(&con->line[con->cursor + size], &con->line[con->cursor],
        (size_t)(con->length - con->cursor + 1));
    memcpy(&con->line[con->cursor], text, (size_t)size);
    con->length += size;
    con->cursor += size;
    con->refresh = true;
    box_console_history_leave(con);
done:
    return;
}

/** Remove a range of bytes of the input line and put the cursor where it started.
 *
 * @param con The console state
 * @param from The first byte
 * @param to The byte after the range
 */
static void box_console_erase(
    box_console_t *con,
    int32_t from,
    int32_t to)
{
    if (to > from) {
        memmove(&con->line[from], &con->line[to], (size_t)(con->length - to + 1));
        con->length -= to - from;
        con->cursor = from;
        con->refresh = true;
        box_console_history_leave(con);
    }
}

/** Replace the input line and put the cursor at its end.
 *
 * @param con The console state
 * @param text The new line
 */
static void box_console_set_line(
    box_console_t *con,
    const char *text)
{
    ecs_os_free(con->line);
    con->line = ecs_os_strdup(text ? text : "");
    con->length = (int32_t)strlen(con->line);
    con->cursor = con->length;
    con->refresh = true;
}

void box_console_replace(
    box_console_t *con,
    int32_t from,
    int32_t to,
    const char *text)
{
    from = from < 0 ? 0 : (from > con->length ? con->length : from);
    to = to < from ? from : (to > con->length ? con->length : to);
    box_console_erase(con, from, to);
    con->cursor = from;
    box_console_insert(con, text, (int32_t)strlen(text));
    con->refresh = true;
}

void box_console_insert_text(
    box_console_t *con,
    const char *text,
    int32_t size)
{
    int32_t i, start = 0;
    for (i = 0; i <= size; i ++) {
        unsigned char ch = i < size ? (unsigned char)text[i] : 0;
        if ((ch < 0x20 || ch == 0x7f) && i > start) {
            box_console_insert(con, &text[start], i - start);
        }

        if (ch < 0x20 || ch == 0x7f) {
            start = i + 1;
        }
    }
}

/** Test whether a line of the history starts with the line typed before the walk.
 *
 * @param con The console state
 * @param at The line of the history
 * @return Whether the walk shows it
 */
static bool box_console_history_match(
    const box_console_t *con,
    int32_t at)
{
    const char *line = ecs_vec_get_t(&con->history, char*, at)[0];
    const char *filter = con->draft ? con->draft : "";

    return !strncmp(line, filter, strlen(filter));
}

/** Show an older line of the history that starts with the line typed before the first Up,
 * keeping that line as the draft.
 *
 * @param con The console state
 */
static void box_console_history_prev(
    box_console_t *con)
{
    int32_t at, count = ecs_vec_count(&con->history);
    if (con->history_at >= count) {
        ecs_os_free(con->draft);
        con->draft = ecs_os_strdup(con->line);
        con->history_at = count;
    }

    for (at = con->history_at - 1; at >= 0 && !box_console_history_match(con, at); at --) { }
    if (at >= 0) {
        con->history_at = at;
        box_console_set_line(con, ecs_vec_get_t(&con->history, char*, at)[0]);
    }

    if (con->history_at >= count) {
        box_console_history_leave(con);
    }
}

/** Show a newer line of the history that starts with the draft, or the draft after the newest
 * one.
 *
 * @param con The console state
 */
static void box_console_history_next(
    box_console_t *con)
{
    int32_t at, count = ecs_vec_count(&con->history);
    if (con->history_at >= count) {
        goto done;
    }

    for (at = con->history_at + 1; at < count && !box_console_history_match(con, at); at ++) { }
    if (at < count) {
        con->history_at = at;
        box_console_set_line(con, ecs_vec_get_t(&con->history, char*, at)[0]);
    } else {
        box_console_set_line(con, con->draft);
        box_console_history_leave(con);
    }

done:
    return;
}

const char* box_console_ghost(
    const box_console_t *con)
{
    const char *result = NULL;
    int32_t at = ecs_vec_count(&con->history) - 1;
    if (!con->length || con->cursor != con->length || con->history_at < at + 1) {
        goto done;
    }

    for (; at >= 0 && !result; at --) {
        const char *line = ecs_vec_get_t(&con->history, char*, at)[0];
        if ((int32_t)strlen(line) > con->length &&
            !strncmp(line, con->line, (size_t)con->length))
        {
            result = &line[con->length];
        }
    }

done:
    return result;
}

/** Add a line to the history unless it repeats the newest one, and leave the history walk.
 *
 * @param con The console state
 * @param line The line that ran
 */
static void box_console_history_add(
    box_console_t *con,
    const char *line)
{
    int32_t count = ecs_vec_count(&con->history);
    char **last = count ? ecs_vec_get_t(&con->history, char*, count - 1) : NULL;
    if (!last || strcmp(*last, line)) {
        if (count >= BOX_CONSOLE_HISTORY_MAX) {
            ecs_os_free(ecs_vec_first_t(&con->history, char*)[0]);
            ecs_vec_remove_ordered_t(&con->history, char*, 0);
        }

        ecs_vec_append_t(NULL, &con->history, char*)[0] = ecs_os_strdup(line);
    }

    box_console_history_leave(con);
}

/** Free the text and spans of a scrollback line.
 *
 * @param l The line
 */
static void box_console_line_fini(
    box_console_line_t *l)
{
    ecs_os_free(l->text);
    ecs_vec_fini_t(NULL, &l->spans, box_console_span_t);
}

/** Get the rows of the scrollback the console keeps.
 *
 * @param console The console settings, NULL for none
 * @return The rows, 0 when it keeps none
 */
static int32_t box_console_keep(
    const Console *console)
{
    return console && console->scrollback > 0 ? console->scrollback : 0;
}

/** Append console output to the scrollback, one line per newline, without a trailing empty
 * line. Only the newest lines the scrollback can keep are added, as every line takes a row.
 *
 * @param world The world
 * @param con The console state
 * @param out The output, with the newlines and spans of the text
 * @param text The text of the output
 * @param kind What the lines show
 * @param hang Byte the wrapped rows of the first line start under, -1 for its indentation
 */
static void box_console_append(
    ecs_world_t *world,
    box_console_t *con,
    const box_console_out_t *out,
    const char *text,
    box_console_kind_t kind,
    int32_t hang)
{
    const int32_t *starts = ecs_vec_first_t(&out->starts, int32_t);
    int32_t newlines = ecs_vec_count(&out->starts), len = (int32_t)strlen(text);
    int32_t count = newlines + 1, keep = box_console_keep(ecs_singleton_get(world, Console));
    int32_t i, first, from, end;
    box_console_line_t *lines;
    if (newlines && starts[newlines - 1] == len) {
        count --;
    }

    first = count > keep ? count - keep : 0;
    if (first == count) {
        goto done;
    }

    lines = ecs_vec_grow_t(NULL, &con->lines, box_console_line_t, count - first);
    for (i = first; i < count; i ++) {
        box_console_line_t *l = &lines[i - first];
        from = i ? starts[i - 1] : 0;
        end = i < newlines ? starts[i] - 1 : len;
        l->kind = kind;
        l->rows = 0;
        l->strip = false;
        l->hang = !i && hang >= 0 ? hang : (int32_t)strspn(&text[from], " \t");
        l->hang = l->hang < end - from ? l->hang : end - from;
        l->text = flecs_asprintf("%.*s", end - from, &text[from]);
        l->id = ++ con->serial;
        ecs_vec_init_t(NULL, &l->spans, box_console_span_t, 0);
    }

    con->total += count - first;
    con->unmeasured += count - first;

    for (i = 0; i < ecs_vec_count(&out->spans); i ++) {
        box_console_span_t span = *ecs_vec_get_t(&out->spans, box_console_span_t, i);
        int32_t line = 0, high = newlines;
        while (line < high) {
            int32_t mid = (line + high) / 2;
            if (starts[mid] <= span.start) {
                line = mid + 1;
            } else {
                high = mid;
            }
        }

        for (line = line > first ? line : first; line < count; line ++) {
            box_console_span_t s = span;
            from = line ? starts[line - 1] : 0;
            end = line < newlines ? starts[line] - 1 : len;
            if (from >= span.end) {
                break;
            }

            s.start = (s.start > from ? s.start : from) - from;
            s.end = (s.end < end ? s.end : end) - from;
            if (s.end > s.start) {
                *ecs_vec_append_t(NULL, &lines[line - first].spans, box_console_span_t) = s;
            }
        }
    }

done:
    return;
}

/** Append a line that ran or was abandoned to the scrollback after the prompt it was typed
 * at, which the line keeps with the colors of its scope and $.
 *
 * @param world The world
 * @param con The console state
 * @param prompt The prompt
 * @param prompt_spans The box_console_span_t of the prompt
 * @param line The command line
 * @param spans The box_console_span_t of the command line
 * @param suffix Text after the line, NULL for none
 */
static void box_console_echo(
    ecs_world_t *world,
    box_console_t *con,
    const char *prompt,
    const ecs_vec_t *prompt_spans,
    const char *line,
    const ecs_vec_t *spans,
    const char *suffix)
{
    int32_t i, shift = (int32_t)strlen(prompt);
    box_console_out_t out;
    char *text;
    box_console_out_init(&out);
    box_console_out_add(&out, BoxSpanNone, prompt, shift);
    box_console_out_add(&out, BoxSpanNone, line, -1);
    box_console_out_add(&out, BoxSpanNone, suffix ? suffix : "", -1);
    for (i = 0; i < ecs_vec_count(spans); i ++) {
        box_console_span_t *s = ecs_vec_append_t(NULL, &out.spans, box_console_span_t);
        *s = *ecs_vec_get_t(spans, box_console_span_t, i);
        s->start += shift;
        s->end += shift;
    }

    for (i = 0; i < ecs_vec_count(prompt_spans); i ++) {
        *ecs_vec_append_t(NULL, &out.spans, box_console_span_t) =
            *ecs_vec_get_t(prompt_spans, box_console_span_t, i);
    }

    text = box_console_out_text(&out);
    box_console_append(world, con, &out, text, BoxConsoleCommand, shift ? shift : -1);
    ecs_os_free(text);
    box_console_out_fini(&out);
}

/** Append the input line to the scrollback after the current prompt, with ^C after it, and
 * clear it without running it.
 *
 * @param world The world
 * @param con The console state
 */
static void box_console_interrupt(
    ecs_world_t *world,
    box_console_t *con)
{
    ecs_vec_t spans, prompt_spans;
    char *prompt;
    ecs_vec_init_t(NULL, &spans, box_console_span_t, 0);
    ecs_vec_init_t(NULL, &prompt_spans, box_console_span_t, 0);
    box_console_syntax(world, con, con->line, &spans, NULL);
    prompt = box_console_prompt(world, con, &prompt_spans);
    box_console_echo(world, con, prompt, &prompt_spans, con->line, &spans,
        BOX_CONSOLE_INTERRUPT);
    ecs_vec_fini_t(NULL, &spans, box_console_span_t);
    ecs_vec_fini_t(NULL, &prompt_spans, box_console_span_t);
    ecs_os_free(prompt);
    box_console_set_line(con, "");
    box_console_history_leave(con);
    box_console_trim(world, con);
    con->scroll = 0;
}

void box_console_greet(
    ecs_world_t *world,
    box_console_t *con)
{
    const char *hint = BOX_CONSOLE_HINT;
    const char *help = strstr(hint, " " BOX_CONSOLE_HINT_HELP " ") + 1;
    int32_t count = ecs_vec_count(&con->lines);
    box_console_line_t *l;
    if (con->greeted) {
        goto done;
    }

    con->greeted = true;
    ecs_vec_append_t(NULL, &con->lines, box_console_line_t);
    l = ecs_vec_first_t(&con->lines, box_console_line_t);
    memmove(&l[1], &l[0], (size_t)count * sizeof(box_console_line_t));
    l->text = ecs_os_strdup(hint);
    l->kind = BoxConsoleOutput;
    l->hang = 0;
    l->rows = 0;
    l->strip = false;
    l->id = 0;
    con->total ++;
    con->unmeasured ++;
    ecs_vec_init_t(NULL, &l->spans, box_console_span_t, 0);
    *ecs_vec_append_t(NULL, &l->spans, box_console_span_t) = (box_console_span_t){
        .start = (int32_t)(help - hint),
        .end = (int32_t)(help - hint) + (int32_t)strlen(BOX_CONSOLE_HINT_HELP),
        .kind = BoxSyntaxName };
    box_console_trim(world, con);
done:
    return;
}

void box_console_trim(
    ecs_world_t *world,
    box_console_t *con)
{
    const Console *console = ecs_singleton_get(world, Console);
    int32_t keep = box_console_keep(console);
    int32_t i, count = ecs_vec_count(&con->lines), drop = count, rows = 0;
    box_console_line_t *lines = ecs_vec_first_t(&con->lines, box_console_line_t);
    con->log = true;
    while (drop > 0) {
        int32_t line = console ? box_console_line_rows(world, con, console, &lines[drop - 1]) : 1;
        if (rows + line > keep) {
            break;
        }

        rows += line;
        drop --;
    }

    if (!drop) {
        goto done;
    }

    for (i = 0; i < drop; i ++) {
        con->unmeasured -= lines[i].rows ? 0 : 1;
        con->total -= lines[i].rows ? lines[i].rows : 1;
        box_console_line_fini(&lines[i]);
    }

    memmove(lines, &lines[drop], (size_t)(count - drop) * sizeof(box_console_line_t));
    ecs_vec_set_count_t(NULL, &con->lines, box_console_line_t, count - drop);
    con->scroll = con->scroll < rows ? con->scroll : rows;
done:
    return;
}

/** Get the session of the console, opening it when it does not exist.
 *
 * @param world The world
 * @param con The console state
 * @return The session entity, 0 when it could not be opened
 */
static ecs_entity_t box_console_session(
    ecs_world_t *world,
    box_console_t *con)
{
    if (!con->session || !ecs_is_alive(world, con->session)) {
        con->session = ecs_shell_session_init(world, &(ecs_shell_session_desc_t){
            .entity = ecs_entity(world, {
                .name = "session", .parent = box_console_scope(world, con) })
        });
    }

    return con->session;
}

/** A command the console runs itself, without passing the line to its session.
 *
 * @param world The world
 * @param con The console state
 * @param args Number of arguments after the command name
 * @param error Set to whether the command failed
 * @return The output, which the caller frees
 */
typedef char* (*box_console_command_cb)(
    ecs_world_t *world,
    box_console_t *con,
    int32_t args,
    bool *error);

/** A console command */
typedef struct box_console_command_t {
    const char *name;               /**< Command name */
    const char *brief;              /**< One line description */
    box_console_command_cb run;     /**< Runs after the line is in the scrollback */
} box_console_command_t;

/** The cls command: empty the scrollback, including the line of cls itself.
 *
 * @param world The world
 * @param con The console state
 * @param args Number of arguments, cls takes none
 * @param error Set to whether the command failed
 * @return Nothing, or the error for arguments
 */
static char* box_console_cls(
    ecs_world_t *world,
    box_console_t *con,
    int32_t args,
    bool *error)
{
    char *result = NULL;
    (void)world;
    if (args) {
        result = flecs_asprintf(BOX_COMMAND_ERROR "cls takes no arguments, got %d", args);
        error[0] = true;
    } else {
        box_console_clear(con);
        result = ecs_os_strdup("");
    }

    return result;
}

/** The commands only the console runs */
static const box_console_command_t box_console_commands[] = {
    { "cls", "Clear the scrollback of the console, Ctrl+L does the same", box_console_cls }
};

/** Number of console commands */
#define BOX_CONSOLE_COMMAND_COUNT \
    ((int32_t)(sizeof(box_console_commands) / sizeof(box_console_commands[0])))

/** Find the next whitespace separated word of a line.
 *
 * @param p The text after the previous word, moved after the word
 * @param len Receives the length of the word
 * @return The start of the word, NULL at the end of the line
 */
static const char* box_console_word(
    const char **p,
    int32_t *len)
{
    const char *result = *p + strspn(*p, " \t\n\r");
    *len = (int32_t)strcspn(result, " \t\n\r");
    *p = result + *len;

    return *len ? result : NULL;
}

/** Find the console command of a word.
 *
 * @param word The word
 * @param len Length of the word
 * @return The command, NULL when the word is not a console command
 */
static const box_console_command_t* box_console_command(
    const char *word,
    int32_t len)
{
    const box_console_command_t *result = NULL;
    int32_t i;
    for (i = 0; word && i < BOX_CONSOLE_COMMAND_COUNT && !result; i ++) {
        const char *name = box_console_commands[i].name;
        if ((int32_t)strlen(name) == len && !strncmp(word, name, (size_t)len)) {
            result = &box_console_commands[i];
        }
    }

    return result;
}

bool box_console_is_command(
    const char *word,
    int32_t len)
{
    return box_console_command(word, len) != NULL;
}

const char* box_console_command_at(
    int32_t index,
    const char **brief)
{
    const box_console_command_t *cmd = index >= 0 && index < BOX_CONSOLE_COMMAND_COUNT ?
        &box_console_commands[index] : NULL;
    if (brief) {
        brief[0] = cmd ? cmd->brief : NULL;
    }

    return cmd ? cmd->name : NULL;
}

char* box_console_exec(
    ecs_world_t *world,
    box_console_t *con,
    const char *line,
    bool *error)
{
    const char *p = line, *word;
    int32_t len, skip, args = 0;
    const box_console_command_t *cmd;
    bool failed = false;
    char *result = NULL, *prompt;
    box_console_out_t out;
    ecs_vec_t spans, prompt_spans;
    box_console_complete_close(con);
    box_console_out_init(&out);
    ecs_vec_init_t(NULL, &spans, box_console_span_t, 0);
    ecs_vec_init_t(NULL, &prompt_spans, box_console_span_t, 0);
    box_console_syntax(world, con, line, &spans, NULL);
    prompt = box_console_prompt(world, con, &prompt_spans);
    word = box_console_word(&p, &len);
    for (; box_console_word(&p, &skip); args ++) { }
    cmd = box_console_command(word, len);
    if (!cmd) {
        box_console_out_run(world, con, box_console_session(world, con), line, &out, &failed);
    }

    box_console_history_add(con, line);
    box_console_echo(world, con, prompt, &prompt_spans, line, &spans, NULL);
    ecs_vec_fini_t(NULL, &spans, box_console_span_t);
    ecs_vec_fini_t(NULL, &prompt_spans, box_console_span_t);
    ecs_os_free(prompt);
    if (cmd) {
        char *text = cmd->run(world, con, args, &failed);
        if (failed) {
            box_console_out_error(&out, text);
        } else {
            box_console_out_ansi(&out, BoxSpanNone, text, -1);
        }

        ecs_os_free(text);
    }

    result = box_console_out_text(&out);
    if (result[0]) {
        box_console_append(world, con, &out, result,
            failed ? BoxConsoleError : BoxConsoleOutput, -1);
    }

    box_console_out_fini(&out);
    box_console_trim(world, con);
    con->scroll = 0;
    con->refresh = true;
    if (error) {
        error[0] = failed;
    }

    return result;
}

void box_console_clear(
    box_console_t *con)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&con->lines); i ++) {
        box_console_line_fini(ecs_vec_get_t(&con->lines, box_console_line_t, i));
    }

    ecs_vec_clear(&con->lines);
    con->total = 0;
    con->unmeasured = 0;
    con->scroll = 0;
    con->log = true;
}

/** Run the input line and clear it, or only clear it when it is blank.
 *
 * @param world The world
 * @param con The console state
 */
static void box_console_submit(
    ecs_world_t *world,
    box_console_t *con)
{
    char *line = con->line;
    bool blank = strspn(line, " \t") == (size_t)con->length;
    con->line = ecs_os_strdup("");
    con->length = con->cursor = 0;
    con->refresh = true;
    if (!blank) {
        ecs_os_free(box_console_exec(world, con, line, NULL));
    }

    ecs_os_free(line);
}

/** Scroll the scrollback by a number of rows, positive toward older rows.
 *
 * @param world The world
 * @param con The console state
 * @param rows Rows to scroll
 */
static void box_console_scroll(
    ecs_world_t *world,
    box_console_t *con,
    int32_t rows)
{
    const Console *console = ecs_singleton_get(world, Console);
    int32_t total = console ? box_console_scrollback_rows(world, con, console) :
        ecs_vec_count(&con->lines);
    int32_t max = total - con->rows;
    con->scroll += rows;
    if (con->scroll > max) {
        con->scroll = max;
    }

    if (con->scroll < 0) {
        con->scroll = 0;
    }

    con->log = true;
}

/** Find the start of the word before the cursor: the whitespace before the cursor and the
 * characters up to the whitespace before them, as Ctrl+W deletes.
 *
 * @param con The console state
 * @return The first byte of the word
 */
static int32_t box_console_word_start(
    const box_console_t *con)
{
    int32_t result = con->cursor;
    while (result > 0 && (con->line[result - 1] == ' ' || con->line[result - 1] == '\t')) {
        result --;
    }

    while (result > 0 && con->line[result - 1] != ' ' && con->line[result - 1] != '\t') {
        result --;
    }

    return result;
}

/** Apply the readline keys pressed with Ctrl held: move to the start or end, delete to the
 * start, the end or the start of the word, abandon the line or clear the scrollback.
 *
 * @param world The world
 * @param con The console state
 */
static void box_console_chords(
    ecs_world_t *world,
    box_console_t *con)
{
    const bool *chord = con->chord;
    if (chord[KeyA] || chord[KeyE]) {
        con->cursor = chord[KeyA] ? 0 : con->length;
        con->refresh = true;
    }

    if (chord[KeyU]) {
        box_console_erase(con, 0, con->cursor);
    }

    if (chord[KeyK]) {
        box_console_erase(con, con->cursor, con->length);
        con->cursor = con->length;
    }

    if (chord[KeyW]) {
        box_console_erase(con, box_console_word_start(con), con->cursor);
    }

    if (chord[KeyC]) {
        box_console_interrupt(world, con);
    }

    if (chord[KeyL]) {
        box_console_clear(con);
    }
}

/** Accept the suggestion of the history: append the rest of the history line to the input.
 *
 * @param con The console state
 * @return Whether there was a suggestion
 */
static bool box_console_accept(
    box_console_t *con)
{
    const char *ghost = box_console_ghost(con);
    char *rest = ghost ? ecs_os_strdup(ghost) : NULL;
    if (rest) {
        box_console_insert(con, rest, (int32_t)strlen(rest));
    }

    ecs_os_free(rest);

    return rest != NULL;
}

/** Test whether a key leaves the candidate list open: Tab cycles it, Enter accepts, Escape
 * closes it and modifiers do nothing on their own.
 *
 * @param key The key
 * @return Whether the key keeps the list
 */
static bool box_console_keeps_list(
    Key key)
{
    return key == KeyTab || key == KeyEnter || key == KeyKpEnter || key == KeyEscape ||
        (key >= KeyShiftLeft && key <= KeySuperRight);
}

/** Close the candidate list when text was typed or a key edits or moves in the line, which
 * keeps the text Tab inserted.
 *
 * @param con The console state
 */
static void box_console_list_typed(
    box_console_t *con)
{
    bool other = ecs_vec_count(&con->typed) > 0;
    int32_t i;
    for (i = KeyNone + 1; i < BOX_KEY_COUNT && !other; i ++) {
        other = con->pressed[i] && !box_console_keeps_list((Key)i);
    }

    if (other && con->complete.open) {
        box_console_complete_close(con);
    }
}

bool box_console_edit(
    ecs_world_t *world,
    box_console_t *con)
{
    const bool *key = con->pressed;
    int32_t page = con->rows - 1;
    bool escape = key[KeyEscape], listed;
    page = page > 0 ? page : 1;
    box_console_list_typed(con);
    listed = con->complete.open;
    box_console_insert_text(con, ecs_vec_first(&con->typed), ecs_vec_count(&con->typed));
    if ((key[KeyRight] || key[KeyEnd]) && box_console_accept(con)) {
        con->pressed[KeyRight] = con->pressed[KeyEnd] = false;
    }

    if (key[KeyBackspace]) {
        box_console_erase(con, box_utf8_prev_at(con->line, con->length, con->cursor), con->cursor);
    }

    if (key[KeyDelete]) {
        box_console_erase(con, con->cursor, box_utf8_next_at(con->line, con->length, con->cursor));
    }

    if (key[KeyLeft] || key[KeyRight] || key[KeyHome] || key[KeyEnd]) {
        if (key[KeyLeft]) {
            con->cursor = box_utf8_prev_at(con->line, con->length, con->cursor);
        }

        if (key[KeyRight]) {
            con->cursor = box_utf8_next_at(con->line, con->length, con->cursor);
        }

        con->cursor = key[KeyHome] ? 0 : con->cursor;
        con->cursor = key[KeyEnd] ? con->length : con->cursor;
        con->refresh = true;
    }

    if (key[KeyUp]) {
        box_console_history_prev(con);
    }

    if (key[KeyDown]) {
        box_console_history_next(con);
    }

    if (key[KeyPageUp] || key[KeyPageDown] || con->wheel != 0) {
        box_console_scroll(world, con, (key[KeyPageUp] ? page : 0) - (key[KeyPageDown] ? page : 0) +
            (int32_t)(con->wheel * BOX_CONSOLE_WHEEL_LINES));
    }

    box_console_chords(world, con);

    if (key[KeyTab] && !escape) {
        box_console_complete_tab(world, con, con->shifted[KeyTab]);
    }

    if ((key[KeyEnter] || key[KeyKpEnter]) && !box_console_complete_accept(world, con)) {
        box_console_complete_close(con);
        box_console_submit(world, con);
    }

    if (escape && listed) {
        box_console_complete_close(con);
        escape = false;
    }

    return escape;
}

void box_console_edit_fini(
    box_console_t *con)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&con->lines); i ++) {
        box_console_line_fini(ecs_vec_get_t(&con->lines, box_console_line_t, i));
    }

    for (i = 0; i < ecs_vec_count(&con->history); i ++) {
        ecs_os_free(ecs_vec_get_t(&con->history, char*, i)[0]);
    }

    ecs_vec_fini_t(NULL, &con->lines, box_console_line_t);
    ecs_vec_fini_t(NULL, &con->history, char*);
    ecs_vec_fini_t(NULL, &con->ui.lines, ecs_entity_t);
    ecs_vec_fini_t(NULL, &con->ui.shown, int64_t);
    ecs_vec_fini_t(NULL, &con->typed, char);
    ecs_vec_fini_t(NULL, &con->spans, box_console_span_t);
    box_console_syntax_args_clear(&con->args);
    ecs_vec_fini_t(NULL, &con->args, box_console_arg_t);
    box_console_complete_close(con);
    ecs_vec_fini_t(NULL, &con->complete.candidates, box_console_candidate_t);
    ecs_os_free(con->colored);
    ecs_os_free(con->command_name);
    ecs_os_free(con->prompted);
    ecs_os_free(con->draft);
    ecs_os_free(con->line);
}
