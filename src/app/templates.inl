typedef struct box_template_ref_t {
    ecs_script_token_t token;
    char *name;
} box_template_ref_t;

typedef struct box_template_source_t {
    const char *code;
    const ecs_script_token_t *tokens;
    ecs_vec_t refs;
    bool changed;
} box_template_source_t;

static bool box_token(const box_template_source_t *src, int i, const char *str)
{
    ecs_script_token_t t = src->tokens[i];
    size_t n = t.end - t.start;
    return strlen(str) == n && !memcmp(src->code + t.start, str, n);
}

static int box_template_end(const box_template_source_t *src, int begin, int count)
{
    int depth = 0;
    for (int i = begin + 2; i < count; i++) {
        if (box_token(src, i, "{")) {
            depth++;
        } else if (box_token(src, i, "}") && --depth == 0) {
            return i;
        }
    }
    return -1;
}

static void box_template_write(
    box_template_source_t *src, ecs_strbuf_t *out, int begin, int end, const char *name)
{
    const char *code = src->code;
    const ecs_script_token_t *tokens = src->tokens;
    ecs_strbuf_t body = ECS_STRBUF_INIT;
    int cursor = tokens[begin + 1].end, first = ecs_vec_count(&src->refs);
    ecs_strbuf_append(&body, "template %s", name);
    for (int i = begin + 2; i < end; i++) {
        ecs_script_token_t t = tokens[i];
        if (box_token(src, i, "template") && i + 1 < end) {
            int last = box_template_end(src, i, end);
            if (last < 0) {
                break;
            }
            ecs_script_token_t id = tokens[i + 1];
            char *qualified =
                flecs_asprintf("Local_%s_%.*s", name, id.end - id.start, code + id.start);
            box_template_write(src, out, i, last, qualified);
            *ecs_vec_append_t(NULL, &src->refs, box_template_ref_t) =
                (box_template_ref_t){ id, qualified };
            ecs_strbuf_appendstrn(&body, code + cursor, t.start - cursor);
            cursor = tokens[last].end;
            i = last;
            src->changed = true;
            continue;
        }
        if (t.kind != EcsScriptTokenIdentifier && t.kind != EcsScriptTokenType) {
            continue;
        }
        for (int j = ecs_vec_count(&src->refs) - 1; j >= 0; j--) {
            box_template_ref_t *r = ecs_vec_get_t(&src->refs, box_template_ref_t, j);
            int n = r->token.end - r->token.start;
            if (n == t.end - t.start && !memcmp(code + t.start, code + r->token.start, n)) {
                ecs_strbuf_appendstrn(&body, code + cursor, t.start - cursor);
                ecs_strbuf_appendstr(&body, r->name);
                cursor = t.end;
                break;
            }
        }
    }
    ecs_strbuf_appendstrn(&body, code + cursor, tokens[end].end - cursor);
    ecs_strbuf_mergebuff(out, &body);
    ecs_strbuf_appendch(out, '\n');
    while (ecs_vec_count(&src->refs) > first) {
        ecs_os_free(ecs_vec_last_t(&src->refs, box_template_ref_t)->name);
        ecs_vec_remove_last(&src->refs);
    }
}

char *box_template_expand(const char *code)
{
    if (!code || !strstr(code, "template")) {
        return NULL;
    }
    ecs_vec_t tokens = { 0 };
    int n = ecs_script_tokenize(code, &tokens), cursor = 0;
    box_template_source_t src = { .code = code, .tokens = ecs_vec_first(&tokens) };
    ecs_strbuf_t out = ECS_STRBUF_INIT;
    for (int i = 0; i + 2 < n; i++) {
        if (!box_token(&src, i, "template")) {
            continue;
        }
        int last = box_template_end(&src, i, n);
        if (last < 0) {
            break;
        }
        ecs_script_token_t id = src.tokens[i + 1];
        char *name = flecs_asprintf("%.*s", id.end - id.start, code + id.start);
        ecs_strbuf_appendstrn(&out, code + cursor, src.tokens[i].start - cursor);
        box_template_write(&src, &out, i, last, name);
        ecs_os_free(name);
        cursor = src.tokens[last].end;
        i = last;
    }
    ecs_vec_fini_t(NULL, &tokens, ecs_script_token_t);
    ecs_vec_fini_t(NULL, &src.refs, box_template_ref_t);
    if (src.changed) {
        ecs_strbuf_appendstr(&out, code + cursor);
        return ecs_strbuf_get(&out);
    }
    ecs_strbuf_reset(&out);
    return NULL;
}

