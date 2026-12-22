/**
 * @file std/reflect.c
 * @brief The functions of box.std.reflect: the kind, members and constants of a type, reading
 * and writing a member of a component by its path, and finding entities by name.
 *
 * A member path names a member as an expression does without the component: "x",
 * "shadows.enabled", "keys[2].value". An empty path is the whole component. A value member is
 * followed by the type it holds: "effect.value.f32".
 */

#include "std.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/** Longest name of a member in a member path */
#define BOX_STD_MEMBER_MAX (128)

/** Get the kind of a type as text.
 *
 * @param world The world
 * @param type The type
 * @return bool, int, float, string, entity, id, enum, bitmask, struct, array, vector, map,
 * value or opaque, an empty string for an entity that is not a type
 */
static const char* box_std_kind(
    const ecs_world_t *world,
    ecs_entity_t type)
{
    static const char *kinds[] = {
        "", "bitmask", "enum", "struct", "array", "vector", "opaque", "map", "value"
    };
    const EcsType *t = type && ecs_is_alive(world, type) ? ecs_get(world, type, EcsType) : NULL;
    const char *result = "";
    if (t && t->kind == EcsPrimitiveType) {
        const EcsPrimitive *p = ecs_get(world, type, EcsPrimitive);
        ecs_primitive_kind_t kind = p ? p->kind : 0;
        result = kind == EcsBool ? "bool" : kind == EcsString ? "string" :
            kind == EcsEntity ? "entity" : kind == EcsId ? "id" :
            kind == EcsF32 || kind == EcsF64 ? "float" : "int";
    } else if (t && t->kind <= EcsTypeKindLast) {
        result = kinds[t->kind];
    }

    return result;
}

/** Count the elements of the collection a cursor is on.
 *
 * @param cur The cursor
 * @return Elements of a vector or array, 0 for another value
 */
static int32_t box_std_count(
    ecs_meta_cursor_t *cur)
{
    const ecs_world_t *world = cur->world;
    ecs_entity_t type = ecs_meta_get_type(cur);
    const EcsArray *array = type ? ecs_get(world, type, EcsArray) : NULL;
    int32_t result = 0;
    if (type && ecs_has(world, type, EcsVector)) {
        result = ecs_vec_count(ecs_meta_get_ptr(cur));
    } else if (array) {
        result = array->count;
    } else if (ecs_meta_is_collection(cur)) {
        result = INT32_MAX;
    }

    return result;
}

/** What a walk through a value member found that is not in the value.
 *
 * A read walks on through a value that holds another type in a default value of the type the
 * path names, so the type of the member is known while the member has no value.
 */
typedef struct box_std_walk_t {
    bool write;        /**< A value that holds another type is made to hold the named type */
    bool unset;        /**< A value on the path holds another type than the path names */
    ecs_value_t tmp;   /**< The default value a read walks on in when unset */
} box_std_walk_t;

/** Find the type a member path names after a value member, as f32 in value.f32: a type by its
 * symbol or path, or a primitive of flecs.meta by its name.
 *
 * @param world The world
 * @param name The name
 * @return The type, 0 when there is none
 */
static ecs_entity_t box_std_value_type(
    const ecs_world_t *world,
    const char *name)
{
    ecs_entity_t result = ecs_lookup_symbol(world, name, true, true);
    if (!result) {
        result = ecs_lookup_child(world, ecs_lookup(world, "flecs.meta"), name);
    }

    return result && ecs_has(world, result, EcsType) ? result : 0;
}

/** Move a cursor from a value member into what it holds.
 *
 * @param cur The cursor, on the value member
 * @param name The type the path names
 * @param walk The state of the walk
 * @return 0 when the cursor moved
 */
static int box_std_walk_value(
    ecs_meta_cursor_t *cur,
    const char *name,
    box_std_walk_t *walk)
{
    const ecs_world_t *world = cur->world;
    ecs_entity_t type = box_std_value_type(world, name);
    ecs_value_t *v = ecs_meta_get_ptr(cur);
    int result = type && v ? 0 : -1;
    if (!result && v->type != type && walk->write) {
        ecs_value_t held = ecs_value_new(world, type);
        ecs_value_fini(world, v);
        *v = held;
    } else if (!result && (v->type != type || !v->ptr) && !walk->unset) {
        walk->unset = true;
        walk->tmp = ecs_value_new(world, type);
        v = &walk->tmp;
    } else if (!result && walk->unset) {
        result = -1;
    }

    if (!result) {
        *cur = ecs_meta_cursor(world, type, v->ptr);
    }

    return result;
}

/** Move a cursor to a member by its path. A value member is followed by the type it holds, as
 * in value.f32.
 *
 * @param cur The cursor, on the value of a component
 * @param path The member path
 * @param walk The state of the walk
 * @return 0 when the member was found
 */
static int box_std_walk(
    ecs_meta_cursor_t *cur,
    const char *path,
    box_std_walk_t *walk)
{
    int result = 0;
    char name[BOX_STD_MEMBER_MAX];
    while (!result && path[0]) {
        size_t len = strcspn(path, ".[");
        const EcsType *at = ecs_get(cur->world, ecs_meta_get_type(cur), EcsType);
        if (len >= sizeof(name)) {
            result = -1;
        } else if (len) {
            memcpy(name, path, len);
            name[len] = '\0';
            result = at && at->kind == EcsValueType ? box_std_walk_value(cur, name, walk) :
                ecs_meta_push(cur) || ecs_meta_try_member(cur, name);
        }

        path += len;
        while (!result && path[0] == '[') {
            char *end = NULL;
            long index = strtol(path + 1, &end, 10);
            int32_t count = box_std_count(cur);
            result = end[0] != ']' || index < 0 || (count && index >= count) ||
                ecs_meta_push(cur) || (!count && !ecs_meta_is_collection(cur)) ||
                ecs_meta_elem(cur, (int32_t)index);
            path = result ? path : end + 1;
        }

        if (!result && path[0] == '.') {
            path ++;
        } else if (!result && path[0]) {
            result = -1;
        }
    }

    return result;
}

/** Find a member of a value of a component.
 *
 * @param world The world
 * @param component The type of the component
 * @param ptr The value of the component
 * @param path The member path
 * @param write The member is written: a value member on the path is made to hold the type the
 * path names
 * @param type Receives the type of the member
 * @return The member, NULL when the component has no such member or a value member on the path
 * holds another type
 */
static void* box_std_member_of(
    ecs_world_t *world,
    ecs_entity_t component,
    void *ptr,
    const char *path,
    bool write,
    ecs_entity_t *type)
{
    box_std_walk_t walk = { .write = write };
    void *result = NULL;
    if (ptr && ecs_has(world, component, EcsType)) {
        ecs_meta_cursor_t cur = ecs_meta_cursor(world, component, ptr);
        int level = ecs_log_set_level(-4);
        if (!box_std_walk(&cur, path, &walk)) {
            result = walk.unset ? NULL : ecs_meta_get_ptr(&cur);
            type[0] = ecs_meta_get_type(&cur);
        }

        ecs_log_set_level(level);
    }

    ecs_value_fini(world, &walk.tmp);

    return result;
}

/** Get the type of a component an entity has.
 *
 * @param world The world
 * @param argv The entity and the component
 * @return The type, 0 when the entity does not have the component or it has no value
 */
static ecs_entity_t box_std_component(
    ecs_world_t *world,
    const ecs_value_t *argv)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    ecs_entity_t component = id && e && ecs_is_alive(world, e) && ecs_id_is_valid(world, id) ?
        ecs_get_typeid(world, id) : 0;

    return component && ecs_has_id(world, e, id) ? component : 0;
}

