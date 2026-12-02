/**
 * @file console/output.c
 * @brief Output of the console: text with colored ranges, and the results of a command line as
 * box.command lays them out, with their styles turned into colors.
 */

#include "console.h"
#include <string.h>

/** Console color of every style of command output */
static const box_console_syntax_t box_console_styles[BoxStyleNone] = {
    [BoxStyleText] = BoxOutputText,
    [BoxStyleError] = BoxOutputError,
    [BoxStyleDim] = BoxOutputDim,
    [BoxStyleEntity] = BoxOutputEntity,
    [BoxStyleComponent] = BoxOutputComponent,
    [BoxStyleKey] = BoxOutputKey,
    [BoxStyleNumber] = BoxOutputNumber,
    [BoxStyleString] = BoxOutputString,
    [BoxStyleBoolean] = BoxOutputBoolean,
    [BoxStyleKeyword] = BoxOutputKeyword,
    [BoxStyleCommand] = BoxOutputCommand,
    [BoxStyleParam] = BoxOutputParam,
    [BoxStyleType] = BoxOutputType,
    [BoxStyleBrief] = BoxOutputBrief,
    [BoxStyleMatch] = BoxOutputMatch,
    [BoxStyleAdded] = BoxOutputAdded,
    [BoxStyleRemoved] = BoxOutputRemoved,
    [BoxStyleRed] = BoxOutputRed,
    [BoxStyleGreen] = BoxOutputGreen,
    [BoxStyleYellow] = BoxOutputYellow,
    [BoxStyleBlue] = BoxOutputBlue,
    [BoxStyleMagenta] = BoxOutputMagenta,
    [BoxStyleCyan] = BoxOutputCyan,
    [BoxStyleWhite] = BoxOutputWhite,
    [BoxStyleGrey] = BoxOutputGrey
};

/** The commands of a line that runs and the scope each of its results ran in */
typedef struct box_console_run_t {
    const ecs_world_t *world;   /**< The world */
    const char *line;           /**< The command line */
    int32_t at;                 /**< Byte of the line after the command of the last result */
    const ecs_entity_t *scopes; /**< The scope of each result */
    int32_t scope_count;        /**< Number of scopes */
    ecs_entity_t scope;         /**< Scope of the session after the line ran */
    char *command;              /**< Name of the command of the current result */
    char *pattern;              /**< First argument of the command of the current result */
} box_console_run_t;

void box_console_out_init(
    box_console_out_t *out)
{
    out->buf = ECS_STRBUF_INIT;
    ecs_vec_init_t(NULL, &out->spans, box_console_span_t, 0);
    ecs_vec_init_t(NULL, &out->starts, int32_t, 0);
}

void box_console_out_fini(
    box_console_out_t *out)
{
    ecs_strbuf_reset(&out->buf);
    ecs_vec_fini_t(NULL, &out->spans, box_console_span_t);
    ecs_vec_fini_t(NULL, &out->starts, int32_t);
}

int32_t box_console_out_len(
    box_console_out_t *out)
{
    return ecs_strbuf_written(&out->buf);
}

void box_console_out_mark(
    box_console_out_t *out,
    box_console_syntax_t kind,
    int32_t start,
    int32_t end)
{
    if (kind != BoxSpanNone && end > start) {
        *ecs_vec_append_t(NULL, &out->spans, box_console_span_t) = (box_console_span_t){
            .start = start, .end = end, .kind = kind };
    }
}

void box_console_out_add(
    box_console_out_t *out,
    box_console_syntax_t kind,
    const char *text,
    int32_t len)
{
    int32_t i, start = box_console_out_len(out);
    len = len < 0 ? (int32_t)strlen(text) : len;
    if (len > 0) {
        ecs_strbuf_appendstrn(&out->buf, text, len);
        box_console_out_mark(out, kind, start, start + len);
    }

    for (i = 0; i < len; i ++) {
        if (text[i] == '\n') {
            *ecs_vec_append_t(NULL, &out->starts, int32_t) = start + i + 1;
        }
    }
}

char* box_console_out_text(
    box_console_out_t *out)
{
    char *result = ecs_strbuf_get(&out->buf);

    return result ? result : ecs_os_strdup("");
}

/** Append the text that a command output was formatted to, with its styles as colors, and
 * empty the formatting state.
 *
 * @param out The output
 * @param fmt The formatting state, with spans
 */
static void box_console_out_take(
    box_console_out_t *out,
    box_command_fmt_t *fmt)
{
    const box_command_span_t *s = ecs_vec_first(fmt->spans);
    int32_t i, start = box_console_out_len(out), len = ecs_strbuf_written(&fmt->buf);
    char *text = ecs_strbuf_get(&fmt->buf);
    if (text) {
        box_console_out_add(out, BoxSpanNone, text, len);
    }

    for (i = 0; i < ecs_vec_count(fmt->spans); i ++) {
        box_console_out_mark(out, box_console_styles[s[i].style], start + s[i].start,
            start + s[i].end);
    }

    ecs_vec_clear(fmt->spans);
    ecs_os_free(text);
}