typedef struct box_script_input_t {
    char *file, *name, *code;
} box_script_input_t;

static char *box_script_path(const char *parent, const char *include)
{
    const char *sep = strrchr(parent, '/');
    size_t n = strlen(include);
    const char *ext = n >= 6 && !strcmp(include + n - 6, ".flecs") ? "" : ".flecs";
    return flecs_asprintf("%.*s%s%s", sep ? (int)(sep - parent + 1) : 0, parent, include, ext);
}

static void box_script_collect(ecs_world_t *w, ecs_vec_t *files, char *file, char *name, int depth)
{
    for (int i = 0; i < ecs_vec_count(files); i++) {
        if (!strcmp(file, ecs_vec_get_t(files, box_script_input_t, i)->file)) {
            ecs_os_free(file);
            ecs_os_free(name);
            return;
        }
    }
    int index = ecs_vec_count(files);
    char *text = box_file_read(file, 0, NULL);
    box_script_input_t input = { file, name, box_template_expand(text) };
    *ecs_vec_append_t(NULL, files, box_script_input_t) = input;
    if (text && depth < 32 && strstr(text, "include")) {
        ecs_script_eval_result_t result = { 0 };
        ecs_script_t *parsed = ecs_script_parse(w, name, text, NULL, &result);
        ecs_os_free(result.error);
        if (parsed) {
            ecs_script_decls_t decls = { 0 };
            ecs_script_decls_init(parsed, &decls);
            for (int i = 0; i < ecs_vec_count(&decls.includes); i++) {
                const char *inc = *ecs_vec_get_t(&decls.includes, char *, i);
                if (!strstr(inc, "..") && inc[0] != '/' && inc[0] != '\\' && !strchr(inc, ':')) {
                    box_script_collect(w, files, box_script_path(file, inc),
                        box_script_path(name, inc), depth + 1);
                }
            }
            ecs_script_decls_fini(&decls);
            ecs_script_free(parsed);
        }
    }
    ecs_os_free(text);
    int n = ecs_vec_count(files) - index - 1;
    box_script_input_t *at = ecs_vec_get_t(files, box_script_input_t, index);
    if (n) {
        memmove(at, at + 1, n * sizeof(*at));
        at[n] = input;
    }
}

ecs_entity_t box_script_load_file(ecs_world_t *w, ecs_entity_t e, const char *file)
{
    ecs_vec_t files = { 0 };
    box_script_collect(w, &files, ecs_os_strdup(file), ecs_get_path_w_sep(w, 0, e, "/", NULL), 0);
    box_script_input_t *input = ecs_vec_first(&files);
    int n = ecs_vec_count(&files), last = -1;
    for (int i = 0; i < n - 1; i++) {
        if (input[i].code) {
            last = i;
        }
    }
    for (int i = 0; i < n; i++) {
        if (i <= last || i == n - 1) {
            ecs_entity_t id =
                i == n - 1 ? e : ecs_new_from_path_w_sep(w, 0, input[i].name, "/", "/");
            if (i == n - 1 || !ecs_has(w, id, EcsScript)) {
                if (input[i].code) {
                    EcsScript *s = ecs_ensure(w, id, EcsScript);
                    ecs_os_strset(&s->filename, input[i].file);
                }
                ecs_script(w, { .entity = id, .filename = input[i].file, .code = input[i].code });
            }
        }
        ecs_os_free(input[i].file);
        ecs_os_free(input[i].name);
        ecs_os_free(input[i].code);
    }
    ecs_vec_fini_t(NULL, &files, box_script_input_t);
    return e;
}