/** Find a member of a component of an entity to read it.
 *
 * @param world The world
 * @param argv The entity, the component and the member path
 * @param type Receives the type of the member
 * @return The member, NULL when the entity does not have the component or it has no such member
 */
static const void* box_std_member(
    ecs_world_t *world,
    const ecs_value_t *argv,
    ecs_entity_t *type)
{
    ecs_entity_t component = box_std_component(world, argv);
    const void *ptr = component ?
        ecs_get_id(world, *(ecs_entity_t*)argv[0].ptr, *(ecs_id_t*)argv[1].ptr) : NULL;

    return box_std_member_of(
        world, component, ECS_CONST_CAST(void*, ptr), box_std_arg_str(argv, 2), false, type);
}

/** The reflect.kind function: the kind of a type.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The type
 * @param result Receives the kind
 */
static void box_std_reflect_kind(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(char**)result->ptr = ecs_os_strdup(box_std_kind(ctx->world, *(ecs_entity_t*)argv[0].ptr));
}

/** The reflect.members function: the members of a struct type in the order of the type.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The type
 * @param result Receives the members
 */
static void box_std_reflect_members(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t type = *(ecs_entity_t*)argv[0].ptr;
    const EcsStruct *st = type && ecs_is_alive(world, type) ?
        ecs_get(world, type, EcsStruct) : NULL;
    const ecs_member_t *members = st ? ecs_vec_first(&st->members) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
    (void)argc;
    for (i = 0; i < count; i ++) {
        StdField *field = ecs_vec_append_t(NULL, result->ptr, StdField);
        field->name = ecs_os_strdup(members[i].name);
        field->type = members[i].type;
        field->kind = ecs_os_strdup(box_std_kind(world, members[i].type));
        field->count = members[i].count;
        field->min = members[i].range.min;
        field->max = members[i].range.max;
        field->ranged = field->min != field->max;
    }
}

/** The reflect.constants function: the names of the constants of an enum or bitmask type in
 * the order they were registered.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The type
 * @param result Receives the names
 */
static void box_std_reflect_constants(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t type = *(ecs_entity_t*)argv[0].ptr;
    const EcsConstants *cs = type && ecs_is_alive(world, type) ?
        ecs_get(world, type, EcsConstants) : NULL;
    const ecs_enum_constant_t *constants = cs ? ecs_vec_first(&cs->ordered_constants) : NULL;
    int32_t i, count = cs ? ecs_vec_count(&cs->ordered_constants) : 0;
    (void)argc;
    for (i = 0; i < count; i ++) {
        *ecs_vec_append_t(NULL, result->ptr, char*) = ecs_os_strdup(constants[i].name);
    }
}

/** Report the component a reflect function reads to a reactive script: its value and whether
 * the entity has it.
 *
 * @param ctx The call context
 * @param argv The entity and the component
 */
static void box_std_read_component(
    const ecs_function_ctx_t *ctx,
    const ecs_value_t *argv)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    if (e && id && ecs_is_alive(ctx->world, e) && ecs_id_is_valid(ctx->world, id)) {
        ecs_function_read(ctx, e, id);
        ecs_function_read_has(ctx, e, id);
    }
}

/** The reflect.type function: the type of a member of a component of an entity.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component and the member path
 * @param result Receives the type, 0 without the member
 */
static void box_std_reflect_type(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t type = 0;
    (void)argc;
    box_std_member(ctx->world, argv, &type);
    *(ecs_entity_t*)result->ptr = type;
}

/** A value as reflect.get reads it: a string as its text, an entity as its path, any other
 * value as a script expression.
 *
 * @param world The world
 * @param type The type of the value
 * @param ptr The value, NULL for none
 * @return The text, empty for no value
 */
static char* box_std_value_text(
    ecs_world_t *world,
    ecs_entity_t type,
    const void *ptr)
{
    char *text = NULL;
    if (ptr && type == ecs_id(ecs_string_t)) {
        const char *str = *(char*const*)ptr;
        text = ecs_os_strdup(str ? str : "");
    } else if (ptr && type == ecs_id(ecs_entity_t)) {
        ecs_entity_t value = *(const ecs_entity_t*)ptr;
        text = value && ecs_is_alive(world, value) ? ecs_get_path(world, value) : NULL;
    } else if (ptr) {
        text = ecs_ptr_to_expr(world, type, ptr);
    }

    return text ? text : ecs_os_strdup("");
}

/** The reflect.get function: the value of a member of a component of an entity as text. A
 * string reads as its text, an entity as its path, any other value as a script expression.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component and the member path
 * @param result Receives the text, empty without the member
 */
static void box_std_reflect_get(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t type = 0;
    const void *ptr = box_std_member(world, argv, &type);
    (void)argc;
    box_std_read_component(ctx, argv);
    *(char**)result->ptr = box_std_value_text(world, type, ptr);
}

/** The reflect.default function: the value of a member of a component that the component
 * has when it is added, as reflect.get reads it.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The component and the member path
 * @param result Receives the text, empty without the member
 */
static void box_std_reflect_default(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_id_t id = *(ecs_id_t*)argv[0].ptr;
    ecs_entity_t component = id && ecs_id_is_valid(world, id) ? ecs_get_typeid(world, id) : 0;
    void *value = component && ecs_has(world, component, EcsType) ?
        ecs_ptr_new(world, component) : NULL;
    ecs_entity_t type = 0;
    const void *ptr = box_std_member_of(
        world, component, value, box_std_arg_str(argv, 1), false, &type);
    (void)argc;
    *(char**)result->ptr = box_std_value_text(world, type, ptr);
    if (value) {
        ecs_ptr_free(world, component, value);
    }
}

/** A place in a script where a value is written: the script and the entity in whose scope its
 * identifiers resolve, 0 for the root of the script. */
typedef struct box_std_at_t {
    const ecs_script_t *script; /**< The script, NULL when no script writes the value */
    ecs_entity_t scope;         /**< The entity in whose scope the identifiers resolve */
    int32_t offset;             /**< Where in the code the value is written, -1 when unknown */
} box_std_at_t;

/** Find where a script writes the values of an entity: in the statement of the script that
 * declares the entity or its nearest declared ancestor, in the scope of the entity. A singleton
 * is written in a $ scope of a script that sets it, a script entity in the root of its script.
 *
 * @param world The world
 * @param e The entity
 * @param id The component of a singleton when e is that component, else 0
 * @return The place, with no script when no script declares the entity
 */
static box_std_at_t box_std_script_at(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_id_t id)
{
    box_std_at_t at = { .scope = e };
    ecs_entity_t c = id && ECS_IS_PAIR(id) ? ecs_pair_first(world, id) : (ecs_entity_t)id;
    const EcsScript *own = e && ecs_is_alive(world, e) ? ecs_get(world, e, EcsScript) : NULL;
    if (own && own->script && !own->template_) {
        at.script = own->script;
        at.scope = 0;
    } else if (e && e == c) {
        at.scope = 0;
        ecs_iter_t it = ecs_each(world, EcsScript);
        while (!at.script && ecs_each_next(&it)) {
            EcsScript *s = ecs_field(&it, EcsScript, 0);
            int32_t i;
            for (i = 0; i < it.count && !at.script; i ++) {
                if (!s[i].template_ && s[i].script &&
                    ecs_script_component_source(s[i].script, EcsVariable, id, NULL))
                {
                    at.script = s[i].script;
                }
            }
        }

        if (at.script) {
            ecs_iter_fini(&it);
        }
    }

    ecs_entity_t a;
    for (a = at.scope; a && ecs_is_alive(world, a) && !at.script;
        a = ecs_get_target(world, a, EcsChildOf, 0))
    {
        ecs_entity_t owner = ecs_script_entity_owner(world, a);
        const EcsScript *s = owner ? ecs_get(world, owner, EcsScript) : NULL;
        at.script = s ? s->script : NULL;
    }

    ecs_script_component_source_t value = {0};
    ecs_script_source_t stmt = {0};
    at.offset = -1;
    if (at.script && id && ecs_script_component_source(
        at.script, at.scope ? at.scope : EcsVariable, id, &value) && value.offset)
    {
        at.offset = value.offset;
    }

    for (a = at.scope; at.script && at.offset == -1 && a && ecs_is_alive(world, a);
        a = ecs_get_target(world, a, EcsChildOf, 0))
    {
        if (ecs_script_entity_source(at.script, a, &stmt)) {
            at.offset = stmt.offset + stmt.length;
        }
    }

    return at;
}

