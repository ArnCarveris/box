/**
 * @file console/syntax.c
 * @brief Colored parts of a command line, from the tokens of the flecs script shell and the
 * parameter types of its command.
 */

#include "console.h"
#include <string.h>

/** Byte range of a token of a command line, as the shell splits the line */
typedef struct box_console_token_t {
    int32_t start;  /**< First byte, the opening quote or backticks of a quoted token */
    int32_t end;    /**< Byte after the token, after the closing quote when there is one */
    bool quoted;    /**< The token is a string in double quotes or three backticks */
    bool separator; /**< The token is a ; that ends a command */
} box_console_token_t;

bool box_console_is_space(
    char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

bool box_console_is_digit(
    char c)
{
    return c >= '0' && c <= '9';
}

bool box_console_is_alpha(
    char c)
{
    unsigned char u = (unsigned char)c;

    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u >= 0x80;
}

bool box_console_is_word(
    char c)
{
    return box_console_is_alpha(c) || box_console_is_digit(c) || c == '.';
}

/** Skip a string in double quotes or backticks, a string that is not closed runs to the end.
 *
 * @param text The text
 * @param at The opening quote
 * @param len Bytes of the text
 * @return The byte after the closing quote
 */
static int32_t box_console_lex_string(
    const char *text,
    int32_t at,
    int32_t len)
{
    char quote = text[at];
    at ++;
    while (at < len && text[at] != quote) {
        at += text[at] == '\\' && at + 1 < len ? 2 : 1;
    }

    return at < len ? at + 1 : len;
}

/** Find the next lexeme of a value, JSON or flecs script.
 *
 * @param text The text
 * @param at The first byte of the lexeme
 * @param len Bytes of the text
 * @param out Receives the lexeme
 */
static void box_console_lex_next(
    const char *text,
    int32_t at,
    int32_t len,
    box_console_lex_t *out)
{
    char c = text[at], next = at + 1 < len ? text[at + 1] : '\0';
    bool after_word = at > 0 && box_console_is_word(text[at - 1]);
    out->start = at;
    if (c == '/' && next == '/') {
        out->kind = BoxLexComment;
        at = len;
    } else if (c == '/' && next == '*') {
        const char *end = at + 2 < len ? strstr(&text[at + 2], "*/") : NULL;
        out->kind = BoxLexComment;
        at = end && end - text + 2 <= len ? (int32_t)(end - text) + 2 : len;
    } else if (c == '"' || c == '`') {
        out->kind = BoxLexString;
        at = box_console_lex_string(text, at, len);
    } else if (!after_word && (box_console_is_digit(c) ||
        ((c == '-' || c == '+' || c == '.') && box_console_is_digit(next))))
    {
        out->kind = BoxLexNumber;
        at ++;
        while (at < len && (box_console_is_word(text[at]) || ((text[at] == '-' ||
            text[at] == '+') && (text[at - 1] == 'e' || text[at - 1] == 'E'))))
        {
            at ++;
        }
    } else if (box_console_is_alpha(c)) {
        out->kind = BoxLexWord;
        while (at < len && box_console_is_word(text[at])) {
            at ++;
        }
    } else {
        out->kind = BoxLexOther;
        at ++;
    }

    out->end = at;
}

void box_console_lex(
    const char *text,
    int32_t at,
    int32_t len,
    int32_t offset,
    ecs_vec_t *spans,
    box_console_classify_t classify,
    void *ctx)
{
    box_console_lex_t lex;
    while (at < len) {
        box_console_lex_next(text, at, len, &lex);
        box_console_syntax_t kind = classify(ctx, text, len, &lex);
        if (kind != BoxSpanNone) {
            *ecs_vec_append_t(NULL, spans, box_console_span_t) = (box_console_span_t){
                .start = offset + lex.start, .end = offset + lex.end, .kind = kind };
        }

        at = lex.end;
    }
}

bool box_console_lex_is(
    const char *text,
    const box_console_lex_t *lex,
    const char *word)
{
    int32_t len = lex->end - lex->start;

    return (int32_t)strlen(word) == len && !strncmp(&text[lex->start], word, (size_t)len);
}

/** Find the next token of a line as the shell splits it.
 *
 * Three backticks group a token up to the next three backticks, double quotes up to the next
 * unescaped quote, and brackets keep their contents together. Unclosed groups run to the end
 * of the line. A ; outside a group is a token of its own that ends a command.
 *
 * @param line The command line
 * @param at Byte to search from
 * @param out Receives the range of the token
 * @return Whether there is a token
 */
static bool box_console_syntax_scan(
    const char *line,
    int32_t at,
    box_console_token_t *out)
{
    int32_t depth = 0, len;
    while (box_console_is_space(line[at])) {
        at ++;
    }

    len = at + (int32_t)strlen(&line[at]);
    out->start = at;
    out->quoted = line[at] == '"' || !strncmp(&line[at], "```", 3);
    out->separator = line[at] == ';';
    if (out->separator) {
        at ++;
    } else if (!strncmp(&line[at], "```", 3)) {
        const char *end = strstr(&line[at + 3], "```");
        at = end ? (int32_t)(end - line) + 3 : len;
    } else if (line[at] == '"') {
        at = box_console_lex_string(line, at, len);
    } else {
        while (line[at] &&
            (depth > 0 || (!box_console_is_space(line[at]) && line[at] != ';')))
        {
            if (line[at] == '"') {
                at = box_console_lex_string(line, at, len);
                continue;
            }

            if (line[at] == '(' || line[at] == '{' || line[at] == '[') {
                depth ++;
            } else if ((line[at] == ')' || line[at] == '}' || line[at] == ']') && depth) {
                depth --;
            }

            at ++;
        }
    }

    out->end = at;

    return out->end > out->start;
}

/** Copy the text of a token as the shell passes it: without its quotes or backticks.
 *
 * @param line The command line
 * @param t The token
 * @return The text, which the caller frees
 */
static char* box_console_syntax_unquote(
    const char *line,
    const box_console_token_t *t)
{
    int32_t start = t->start, end = t->end;
    if (!strncmp(&line[start], "```", 3)) {
        start += 3;
        end -= end - start >= 3 && !strncmp(&line[end - 3], "```", 3) ? 3 : 0;
    } else if (line[start] == '"') {
        start ++;
        end -= end > start && line[end - 1] == '"';
    }

    return flecs_asprintf("%.*s", end - start, &line[start]);
}

/** Copy the text of a token.
 *
 * @param line The command line
 * @param t The token
 * @return The text, which the caller frees
 */
static char* box_console_syntax_text(
    const char *line,
    const box_console_token_t *t)
{
    return flecs_asprintf("%.*s", t->end - t->start, &line[t->start]);
}

/** Add a colored range to the spans of a line.
 *
 * @param spans The box_console_span_t of the line
 * @param start First byte
 * @param end Byte after the range
 * @param kind What the range is
 */
static void box_console_syntax_add(
    ecs_vec_t *spans,
    int32_t start,
    int32_t end,
    box_console_syntax_t kind)
{
    if (end > start) {
        *ecs_vec_append_t(NULL, spans, box_console_span_t) = (box_console_span_t){
            .start = start, .end = end, .kind = kind };
    }
}

/** Get the color of a lexeme of a value expression: strings, numbers and booleans.
 *
 * @param ctx Unused
 * @param text The command line
 * @param len End of the value expression
 * @param lex The lexeme
 * @return The color, BoxSpanNone for none
 */
static box_console_syntax_t box_console_syntax_classify(
    void *ctx,
    const char *text,
    int32_t len,
    const box_console_lex_t *lex)
{
    box_console_syntax_t result = BoxSpanNone;
    (void)ctx;
    (void)len;
    if (lex->kind == BoxLexString) {
        result = BoxSyntaxString;
    } else if (lex->kind == BoxLexNumber) {
        result = BoxSyntaxNumber;
    } else if (lex->kind == BoxLexWord && (box_console_lex_is(text, lex, "true") ||
        box_console_lex_is(text, lex, "false")))
    {
        result = BoxSyntaxBoolean;
    }

    return result;
}

ecs_entity_t box_console_session_scope(
    const ecs_world_t *world,
    const box_console_t *con)
{
    const EcsCommandSession *s = NULL;
    ecs_entity_t result = 0;
    if (con->session && ecs_is_alive(world, con->session)) {
        s = ecs_get(world, con->session, EcsCommandSession);
    }

    if (s && s->scope && ecs_is_alive(world, s->scope)) {
        result = s->scope;
    }

    return result;
}

char* box_console_prompt(
    const ecs_world_t *world,
    const box_console_t *con,
    ecs_vec_t *spans)
{
    ecs_entity_t scope = box_console_session_scope(world, con);
    char *path = scope ? ecs_get_path(world, scope) : NULL;
    const char *name = path && path[0] ? path : BOX_CONSOLE_ROOT;
    int32_t len = (int32_t)strlen(name);
    char *result = flecs_asprintf("%s" BOX_CONSOLE_SYMBOL, name);
    if (spans) {
        box_console_syntax_add(spans, 0, len, BoxSyntaxScope);
        box_console_syntax_add(spans, len + 1, len + 2, BoxSyntaxSymbol);
    }

    ecs_os_free(path);

    return result;
}

ecs_entity_t box_console_syntax_resolve(
    const ecs_world_t *world,
    ecs_entity_t scope,
    const char *text,
    bool *found)
{
    bool relative = text[0] == '.' && (!text[1] || text[1] == '/' ||
        (text[1] == '.' && (!text[2] || text[2] == '/')));
    ecs_entity_t result = 0;
    const char *ptr = text;
    found[0] = false;
    if (!relative) {
        result = scope ? ecs_lookup_path_w_sep(world, scope, text, ".", NULL, true) : 0;
        result = result ? result : ecs_lookup(world, text);
        found[0] = result != 0;
        goto done;
    }

    result = scope;
    found[0] = true;
    while (ptr[0] && found[0]) {
        const char *slash = strchr(ptr, '/');
        int32_t len = slash ? (int32_t)(slash - ptr) : (int32_t)strlen(ptr);
        if (len == 2 && !strncmp(ptr, "..", 2)) {
            result = result ? ecs_get_parent(world, result) : 0;
        } else if (len && (len != 1 || ptr[0] != '.')) {
            char buf[128];
            char *name = len < (int32_t)sizeof(buf) ? buf : ecs_os_malloc(len + 1);
            ecs_os_memcpy(name, ptr, len);
            name[len] = '\0';
            result = ecs_lookup_child(world, result, name);
            if (name != buf) {
                ecs_os_free(name);
            }

            found[0] = result != 0;
        }

        ptr += len + (ptr[len] == '/');
    }

done:
    return result;
}

/** Color an argument by the type of the parameter it goes to.
 *
 * @param world The world
 * @param scope Scope entity arguments resolve against, 0 for the root
 * @param param The parameter
 * @param line The command line
 * @param t The token of the argument
 * @param spans The box_console_span_t of the line
 * @param args Receives the box_console_arg_t of an entity argument, NULL to ignore
 */
static void box_console_syntax_arg(
    const ecs_world_t *world,
    ecs_entity_t scope,
    const ecs_script_parameter_t *param,
    const char *line,
    const box_console_token_t *t,
    ecs_vec_t *spans,
    ecs_vec_t *args)
{
    const EcsPrimitive *prim = ecs_get(world, param->type, EcsPrimitive);
    char c = line[t->start];
    bool entity = param->type == ecs_id(ecs_entity_t) ||
        (param->type == ecs_id(ecs_id_t) && c != '(');
    if (entity) {
        char *text = box_console_syntax_text(line, t);
        bool found = !strcmp(text, "$");
        ecs_entity_t e = found ? 0 : box_console_syntax_resolve(world, scope, text, &found);
        box_console_syntax_add(spans, t->start, t->end,
            found ? BoxSyntaxEntity : BoxSyntaxMissing);
        if (args && strcmp(text, "$")) {
            *ecs_vec_append_t(NULL, args, box_console_arg_t) = (box_console_arg_t){
                .text = text, .entity = e, .found = found };
            text = NULL;
        }

        ecs_os_free(text);
    } else if (t->quoted) {
        box_console_syntax_add(spans, t->start, t->end, BoxSyntaxString);
    } else if (c == '{' || c == '[' || c == '(') {
        box_console_syntax_add(spans, t->start, t->end, BoxSyntaxValue);
        box_console_lex(line, t->start, t->end, 0, spans, box_console_syntax_classify, NULL);
    } else if (prim && prim->kind == EcsBool) {
        box_console_syntax_add(spans, t->start, t->end, BoxSyntaxBoolean);
    } else if (prim && prim->kind != EcsString && prim->kind != EcsChar &&
        prim->kind != EcsEntity && prim->kind != EcsId)
    {
        box_console_syntax_add(spans, t->start, t->end, BoxSyntaxNumber);
    }
}

ecs_entity_t box_console_syntax_command(
    const ecs_world_t *world,
    const char *name)
{
    const EcsScriptShell *shell = ecs_singleton_get(world, EcsScriptShell);
    const ecs_entity_t *paths = shell ? ecs_vec_first(&shell->command_paths) : NULL;
    int32_t i, count = shell ? ecs_vec_count(&shell->command_paths) : 0;
    ecs_entity_t result = 0;
    for (i = 0; i < count && !result; i ++) {
        ecs_entity_t f = paths[i] && ecs_is_alive(world, paths[i]) ?
            ecs_lookup_child(world, paths[i], name) : 0;
        if (f && ecs_has(world, f, EcsScriptFunction)) {
            result = f;
        }
    }

    return result;
}

/** Color the name and arguments of a shell command.
 *
 * @param world The world
 * @param con The console state
 * @param line The command line
 * @param tokens The tokens of the command
 * @param count Number of tokens
 * @param spans The box_console_span_t of the line
 * @param args Receives the box_console_arg_t of the command name and the entity arguments,
 * NULL to ignore
 */
static void box_console_syntax_call(
    ecs_world_t *world,
    box_console_t *con,
    const char *line,
    const box_console_token_t *tokens,
    int32_t count,
    ecs_vec_t *spans,
    ecs_vec_t *args)
{
    char *name = box_console_syntax_unquote(line, &tokens[0]);
    ecs_entity_t cmd = box_console_syntax_command(world, name);
    const EcsScriptFunction *f = cmd ? ecs_get(world, cmd, EcsScriptFunction) : NULL;
    const ecs_script_parameter_t *params;
    ecs_entity_t scope;
    int32_t i, argc;
    if (args) {
        *ecs_vec_append_t(NULL, args, box_console_arg_t) = (box_console_arg_t){
            .text = name, .entity = cmd, .found = f && f->callback, .command = true };
        name = NULL;
    }

    if (!f || !f->callback) {
        box_console_syntax_add(spans, tokens[0].start, tokens[0].end, BoxSyntaxUnknown);
        goto done;
    }

    scope = box_console_session_scope(world, con);
    box_console_syntax_add(spans, tokens[0].start, tokens[0].end, BoxSyntaxName);
    argc = ecs_vec_count(&f->params);
    params = ecs_vec_first(&f->params);
    for (i = 1; i < count; i ++) {
        if (i > argc) {
            box_console_syntax_add(spans, tokens[i].start, tokens[i].end, BoxSyntaxExtra);
        } else {
            box_console_syntax_arg(
                world, scope, &params[i - 1], line, &tokens[i], spans, args);
        }
    }

done:
    ecs_os_free(name);
}

bool box_console_syntax_builtin(
    const char *line,
    int32_t *start,
    int32_t *end,
    int32_t *argc)
{
    box_console_token_t t, first = {0};
    int32_t at = 0, count = 0;
    bool result = true;
    while (result && box_console_syntax_scan(line, at, &t)) {
        first = count ? first : t;
        result = !t.separator;
        at = t.end;
        count ++;
    }

    result = result && count && !first.quoted &&
        box_console_is_command(&line[first.start], first.end - first.start);
    if (start) {
        start[0] = first.start;
    }

    if (end) {
        end[0] = first.end;
    }

    if (argc) {
        argc[0] = count ? count - 1 : 0;
    }

    return result;
}

void box_console_syntax(
    ecs_world_t *world,
    box_console_t *con,
    const char *line,
    ecs_vec_t *spans,
    ecs_vec_t *args)
{
    box_console_token_t t, *tokens;
    int32_t i, j, count, at = 0;
    ecs_vec_t vec;
    ecs_vec_init_t(NULL, &vec, box_console_token_t, 0);
    ecs_vec_clear(spans);
    box_console_syntax_args_clear(args);
    while (box_console_syntax_scan(line, at, &t)) {
        *ecs_vec_append_t(NULL, &vec, box_console_token_t) = t;
        at = t.end;
    }

    tokens = ecs_vec_first(&vec);
    count = ecs_vec_count(&vec);
    if (box_console_syntax_builtin(line, NULL, NULL, NULL)) {
        box_console_syntax_add(spans, tokens[0].start, tokens[0].end, BoxSyntaxName);
        for (i = 1; i < count; i ++) {
            box_console_syntax_add(spans, tokens[i].start, tokens[i].end, BoxSyntaxExtra);
        }

        goto done;
    }

    for (i = 0; i < count; i = j + 1) {
        for (j = i; j < count && !tokens[j].separator; j ++) { }
        if (j > i) {
            box_console_syntax_call(world, con, line, &tokens[i], j - i, spans, args);
        }
    }

done:
    ecs_vec_fini_t(NULL, &vec, box_console_token_t);
}

void box_console_syntax_args_clear(
    ecs_vec_t *args)
{
    int32_t i, count = args ? ecs_vec_count(args) : 0;
    box_console_arg_t *a = count ? ecs_vec_first_t(args, box_console_arg_t) : NULL;
    for (i = 0; i < count; i ++) {
        ecs_os_free(a[i].text);
    }

    if (args) {
        ecs_vec_clear(args);
    }
}

bool box_console_syntax_stale(
    const ecs_world_t *world,
    const box_console_t *con)
{
    int32_t i, count = ecs_vec_count(&con->args);
    const box_console_arg_t *a = count ? ecs_vec_first_t(&con->args, box_console_arg_t) : NULL;
    ecs_entity_t scope = count ? box_console_session_scope(world, con) : 0;
    bool result = false;
    for (i = 0; i < count && !result; i ++) {
        bool found;
        ecs_entity_t e;
        if (a[i].command) {
            const EcsScriptFunction *f;
            e = box_console_syntax_command(world, a[i].text);
            f = e ? ecs_get(world, e, EcsScriptFunction) : NULL;
            found = f && f->callback;
        } else {
            e = box_console_syntax_resolve(world, scope, a[i].text, &found);
        }

        result = found != a[i].found || e != a[i].entity;
    }

    return result;
}

char* box_console_syntax_token(
    const char *line,
    int32_t index)
{
    box_console_token_t t;
    int32_t at = 0, i = 0;
    char *result = NULL;
    while (!result && box_console_syntax_scan(line, at, &t) && !t.separator) {
        if (i == index) {
            result = box_console_syntax_unquote(line, &t);
        }

        at = t.end;
        i ++;
    }

    return result;
}

bool box_console_syntax_split(
    const char *line,
    int32_t at,
    int32_t *start,
    int32_t *end)
{
    box_console_token_t t;
    bool result = false;
    while (box_console_syntax_scan(line, at, &t) && (!t.separator || !result)) {
        if (!t.separator) {
            start[0] = result ? start[0] : t.start;
            end[0] = t.end;
            result = true;
        }

        at = t.end;
    }

    return result;
}

bool box_console_syntax_word_at(
    const char *line,
    int32_t cursor,
    box_console_word_t *out)
{
    char *head = flecs_asprintf("%.*s", cursor, line);
    box_console_token_t t, first = {0}, last = {0};
    int32_t at = 0, count = 0;
    bool result = false;
    *out = (box_console_word_t){0};
    while (box_console_syntax_scan(head, at, &t)) {
        if (t.separator) {
            count = 0;
        } else {
            first = count ? first : t;
            count ++;
        }

        last = t;
        at = t.end;
    }

    if (count && last.end == cursor && !last.separator) {
        out->start = last.start;
        out->index = count - 1;
        result = !last.quoted && !strpbrk(&head[last.start], "\"(){}[]`");
    } else {
        out->start = cursor;
        out->index = count;
        result = true;
    }

    out->end = cursor;
    if (result && out->index > 0) {
        out->command = first.quoted ? NULL : box_console_syntax_text(head, &first);
        result = out->command != NULL;
    }

    ecs_os_free(head);

    return result;
}