void box_console_out_message(
    const ecs_world_t *world,
    box_console_out_t *out,
    const char *text,
    bool error)
{
    ecs_vec_t spans;
    ecs_vec_init_t(NULL, &spans, box_command_span_t, 0);
    box_command_fmt_t fmt = { .world = world, .buf = ECS_STRBUF_INIT, .spans = &spans };
    if (error) {
        box_command_fmt_error(&fmt, text);
    } else {
        box_command_fmt_ansi(&fmt, BoxStyleNone, text ? text : "", -1);
    }

    box_console_out_take(out, &fmt);
    ecs_vec_fini_t(NULL, &spans, box_command_span_t);
}

/**
 * Run the commands of a line one at a time, recording the session scope
 * each command ran in. A line with a single command runs as a whole. Stops
 * at the first command that reports an error, like ecs_shell_run.
 *
 * @param world The world
 * @param con The console
 * @param session The command session
 * @param line The line
 * @param scopes Out: the scope of each result (ecs_entity_t)
 * @return The results and errors of the line
 */
static ecs_shell_result_t box_console_out_run_line(
    ecs_world_t *world,
    box_console_t *con,
    ecs_entity_t session,
    const char *line,
    ecs_vec_t *scopes)
{
    int32_t start, end, at = 0;
    ecs_shell_result_t r;
    if (!box_console_syntax_split(line, 0, &start, &end) ||
        !box_console_syntax_split(line, end, &start, &end))
    {
        r = ecs_shell_run(world, session, line);
    } else {
        ecs_vec_init_t(NULL, &r.results, ecs_value_t, 0);
        ecs_vec_init_t(NULL, &r.errors, char*, 0);

        while (box_console_syntax_split(line, at, &start, &end)) {
            ecs_entity_t scope = box_console_session_scope(world, con);
            char *text = flecs_asprintf("%.*s", end - start, &line[start]);
            ecs_shell_result_t cmd = ecs_shell_run(world, session, text);
            ecs_os_free(text);
            at = end;

            ecs_value_t *values = ecs_vec_first(&cmd.results);
            int32_t i, count = ecs_vec_count(&cmd.results);
            for (i = 0; i < count; i ++) {
                ecs_vec_append_t(NULL, &r.results, ecs_value_t)[0] = values[i];
                ecs_vec_append_t(NULL, scopes, ecs_entity_t)[0] = scope;
            }

            char **errors = ecs_vec_first(&cmd.errors);
            int32_t error_count = ecs_vec_count(&cmd.errors);
            for (i = 0; i < error_count; i ++) {
                ecs_vec_append_t(NULL, &r.errors, char*)[0] = errors[i];
            }

            ecs_vec_fini_t(NULL, &cmd.results, ecs_value_t);
            ecs_vec_fini_t(NULL, &cmd.errors, char*);
            if (error_count) {
                break;
            }
        }
    }

    return r;
}

/** Set the command, its pattern and its scope that a result of a line is shown for.
 *
 * @param fmt The formatting state
 * @param index Index of the result
 * @param ctx The box_console_run_t
 */
static void box_console_out_each(
    box_command_fmt_t *fmt,
    int32_t index,
    void *ctx)
{
    box_console_run_t *run = ctx;
    int32_t start, end;
    ecs_os_free(run->command);
    ecs_os_free(run->pattern);
    run->command = NULL;
    run->pattern = NULL;
    if (box_console_syntax_split(run->line, run->at, &start, &end)) {
        char *text = flecs_asprintf("%.*s", end - start, &run->line[start]);
        run->command = box_console_syntax_token(text, 0);
        run->pattern = box_console_syntax_token(text, 1);
        ecs_os_free(text);
        run->at = end;
    }

    fmt->command = run->command;
    fmt->pattern = run->pattern;
    fmt->scope = run->scope;
    if (index < run->scope_count &&
        (!run->scopes[index] || ecs_is_alive(run->world, run->scopes[index])))
    {
        fmt->scope = run->scopes[index];
    }
}

void box_console_out_run(
    ecs_world_t *world,
    box_console_t *con,
    ecs_entity_t session,
    const char *line,
    box_console_out_t *out,
    bool *error)
{
    ecs_vec_t scopes, spans;
    ecs_vec_init_t(NULL, &scopes, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &spans, box_command_span_t, 0);
    ecs_shell_result_t r = box_console_out_run_line(world, con, session, line, &scopes);
    box_console_run_t run = {
        .world = world,
        .line = line,
        .scopes = ecs_vec_first(&scopes),
        .scope_count = ecs_vec_count(&scopes),
        .scope = box_console_session_scope(world, con)
    };

    box_command_fmt_t fmt = {
        .world = world,
        .types = ecs_singleton_get(world, BoxCommandTypes),
        .buf = ECS_STRBUF_INIT,
        .spans = &spans
    };

    bool failed = box_command_fmt_shell(&fmt, &r, box_console_out_each, &run);
    box_console_out_take(out, &fmt);
    if (error) {
        error[0] = failed;
    }

    ecs_os_free(run.command);
    ecs_os_free(run.pattern);
    ecs_vec_fini_t(NULL, &spans, box_command_span_t);
    ecs_vec_fini_t(NULL, &scopes, ecs_entity_t);
    ecs_shell_result_fini(world, &r);
}