/** The identifier of an id where a script writes it: the shortest identifier that resolves to
 * the id there, or its path when the script declares the entity of the id after that place, as
 * the script does not know a name it declares later.
 *
 * @param world The world
 * @param at Where the id is written
 * @param id The id
 * @return The identifier, to free
 */
static char* box_std_ident_at(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_id_t id)
{
    ecs_script_source_t decl = {0};
    bool late = at->offset != -1 && !ECS_IS_PAIR(id) &&
        ecs_script_entity_source(at->script, (ecs_entity_t)id, &decl) &&
        !decl.template_ && decl.offset > at->offset;

    return late ? ecs_id_str(world, id) : ecs_script_id_str(at->script, at->scope, id);
}

/** Resolve an identifier as the script resolves it where a value is written, see
 * box_std_script_at.
 *
 * @param world The world
 * @param name The identifier
 * @param ctx The place, a box_std_at_t
 * @return The entity, 0 when the identifier does not resolve
 */
static ecs_entity_t box_std_lookup_at(
    const ecs_world_t *world,
    const char *name,
    void *ctx)
{
    const box_std_at_t *at = ctx;
    (void)world;

    return ecs_script_lookup(at->script, at->scope, name);
}

/** Append a value as a script expression: a string quoted, "" for none, a string of more
 * lines without a backtick or backslash between backticks as it is, an entity by its path or 0,
 * any other value as ecs_ptr_to_expr writes it.
 *
 * Where a script writes the value, an entity is the shortest identifier that resolves to it.
 *
 * @param world The world
 * @param at Where the value is written, NULL for paths
 * @param buf The buffer
 * @param type The type of the value
 * @param ptr The value
 */
static void box_std_expr(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_strbuf_t *buf,
    ecs_entity_t type,
    const void *ptr)
{
    if (type == ecs_id(ecs_entity_t)) {
        ecs_entity_t value = *(const ecs_entity_t*)ptr;
        if (value && ecs_is_alive(world, value)) {
            char *path = at && at->script ? box_std_ident_at(world, at, value) :
                ecs_get_path(world, value);
            ecs_strbuf_appendstr(buf, path);
            ecs_os_free(path);
        } else {
            ecs_strbuf_appendlit(buf, "0");
        }
    } else if (type == ecs_id(ecs_string_t) && !*(char*const*)ptr) {
        ecs_strbuf_appendlit(buf, "\"\"");
    } else if (type == ecs_id(ecs_string_t) && strchr(*(char*const*)ptr, '\n') &&
        !strchr(*(char*const*)ptr, '`') && !strchr(*(char*const*)ptr, '\\'))
    {
        ecs_strbuf_appendch(buf, '`');
        ecs_strbuf_appendstr(buf, *(char*const*)ptr);
        ecs_strbuf_appendch(buf, '`');
    } else {
        ecs_ptr_to_expr_buf(world, type, ptr, buf);
    }
}

/** Whether two values of a type write the same script expression.
 *
 * @param world The world
 * @param type The type of the values
 * @param a The first value
 * @param b The second value
 * @return Whether the expressions are the same
 */
static bool box_std_same(
    ecs_world_t *world,
    ecs_entity_t type,
    const void *a,
    const void *b)
{
    ecs_strbuf_t abuf = ECS_STRBUF_INIT, bbuf = ECS_STRBUF_INIT;
    box_std_expr(world, NULL, &abuf, type, a);
    box_std_expr(world, NULL, &bbuf, type, b);
    char *astr = ecs_strbuf_get(&abuf), *bstr = ecs_strbuf_get(&bbuf);
    bool result = !strcmp(astr ? astr : "", bstr ? bstr : "");
    ecs_os_free(astr);
    ecs_os_free(bstr);

    return result;
}

static void box_std_changed_append(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_strbuf_t *buf,
    ecs_entity_t type,
    const void *ptr,
    const void *def);

/** Append the entries of a map, each value against the value of its type as it is constructed.
 *
 * @param world The world
 * @param at Where the map is written
 * @param buf The buffer
 * @param m The type of the map
 * @param ptr The map
 */
static void box_std_changed_map(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_strbuf_t *buf,
    const EcsMap *m,
    const ecs_map_t *ptr)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, m->type);
    void *def = ti ? ecs_ptr_new(world, m->type) : NULL;
    ecs_map_iter_t it = ecs_map_iter(ptr);
    bool first = true;
    ecs_strbuf_appendch(buf, '[');
    while (def && ecs_map_next(&it)) {
        ecs_map_key_t key = ecs_map_key(&it);
        const void *value = ti->size > ECS_SIZEOF(ecs_map_val_t) ?
            ecs_map_ptr(&it) : (const void*)&it.res[1];
        if (!first) {
            ecs_strbuf_appendlit(buf, ", ");
        }

        box_std_expr(world, at, buf, m->key_type, &key);
        ecs_strbuf_appendlit(buf, ": ");
        box_std_changed_append(world, at, buf, m->type, value, def);
        first = false;
    }

    ecs_strbuf_appendch(buf, ']');
    if (def) {
        ecs_ptr_free(world, m->type, def);
    }
}

/** Append the elements of a list, each against the value it has by default.
 *
 * @param world The world
 * @param at Where the list is written
 * @param buf The buffer
 * @param type The type of the elements
 * @param ptr The first element
 * @param def The first default element, NULL for elements of the type as it is constructed
 * @param count The number of elements
 */
static void box_std_changed_list(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_strbuf_t *buf,
    ecs_entity_t type,
    const void *ptr,
    const void *def,
    int32_t count)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, type);
    void *elem_def = def ? NULL : ecs_ptr_new(world, type);
    int32_t i;
    ecs_strbuf_appendch(buf, '[');
    for (i = 0; i < count && ti; i ++) {
        if (i) {
            ecs_strbuf_appendlit(buf, ", ");
        }

        box_std_changed_append(world, at, buf, type, ECS_ELEM(ptr, ti->size, i),
            def ? ECS_ELEM(def, ti->size, i) : elem_def);
    }

    ecs_strbuf_appendch(buf, ']');
    if (elem_def) {
        ecs_ptr_free(world, type, elem_def);
    }
}

/** Append a value as the script expression the editor writes for it: a struct with only the
 * members that differ from their default, a list with its elements written the same way, any
 * other value as box_std_expr writes it.
 *
 * @param world The world
 * @param at Where the value is written
 * @param buf The buffer
 * @param type The type of the value
 * @param ptr The value
 * @param def The value the type has by default
 */
static void box_std_changed_append(
    ecs_world_t *world,
    const box_std_at_t *at,
    ecs_strbuf_t *buf,
    ecs_entity_t type,
    const void *ptr,
    const void *def)
{
    const EcsType *t = ecs_get(world, type, EcsType);
    if (t && t->kind == EcsStructType) {
        const EcsStruct *st = ecs_get(world, type, EcsStruct);
        const ecs_member_t *members = ecs_vec_first(&st->members);
        int32_t i, count = ecs_vec_count(&st->members);
        bool first = true;
        ecs_strbuf_appendch(buf, '{');
        for (i = 0; i < count; i ++) {
            const ecs_member_t *m = &members[i];
            const void *mptr = ECS_OFFSET(ptr, m->offset);
            const void *mdef = ECS_OFFSET(def, m->offset);
            const ecs_type_info_t *ti = ecs_get_type_info(world, m->type);
            int32_t n, elems = m->count ? m->count : 1;
            bool same = ti != NULL;
            for (n = 0; n < elems && same; n ++) {
                same = box_std_same(world, m->type, ECS_ELEM(mptr, ti->size, n),
                    ECS_ELEM(mdef, ti->size, n));
            }

            if (same) {
                continue;
            }

            if (!first) {
                ecs_strbuf_appendlit(buf, ", ");
            }

            ecs_strbuf_appendstr(buf, m->name);
            ecs_strbuf_appendlit(buf, ": ");
            if (m->count > 1) {
                box_std_changed_list(world, at, buf, m->type, mptr, mdef, m->count);
            } else {
                box_std_changed_append(world, at, buf, m->type, mptr, mdef);
            }

            first = false;
        }

        ecs_strbuf_appendch(buf, '}');
    } else if (t && t->kind == EcsVectorType) {
        const EcsVector *v = ecs_get(world, type, EcsVector);
        const ecs_vec_t *vec = ptr;
        box_std_changed_list(world, at, buf, v->type, vec->array, NULL, vec->count);
    } else if (t && t->kind == EcsArrayType) {
        const EcsArray *a = ecs_get(world, type, EcsArray);
        box_std_changed_list(world, at, buf, a->type, ptr, def, a->count);
    } else if (t && t->kind == EcsMapType) {
        box_std_changed_map(world, at, buf, ecs_get(world, type, EcsMap), ptr);
    } else {
        box_std_expr(world, at, buf, type, ptr);
    }
}

/** The number of elements of the member a path ends at: the count of an array member of a
 * struct, 1 for any other member.
 *
 * @param world The world
 * @param component The component
 * @param ptr The value of the component
 * @param path The member path
 * @return The number of elements
 */
static int32_t box_std_member_count(
    ecs_world_t *world,
    ecs_entity_t component,
    void *ptr,
    const char *path)
{
    const char *dot = strrchr(path, '.');
    const char *name = dot ? dot + 1 : path;
    ecs_entity_t parent = name[0] && !strchr(name, ']') ? component : 0;
    if (parent && dot) {
        char *parent_path = ecs_os_strdup(path);
        parent_path[dot - path] = '\0';
        parent = 0;
        box_std_member_of(world, component, ptr, parent_path, false, &parent);
        ecs_os_free(parent_path);
    }

    const EcsStruct *st = parent ? ecs_get(world, parent, EcsStruct) : NULL;
    const ecs_member_t *members = st ? ecs_vec_first(&st->members) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0, result = 1;
    for (i = 0; i < count; i ++) {
        if (!strcmp(members[i].name, name) && members[i].count > 1) {
            result = members[i].count;
        }
    }

    return result;
}

/** The reflect.changed function: the script expression the editor writes for a member of a
 * component of an entity, the whole component for an empty member.
 *
 * A struct holds only the members that differ from the value the component has when it is
 * added, and the elements of a vector each only what differs from a new element of its type.
 * A string is quoted and an entity is written as box_std_expr writes it, 0 for none.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component and the member path
 * @param result Receives the text, empty without the member
 */
static void box_std_reflect_changed(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t component = box_std_component(world, argv);
    ecs_entity_t type = 0, def_type = 0;
    const void *ptr = box_std_member(world, argv, &type);
    void *value = ptr && ecs_has(world, component, EcsType) ?
        ecs_ptr_new(world, component) : NULL;
    const void *def = box_std_member_of(
        world, component, value, box_std_arg_str(argv, 2), false, &def_type);
    void *fresh = ptr && (!def || def_type != type) ? ecs_ptr_new(world, type) : NULL;
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    (void)argc;
    box_std_read_component(ctx, argv);
    int32_t count = ptr ? box_std_member_count(world, component,
        ECS_CONST_CAST(void*, ecs_get_id(world, *(ecs_entity_t*)argv[0].ptr,
            *(ecs_id_t*)argv[1].ptr)),
        box_std_arg_str(argv, 2)) : 1;
    box_std_at_t at = box_std_script_at(world, *(ecs_entity_t*)argv[0].ptr,
        *(ecs_id_t*)argv[1].ptr);
    if (ptr && count > 1) {
        box_std_changed_list(world, &at, &buf, type, ptr, fresh ? NULL : def, count);
    } else if (ptr) {
        box_std_changed_append(world, &at, &buf, type, ptr, fresh ? fresh : def);
    }

    *(char**)result->ptr = ecs_strbuf_get(&buf);
    if (!*(char**)result->ptr) {
        *(char**)result->ptr = ecs_os_strdup("");
    }

    if (fresh) {
        ecs_ptr_free(world, type, fresh);
    }

    if (value) {
        ecs_ptr_free(world, component, value);
    }
}

/** Set the elements of an array a member holds inline, as float extent[2], from a text of
 * elements in brackets: each is an expression, elements the text leaves out become 0.
 *
 * @param world The world
 * @param component The type of the component
 * @param value The value of the component
 * @param path The member path
 * @param text The text, [a, b]
 * @param desc The description of the evaluation, without the expression
 * @return Whether the elements were set, false when the member is no inline array or the text
 * has more elements than it
 */
static bool box_std_set_elements(
    ecs_world_t *world,
    ecs_entity_t component,
    void *value,
    const char *path,
    const char *text,
    ecs_expr_eval_desc_t *desc)
{
    ecs_meta_cursor_t cur = ecs_meta_cursor(world, component, value);
    box_std_walk_t walk = { .write = true };
    int32_t end = (int32_t)strlen(text) - 1, depth = 0, start = 1, i, n = 0;
    bool result = true, quoted = false;
    int level = ecs_log_set_level(-4);
    while (end > 0 && isspace((unsigned char)text[end])) {
        end --;
    }

    result = end > 0 && text[end] == ']' && !box_std_walk(&cur, path, &walk) &&
        !ecs_meta_push(&cur);
    for (i = 1; result && i <= end; i ++) {
        char ch = text[i];
        quoted ^= ch == '"';
        if (!quoted && depth == 0 && (ch == ',' || i == end)) {
            char *elem = flecs_asprintf("%.*s", i - start, &text[start]);
            if (elem[strspn(elem, " \t\r\n")]) {
                ecs_expr_eval_desc_t d = *desc;
                d.expr = elem;
                result = !ecs_meta_elem(&cur, n) && ecs_expr_run(world, elem, &(ecs_value_t){
                    .type = ecs_meta_get_type(&cur), .ptr = ecs_meta_get_ptr(&cur) }, &d);
                n ++;
            }

            ecs_os_free(elem);
            start = i + 1;
        } else if (!quoted) {
            depth += ch == '{' || ch == '[' || ch == '(';
            depth -= ch == '}' || ch == ']' || ch == ')';
            result = depth >= 0;
        }
    }

    while (result && !ecs_meta_elem(&cur, n)) {
        ecs_value_t zero = ecs_value_new(world, ecs_meta_get_type(&cur));
        ecs_value_t dst = { .type = zero.type, .ptr = ecs_meta_get_ptr(&cur) };
        ecs_value_copy(world, &dst, &zero);
        ecs_value_fini(world, &zero);
        n ++;
    }

    ecs_log_set_level(level);
    ecs_value_fini(world, &walk.tmp);

    return result;
}

/** The reflect.set function: assign a member of a component of an entity from text. The
 * component is set as a whole, so that its hooks and observers see the change. A string takes
 * the text as it is, any other member parses it as a script expression.
 *
 * The identifiers of the expression resolve as they do where a script writes the value, see
 * box_std_script_at.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component, the member path and the text
 * @param result Receives whether the member was assigned
 */
static void box_std_reflect_set(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    ecs_entity_t component = box_std_component(world, argv);
    const ecs_type_info_t *ti = component ? ecs_get_type_info(world, component) : NULL;
    const void *current = ti ? ecs_get_id(world, e, id) : NULL;
    void *value = current ? ecs_ptr_new(world, component) : NULL;
    const char *text = box_std_arg_str(argv, 3);
    ecs_entity_t type = 0;
    void *ptr = NULL;
    bool ok = false;
    (void)argc;
    if (value) {
        ecs_ptr_copy(world, component, value, current);
        ptr = box_std_member_of(world, component, value, box_std_arg_str(argv, 2), true, &type);
    }

    if (ptr && type == ecs_id(ecs_string_t)) {
        ecs_os_free(*(char**)ptr);
        *(char**)ptr = ecs_os_strdup(text);
        ok = true;
    } else if (ptr) {
        box_std_at_t at = box_std_script_at(world, e, id);
        ecs_expr_eval_desc_t desc = {
            .name = "reflect.set", .expr = text,
            .lookup_action = at.script ? box_std_lookup_at : NULL, .lookup_ctx = &at
        };
        const EcsType *kind = ecs_get(world, type, EcsType);
        bool inline_list = text[strspn(text, " \t\n")] == '[' &&
            (!kind || (kind->kind != EcsArrayType && kind->kind != EcsVectorType));
        ok = inline_list ? box_std_set_elements(world, component, value,
                box_std_arg_str(argv, 2), text + strspn(text, " \t\n"), &desc) :
            ecs_expr_run(world, text, &(ecs_value_t){ .type = type, .ptr = ptr }, &desc) != NULL;
    }

    if (ok) {
        ecs_set_id(world, e, id, (size_t)ti->size, value);
    }

    if (value) {
        ecs_ptr_free(world, component, value);
    }

    *(bool*)result->ptr = ok;
}

/** The reflect.count function: the elements of a vector or array member of a component.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, the component and the member path
 * @param result Receives the count, 0 without the member or for another value
 */
static void box_std_reflect_count(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t type = 0;
    const void *ptr = box_std_member(world, argv, &type);
    const EcsArray *array = ptr && type ? ecs_get(world, type, EcsArray) : NULL;
    (void)argc;
    box_std_read_component(ctx, argv);
    if (ptr && ecs_has(world, type, EcsVector)) {
        *(int32_t*)result->ptr = ecs_vec_count(ptr);
    } else if (array) {
        *(int32_t*)result->ptr = array->count;
    }
}

/** Find whether a name contains a text, ignoring case.
 *
 * @param name The name
 * @param text The text
 * @return Whether the name contains the text
 */
static bool box_std_name_contains(
    const char *name,
    const char *text)
{
    bool result = !text[0];
    const char *at;
    for (at = name; at[0] && !result; at ++) {
        int32_t i = 0;
        while (text[i] && at[i] &&
            tolower((unsigned char)at[i]) == tolower((unsigned char)text[i]))
        {
            i ++;
        }

        result = !text[i];
    }

    return result;
}

/** The reflect.find function: the entities a query matches whose name contains a text, ignoring
 * case, in the order of the query and at most limit of them. A reactive script calls it again
 * when the entities the query matches change or one of them is renamed.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The query expression, the text and the limit
 * @param result Receives the entities
 */
static void box_std_reflect_find(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const char *expr = box_std_arg_str(argv, 0);
    const char *text = box_std_arg_str(argv, 1);
    int32_t limit = *(int32_t*)argv[2].ptr;
    ecs_vec_t *found = result->ptr;
    ecs_query_t *q = limit > 0 ? ecs_query(world, {
        .expr = expr, .cache_kind = EcsQueryCacheNone }) : NULL;
    (void)argc;
    if (q) {
        ecs_function_read_query(ctx, expr);
        ecs_iter_t it = ecs_query_iter(world, q);
        while (ecs_vec_count(found) < limit && ecs_query_next(&it)) {
            int32_t i;
            for (i = 0; i < it.count && ecs_vec_count(found) < limit; i ++) {
                ecs_function_read(ctx, it.entities[i], ecs_pair_t(EcsIdentifier, EcsName));
                const char *name = ecs_get_name(world, it.entities[i]);
                if (name && box_std_name_contains(name, text)) {
                    ecs_vec_append_t(NULL, found, ecs_entity_t)[0] = it.entities[i];
                }
            }
        }

        if (ecs_vec_count(found) == limit) {
            ecs_iter_fini(&it);
        }

        ecs_query_fini(q);
    }
}

/** Get the parent of an entity and report it to a reactive script.
 *
 * @param ctx The call context
 * @param e The entity
 * @return The parent
 */
static ecs_entity_t box_std_read_parent(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e)
{
    ecs_function_read_has(ctx, e, ecs_childof(EcsWildcard));
    ecs_function_read(ctx, e, ecs_id(EcsParent));

    return ecs_get_parent(ctx->world, e);
}

/** The reflect.ancestors function: the parents of entities and their parents up to the root, each
 * once, in the order they are found. A reactive script calls it again when one of the entities or
 * ancestors gets another parent.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entities
 * @param result Receives the ancestors
 */
static void box_std_reflect_ancestors(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const ecs_vec_t *entities = argv[0].ptr;
    const ecs_entity_t *list = ecs_vec_first(entities);
    ecs_vec_t *found = result->ptr;
    ecs_map_t seen;
    int32_t i, count = ecs_vec_count(entities);
    (void)argc;
    ecs_map_init(&seen, NULL);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = list[i] && ecs_is_alive(world, list[i]) ? list[i] : 0;
        ecs_entity_t p = e ? box_std_read_parent(ctx, e) : 0;
        while (p && !ecs_map_get(&seen, p)) {
            ecs_map_insert(&seen, p, 1);
            ecs_vec_append_t(NULL, found, ecs_entity_t)[0] = p;
            p = box_std_read_parent(ctx, p);
        }
    }

    ecs_map_fini(&seen);
}

/** A child as reflect.children orders it */
typedef struct box_std_child_t {
    ecs_entity_t e;      /**< The child */
    ecs_entity_t script; /**< The script that declares it, 0 when no script does */
    int64_t rank;        /**< Its place among ordered children, else the offset of its statement */
    int32_t group;       /**< 0 for an ordered child, 1 for a declared one, 2 for the others */
} box_std_child_t;

/** Compare two children by their place in the hierarchy.
 *
 * @param ptr_a The first child
 * @param ptr_b The second child
 * @return Less than zero when the first comes first, more than zero when the second does
 */
static int box_std_child_compare(
    const void *ptr_a,
    const void *ptr_b)
{
    const box_std_child_t *a = ptr_a, *b = ptr_b;
    int result = (a->group > b->group) - (a->group < b->group);
    if (!result) {
        result = (a->script > b->script) - (a->script < b->script);
    }

    if (!result) {
        result = (a->rank > b->rank) - (a->rank < b->rank);
    }

    if (!result) {
        result = (a->e > b->e) - (a->e < b->e);
    }

    return result;
}

/** Find the place of a child in the hierarchy: its place among the children of a parent with
 * OrderedChildren, else the statement of the script that declares it.
 *
 * @param ctx The call context
 * @param order The places of the children of a parent with OrderedChildren, NULL for another
 * @param child Receives the place
 */
static void box_std_child_place(
    const ecs_function_ctx_t *ctx,
    const ecs_map_t *order,
    box_std_child_t *child)
{
    ecs_world_t *world = ctx->world;
    const ecs_map_val_t *at = order ? ecs_map_get(order, child->e) : NULL;
    ecs_entity_t made_by = at ? 0 : ecs_get_target(world, child->e, ecs_id(EcsScript), 0);
    ecs_entity_t script = at ? 0 : ecs_script_entity_owner(world, child->e);
    const EcsScript *s = script ? ecs_get(world, script, EcsScript) : NULL;
    ecs_script_source_t src;
    child->group = 2;
    if (made_by) {
        ecs_function_read(ctx, made_by, ecs_id(EcsScript));
    }

    if (script) {
        ecs_function_read(ctx, script, ecs_id(EcsScript));
    }

    if (at) {
        child->group = 0;
        child->rank = (int64_t)at[0];
    } else if (s && s->script && ecs_script_entity_source(s->script, child->e, &src)) {
        child->group = 1;
        child->script = script;
        child->rank = src.offset;
    }
}

/** The reflect.children function: the children of a parent a query matches, for parent 0 the
 * entities at the root. The children of a parent with OrderedChildren come in that order, other
 * entities in the order their scripts declare them, then the entities no script declares by id.
 *
 * A reactive script calls it again when the entities the query matches change, the parent gets
 * or loses OrderedChildren or a script that made or declares one of them is updated.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The parent and the terms of the query besides the parent
 * @param result Receives the children
 */
static void box_std_reflect_children(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t parent = *(ecs_entity_t*)argv[0].ptr;
    const char *terms = box_std_arg_str(argv, 1);
    const char *sep = terms[0] ? ", " : "";
    ecs_vec_t *found = result->ptr;
    char *expr = parent ?
        flecs_asprintf("(flecs.core.ChildOf, #%u)%s%s", (uint32_t)parent, sep, terms) :
        flecs_asprintf("!(flecs.core.ChildOf, *)%s%s", sep, terms);
    ecs_query_t *q = !parent || ecs_is_alive(world, parent) ? ecs_query(world, {
        .expr = expr, .cache_kind = EcsQueryCacheNone }) : NULL;
    bool ordered = false;
    ecs_vec_t children;
    ecs_map_t order;
    int32_t i, count;
    (void)argc;
    ecs_vec_init_t(NULL, &children, box_std_child_t, 0);
    ecs_map_init(&order, NULL);
    if (q) {
        ecs_function_read_query(ctx, expr);
        if (parent) {
            ecs_function_read_has(ctx, parent, EcsOrderedChildren);
            ordered = ecs_has_id(world, parent, EcsOrderedChildren);
        }

        if (ordered) {
            ecs_entities_t list = ecs_get_ordered_children(world, parent);
            for (i = 0; i < list.count; i ++) {
                ecs_map_insert(&order, list.ids[i], (ecs_map_val_t)i);
            }
        }

        ecs_iter_t it = ecs_query_iter(world, q);
        while (ecs_query_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                box_std_child_t *child = ecs_vec_append_t(NULL, &children, box_std_child_t);
                *child = (box_std_child_t){ .e = it.entities[i] };
                box_std_child_place(ctx, ordered ? &order : NULL, child);
            }
        }

        ecs_query_fini(q);
    }

    count = ecs_vec_count(&children);
    box_std_child_t *list = ecs_vec_first(&children);
    if (count > 1) {
        qsort(list, (size_t)count, sizeof(box_std_child_t), box_std_child_compare);
    }

    for (i = 0; i < count; i ++) {
        ecs_vec_append_t(NULL, found, ecs_entity_t)[0] = list[i].e;
    }

    ecs_map_fini(&order);
    ecs_vec_fini_t(NULL, &children, box_std_child_t);
    ecs_os_free(expr);
}

/** The reflect.alive function: whether an entity exists.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives whether it is alive
 */
static void box_std_reflect_alive(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    (void)argc;
    *(bool*)result->ptr = e && ecs_is_alive(ctx->world, e);
    if (*(bool*)result->ptr) {
        ecs_function_read_has(ctx, e, EcsWildcard);
    }
}

/** Report the name and the parent of an entity and of each of its ancestors as read, so a
 * reactive call is evaluated again when its path changes.
 *
 * @param ctx The call context
 * @param e The entity
 */
static void box_std_reflect_read_path(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e)
{
    while (e) {
        ecs_function_read(ctx, e, ecs_pair(ecs_id(EcsIdentifier), EcsName));
        ecs_function_read_has(ctx, e, ecs_childof(EcsWildcard));
        ecs_function_read(ctx, e, ecs_id(EcsParent));
        e = ecs_get_parent(ctx->world, e);
    }
}

/** The reflect.path_of and reflect.name_of functions: the path or the name of an entity, empty for
 * an entity that is not alive.
 *
 * @param ctx The call context, its ctx is 1 for the path
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the path or the name
 */
static void box_std_reflect_path(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    bool alive = e && ecs_is_alive(world, e);
    bool path = ctx->ctx != NULL;
    const char *name = alive ? ecs_get_name(world, e) : NULL;
    (void)argc;
    if (e) {
        ecs_function_read_has(ctx, e, EcsWildcard);
        ecs_function_read_has(ctx, e, ecs_pair(ecs_id(EcsIdentifier), EcsName));
        ecs_function_read_has(ctx, e, ecs_childof(EcsWildcard));
    }

    if (alive && path) {
        box_std_reflect_read_path(ctx, e);
    } else if (alive) {
        ecs_function_read(ctx, e, ecs_pair(ecs_id(EcsIdentifier), EcsName));
    }

    *(char**)result->ptr = alive && path ? ecs_get_path(world, e) :
        ecs_os_strdup(name ? name : "");
}

/** The reflect.within function: whether an entity is an entity or one of its descendants.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the root
 * @param result Receives whether the entity is the root or below it
 */
static void box_std_reflect_within(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_entity_t root = *(ecs_entity_t*)argv[1].ptr;
    bool found = false;
    (void)argc;
    if (e) {
        ecs_function_read_has(ctx, e, EcsWildcard);
    }

    while (root && e && ecs_is_alive(world, e) && !found) {
        found = e == root;
        ecs_function_read_has(ctx, e, ecs_childof(EcsWildcard));
        ecs_function_read(ctx, e, ecs_id(EcsParent));
        e = ecs_get_parent(world, e);
    }

    *(bool*)result->ptr = found;
}

/** The reflect.owns function: whether an entity has an id itself, not through a base it
 * inherits it from.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the id
 * @param result Receives whether the entity owns the id
 */
static void box_std_reflect_owns(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    bool valid = e && id && ecs_is_alive(ctx->world, e) && ecs_id_is_valid(ctx->world, id);
    (void)argc;
    if (valid) {
        ecs_function_read_has(ctx, e, EcsWildcard);
    }

    *(bool*)result->ptr = valid && ecs_owns_id(ctx->world, e, id);
}

/** The reflect.unique_name function: the name or the name with _2, _3 and so on after it that
 * looks up no child of a parent, or for the root no entity, as the lookup method looks it up.
 * A reactive script calls it again when a child with a name it tried comes or goes.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The parent, 0 for the root, and the name
 * @param result Receives the name
 */
static void box_std_reflect_unique_name(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t parent = *(ecs_entity_t*)argv[0].ptr;
    const char *name = box_std_arg_str(argv, 1);
    bool valid = !parent || ecs_is_alive(world, parent);
    char *text = ecs_os_strdup(name);
    int32_t n = 1;
    (void)argc;
    ecs_function_read_child(ctx, parent, text);
    while (valid && (parent ? ecs_lookup_path_w_sep(world, parent, text, ".", NULL, false) :
        ecs_lookup(world, text)))
    {
        ecs_os_free(text);
        n ++;
        text = flecs_asprintf("%s_%d", name, n);
        ecs_function_read_child(ctx, parent, text);
    }

    *(char**)result->ptr = text;
}

/** The reflect.ids function: the ids of an entity in the order of its type, components, tags
 * and pairs.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the ids, none for an entity that is not alive
 */
static void box_std_reflect_ids(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    const ecs_type_t *type = e && ecs_is_alive(world, e) ? ecs_get_type(world, e) : NULL;
    int32_t i;
    (void)argc;
    if (e && ecs_is_alive(world, e)) {
        ecs_function_read_has(ctx, e, EcsWildcard);
    }

    for (i = 0; type && i < type->count; i ++) {
        *ecs_vec_append_t(NULL, result->ptr, ecs_id_t) = type->array[i];
    }
}

/** The reflect.id function: an id as text, the path of a component or a pair of two paths.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The id
 * @param result Receives the text
 */
static void box_std_reflect_id(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    *(char**)result->ptr = ecs_id_str(ctx->world, *(ecs_id_t*)argv[0].ptr);
}

/** Most values held by one another that reflect.refs walks into */
#define BOX_STD_REFS_DEPTH (32)

/** Append an entity to a list when it is alive and not in the list yet.
 *
 * @param world The world
 * @param e The entity
 * @param out The list
 */
static void box_std_refs_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_vec_t *out)
{
    const ecs_entity_t *list = ecs_vec_first_t(out, ecs_entity_t);
    int32_t i, count = ecs_vec_count(out);
    for (i = 0; i < count && list[i] != e; i ++) { }
    if (e && i == count && ecs_is_alive(world, e)) {
        *ecs_vec_append_t(NULL, out, ecs_entity_t) = e;
    }
}

/** Append the entities of an id: the entity of a component or tag, or the two of a pair.
 *
 * @param world The world
 * @param id The id
 * @param out The list
 */
static void box_std_refs_id(
    const ecs_world_t *world,
    ecs_id_t id,
    ecs_vec_t *out)
{
    if (ECS_IS_PAIR(id)) {
        box_std_refs_add(world, ecs_pair_first(world, id), out);
        box_std_refs_add(world, ecs_pair_second(world, id), out);
    } else if (!(id & ECS_ID_FLAGS_MASK)) {
        box_std_refs_add(world, (ecs_entity_t)id, out);
    }
}

/** Append the entities a value refers to: its entity and id members and those of the members,
 * elements and held values in it.
 *
 * @param world The world
 * @param type The type of the value
 * @param ptr The value
 * @param depth How many values hold the value
 * @param out The list
 */
static void box_std_refs_value(
    const ecs_world_t *world,
    ecs_entity_t type,
    const void *ptr,
    int32_t depth,
    ecs_vec_t *out)
{
    const EcsType *t = type && ptr && depth < BOX_STD_REFS_DEPTH ?
        ecs_get(world, type, EcsType) : NULL;
    ecs_type_kind_t kind = t ? t->kind : EcsOpaqueType;
    const EcsPrimitive *p = kind == EcsPrimitiveType ? ecs_get(world, type, EcsPrimitive) : NULL;
    const EcsStruct *st = kind == EcsStructType ? ecs_get(world, type, EcsStruct) : NULL;
    const EcsArray *a = kind == EcsArrayType ? ecs_get(world, type, EcsArray) : NULL;
    const EcsVector *v = kind == EcsVectorType ? ecs_get(world, type, EcsVector) : NULL;
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    ecs_entity_t elem = a ? a->type : v ? v->type : 0;
    const ecs_type_info_t *elem_ti = elem ? ecs_get_type_info(world, elem) : NULL;
    const void *elems = a ? ptr : v ? ecs_vec_first((const ecs_vec_t*)ptr) : NULL;
    int32_t i, j, count = a ? a->count : v ? ecs_vec_count((const ecs_vec_t*)ptr) : 0;
    if (p && p->kind == EcsEntity) {
        box_std_refs_add(world, *(const ecs_entity_t*)ptr, out);
    } else if (p && p->kind == EcsId) {
        box_std_refs_id(world, *(const ecs_id_t*)ptr, out);
    } else if (kind == EcsValueType) {
        const ecs_value_t *held = ptr;
        box_std_refs_value(world, held->type, held->ptr, depth + 1, out);
    }

    for (i = 0; st && i < ecs_vec_count(&st->members); i ++) {
        const ecs_type_info_t *ti = ecs_get_type_info(world, members[i].type);
        int32_t n = members[i].count ? members[i].count : 1;
        for (j = 0; ti && j < n; j ++) {
            box_std_refs_value(world, members[i].type,
                ECS_OFFSET(ptr, members[i].offset + j * ti->size), depth + 1, out);
        }
    }

    for (i = 0; elem_ti && i < count; i ++) {
        box_std_refs_value(world, elem, ECS_OFFSET(elems, i * elem_ti->size), depth + 1, out);
    }
}

/** The reflect.refs function: the entities an id of an entity refers to, the entities of the id
 * and those its value refers to, each once.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the id
 * @param result Receives the entities, none when the entity is not alive or has no such id
 */
static void box_std_reflect_refs(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    bool valid = e && id && ecs_is_alive(world, e) && ecs_id_is_valid(world, id) &&
        ecs_has_id(world, e, id);
    ecs_entity_t type = valid ? ecs_get_typeid(world, id) : 0;
    (void)argc;
    if (valid) {
        box_std_refs_id(world, id, result->ptr);
    }

    if (type) {
        box_std_refs_value(world, type, ecs_get_id(world, e, id), 0, result->ptr);
    }
}

/** The reflect.ident function: the shortest identifier for an id in the scope of an entity in the
 * script that declares the entity or its nearest declared ancestor, or in the root of the script
 * of a script entity, the path of the id when no script does.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the id
 * @param result Receives the identifier
 */
static void box_std_reflect_ident(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_id_t id = *(ecs_id_t*)argv[1].ptr;
    box_std_at_t at = box_std_script_at(world, *(ecs_entity_t*)argv[0].ptr, 0);
    char *text = at.script && id ? box_std_ident_at(world, &at, id) : NULL;
    (void)argc;
    *(char**)result->ptr = text ? text : ecs_id_str(world, id);
}

/** The reflect.resolve function: the entity an identifier resolves to in the scope of an entity
 * in the script that declares the entity or its nearest declared ancestor, as a path from the
 * root when no script does.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the identifier
 * @param result Receives the entity, 0 when the identifier does not resolve
 */
static void box_std_reflect_resolve(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    const char *name = box_std_arg_str(argv, 1);
    box_std_at_t at = box_std_script_at(world, *(ecs_entity_t*)argv[0].ptr, 0);
    (void)argc;
    *(ecs_entity_t*)result->ptr = !name[0] ? 0 : at.script ?
        ecs_script_lookup(at.script, at.scope, name) : ecs_lookup(world, name);
}

/** The reflect.value_type function: the type of the value of an id, 0 for a tag.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The id
 * @param result Receives the type
 */
static void box_std_reflect_value_type(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_id_t id = *(ecs_id_t*)argv[0].ptr;
    (void)argc;
    *(ecs_entity_t*)result->ptr = id && ecs_id_is_valid(ctx->world, id) ?
        ecs_get_typeid(ctx->world, id) : 0;
}

/** The reflect.element_types function: the types that are the elements of a vector or array
 * type, each once.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param result Receives the types
 */
static void box_std_reflect_element_types(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_vec_t *out = result->ptr;
    const ecs_entity_t kinds[] = { ecs_id(EcsVector), ecs_id(EcsArray), ecs_id(EcsMember) };
    size_t k;
    (void)argc;
    (void)argv;
    for (k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k ++) {
        ecs_iter_t it = ecs_each_id(world, kinds[k]);
        while (ecs_each_next(&it)) {
            int32_t i;
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t elem;
                if (kinds[k] == ecs_id(EcsVector)) {
                    elem = ecs_field(&it, EcsVector, 0)[i].type;
                } else if (kinds[k] == ecs_id(EcsArray)) {
                    elem = ecs_field(&it, EcsArray, 0)[i].type;
                } else {
                    const EcsMember *member = &ecs_field(&it, EcsMember, 0)[i];
                    if (member->count <= 1) {
                        continue;
                    }

                    elem = member->type;
                }

                const ecs_entity_t *list = ecs_vec_first_t(out, ecs_entity_t);
                int32_t j, count = ecs_vec_count(out);
                for (j = 0; j < count && list[j] != elem; j ++) { }
                if (elem && j == count) {
                    *ecs_vec_append_t(NULL, out, ecs_entity_t) = elem;
                }
            }
        }
    }
}

void box_std_reflect_init(
    ecs_world_t *world)
{
    ecs_entity_t string_t = ecs_id(ecs_string_t), entity_t = ecs_id(ecs_entity_t);
    ecs_entity_t id_t = ecs_id(ecs_id_t);
    ecs_entity_t scope = ecs_entity(world, { .name = "reflect" });
    ecs_function(world, {
        .name = "kind", .parent = scope, .return_type = string_t,
        .params = {{ .name = "type", .type = entity_t }},
        .callback = box_std_reflect_kind
    });
    ecs_function(world, {
        .name = "members", .parent = scope,
        .return_type = flecs_script_vector_type(world, ecs_id(StdField)),
        .params = {{ .name = "type", .type = entity_t }},
        .callback = box_std_reflect_members
    });
    ecs_function(world, {
        .name = "constants", .parent = scope,
        .return_type = flecs_script_vector_type(world, string_t),
        .params = {{ .name = "type", .type = entity_t }},
        .callback = box_std_reflect_constants
    });
    ecs_function(world, {
        .name = "type", .parent = scope, .return_type = entity_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }
        },
        .callback = box_std_reflect_type
    });
    ecs_function(world, {
        .name = "count", .parent = scope, .return_type = ecs_id(ecs_i32_t),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }
        },
        .callback = box_std_reflect_count,
        .reactive = true
    });
    ecs_function(world, {
        .name = "get", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }
        },
        .callback = box_std_reflect_get,
        .reactive = true
    });
    ecs_function(world, {
        .name = "default", .parent = scope, .return_type = string_t,
        .params = {{ .name = "component", .type = id_t }, { .name = "member", .type = string_t }},
        .callback = box_std_reflect_default
    });
    ecs_function(world, {
        .name = "set", .parent = scope, .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }, { .name = "value", .type = string_t }
        },
        .callback = box_std_reflect_set
    });
    ecs_function(world, {
        .name = "alive", .parent = scope, .return_type = ecs_id(ecs_bool_t),
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_std_reflect_alive,
        .reactive = true
    });
    ecs_function(world, {
        .name = "find", .parent = scope,
        .return_type = flecs_script_vector_type(world, entity_t),
        .params = {
            { .name = "query", .type = string_t }, { .name = "text", .type = string_t },
            { .name = "limit", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_std_reflect_find,
        .reactive = true
    });
    ecs_function(world, {
        .name = "ancestors", .parent = scope,
        .return_type = flecs_script_vector_type(world, entity_t),
        .params = {{ .name = "entities", .type = flecs_script_vector_type(world, entity_t) }},
        .callback = box_std_reflect_ancestors,
        .reactive = true
    });
    ecs_function(world, {
        .name = "children", .parent = scope,
        .return_type = flecs_script_vector_type(world, entity_t),
        .params = {{ .name = "parent", .type = entity_t }, { .name = "query", .type = string_t }},
        .callback = box_std_reflect_children,
        .reactive = true
    });
    ecs_function(world, {
        .name = "path_of", .parent = scope, .return_type = string_t,
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_std_reflect_path,
        .ctx = (void*)(intptr_t)1,
        .reactive = true
    });
    ecs_function(world, {
        .name = "name_of", .parent = scope, .return_type = string_t,
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_std_reflect_path,
        .reactive = true
    });
    ecs_function(world, {
        .name = "within", .parent = scope, .return_type = ecs_id(ecs_bool_t),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "root", .type = entity_t }},
        .callback = box_std_reflect_within,
        .reactive = true
    });
    ecs_function(world, {
        .name = "owns", .parent = scope, .return_type = ecs_id(ecs_bool_t),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "id", .type = id_t }},
        .callback = box_std_reflect_owns,
        .reactive = true
    });
    ecs_function(world, {
        .name = "unique_name", .parent = scope, .return_type = string_t,
        .params = {{ .name = "parent", .type = entity_t }, { .name = "name", .type = string_t }},
        .callback = box_std_reflect_unique_name,
        .reactive = true
    });
    ecs_function(world, {
        .name = "ids", .parent = scope,
        .return_type = flecs_script_vector_type(world, id_t),
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_std_reflect_ids,
        .reactive = true
    });
    ecs_function(world, {
        .name = "id", .parent = scope, .return_type = string_t,
        .params = {{ .name = "id", .type = id_t }},
        .callback = box_std_reflect_id
    });
    ecs_function(world, {
        .name = "refs", .parent = scope,
        .return_type = flecs_script_vector_type(world, entity_t),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "id", .type = id_t }},
        .callback = box_std_reflect_refs
    });
    ecs_function(world, {
        .name = "ident", .parent = scope, .return_type = string_t,
        .params = {{ .name = "entity", .type = entity_t }, { .name = "id", .type = id_t }},
        .callback = box_std_reflect_ident
    });
    ecs_function(world, {
        .name = "resolve", .parent = scope, .return_type = entity_t,
        .params = {{ .name = "entity", .type = entity_t }, { .name = "name", .type = string_t }},
        .callback = box_std_reflect_resolve
    });
    ecs_function(world, {
        .name = "value_type", .parent = scope, .return_type = entity_t,
        .params = {{ .name = "id", .type = id_t }},
        .callback = box_std_reflect_value_type
    });
    ecs_function(world, {
        .name = "changed", .parent = scope, .return_type = string_t,
        .params = {
            { .name = "entity", .type = entity_t }, { .name = "component", .type = id_t },
            { .name = "member", .type = string_t }
        },
        .callback = box_std_reflect_changed,
        .reactive = true
    });
    ecs_function(world, {
        .name = "element_types", .parent = scope,
        .return_type = flecs_script_vector_type(world, entity_t),
        .callback = box_std_reflect_element_types
    });
}
